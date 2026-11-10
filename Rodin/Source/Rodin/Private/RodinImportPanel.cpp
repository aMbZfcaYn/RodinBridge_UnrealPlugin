#include "RodinImportPanel.h"
#include "RodinImport.h"
#include "RodinGenerationSettings.h"
#include "Engine/Blueprint.h"
#include "EdGraph/EdGraph.h"
#include "EdGraph/EdGraphPin.h"
#include "EdGraphSchema_K2.h"
#include "K2Node_CallFunction.h"
#include "K2Node_IfThenElse.h"
#include "Kismet2/CompilerResultsLog.h"
#include "Kismet2/KismetEditorUtilities.h"
#include "UObject/Package.h"

namespace RodinImportPanel
{
namespace
{
    template<class T> T* Add(UEdGraph* Graph, int32 X, int32 Y, const TCHAR* Marker)
    {
        T* Node = NewObject<T>(Graph); Graph->AddNode(Node, false, false); Node->CreateNewGuid();
        Node->NodePosX = X; Node->NodePosY = Y; Node->NodeComment = Marker;
        return Node;
    }
    UK2Node_CallFunction* Call(UEdGraph* Graph, UClass* Owner, FName Function, int32 X, int32 Y, const TCHAR* Marker)
    {
        auto* Node = Add<UK2Node_CallFunction>(Graph, X, Y, Marker);
        Node->FunctionReference.SetExternalMember(Function, Owner); Node->AllocateDefaultPins(); return Node;
    }
}
bool Apply(UBlueprint* Panel, FString& Error)
{
    Error.Reset();
    if (!Panel || !Panel->GeneratedClass || !Panel->GeneratedClass->IsChildOf(URodinTaskPanel::StaticClass()))
    { Error = TEXT("Rodin import requires the current native panel."); return false; }
    TArray<UEdGraph*> Graphs = Panel->UbergraphPages; Graphs.Append(Panel->FunctionGraphs);
    UK2Node_CallFunction* Import = nullptr;
    UK2Node_CallFunction* Selected = nullptr;
    UEdGraphNode* OldBuilder = nullptr;
    int32 Builders = 0, ImportGates = 0, SelectionGates = 0;
    for (auto* Graph : Graphs) for (UEdGraphNode* Node : Graph->Nodes)
    {
        if (Node->NodeComment == TEXT("Rodin.Import.PackagePath")) ++Builders;
        if (Node->NodeComment == TEXT("Rodin.Import.SuccessGate")) ++ImportGates;
        if (Node->NodeComment == TEXT("Rodin.Import.SelectionGate")) ++SelectionGates;
        if (auto* C = Cast<UK2Node_CallFunction>(Node))
        {
            if (C->GetFunctionName() == TEXT("GetSelectedActors") && Graph->GetName() == TEXT("handleMessages")) Selected = C;
            if (C->GetFunctionName() == TEXT("ExecutePythonCommand"))
            {
                auto* Input = C->FindPin(TEXT("PythonCommand"));
                if (!Input || Input->LinkedTo.Num() != 1) continue;
                UEdGraphNode* Source = Input->LinkedTo[0]->GetOwningNode();
                auto* A = Source->FindPin(TEXT("A"));
                if (Source->NodeComment == TEXT("Rodin.Import.PackagePath")) Import = C;
                else if (A && A->DefaultValue.Contains(TEXT("ROOT_LAYER_FILENAME"))) { Import = C; OldBuilder = Source; }
            }
        }
    }
    if (Builders || ImportGates || SelectionGates)
    {
        if (Builders == 1 && ImportGates == 1 && SelectionGates == 1 && Import && Panel->Status != BS_Error) return true;
        Error = TEXT("Rodin import path migration is incomplete."); return false;
    }
    UEdGraphPin* Model = OldBuilder ? OldBuilder->FindPin(TEXT("B")) : nullptr;
    auto* Next = Import ? Import->FindPin(TEXT("then")) : nullptr;
    auto* SelectedExec = Selected ? Selected->FindPin(TEXT("execute")) : nullptr;
    if (!Import || !Selected || !Model || Model->LinkedTo.Num() != 1 || !Next || Next->LinkedTo.Num() != 1 || !SelectedExec || SelectedExec->LinkedTo.Num() != 1)
    { Error = TEXT("Could not verify the model import and placement graph. No changes were made."); return false; }
    const bool WasDirty = Panel->GetOutermost()->IsDirty();
    UEdGraph* Graph = Import->GetGraph();
    auto* Builder = Call(Graph, URodinImport::StaticClass(), GET_FUNCTION_NAME_CHECKED(URodinImport, BuildImportCommand),
        Import->NodePosX - 240, Import->NodePosY + 180, TEXT("Rodin.Import.PackagePath"));
    Model->LinkedTo[0]->MakeLinkTo(Builder->FindPinChecked(TEXT("ModelFile")));
    auto* Command = Import->FindPinChecked(TEXT("PythonCommand")); Command->BreakAllPinLinks();
    Builder->FindPinChecked(UEdGraphSchema_K2::PN_ReturnValue)->MakeLinkTo(Command);
    auto* Failed = Call(Graph, URodinTaskPanel::StaticClass(), GET_FUNCTION_NAME_CHECKED(URodinTaskPanel, HandleImportFailure),
        Import->NodePosX + 500, Import->NodePosY + 220, TEXT("Rodin.Import.FailureRecovery"));
    auto* Gate = Add<UK2Node_IfThenElse>(Graph, Import->NodePosX + 230, Import->NodePosY, TEXT("Rodin.Import.SuccessGate")); Gate->AllocateDefaultPins();
    auto* Continuation = Next->LinkedTo[0]; Next->BreakAllPinLinks();
    Next->MakeLinkTo(Gate->FindPinChecked(TEXT("execute")));
    Import->FindPinChecked(UEdGraphSchema_K2::PN_ReturnValue)->MakeLinkTo(Gate->FindPinChecked(TEXT("Condition")));
    Gate->FindPinChecked(TEXT("then"))->MakeLinkTo(Continuation);
    Gate->FindPinChecked(TEXT("else"))->MakeLinkTo(Failed->FindPinChecked(TEXT("execute")));
    auto* ValidSelection = Call(Selected->GetGraph(), URodinImport::StaticClass(), GET_FUNCTION_NAME_CHECKED(URodinImport, HasSelectedActor),
        Selected->NodePosX - 460, Selected->NodePosY + 120, TEXT("Rodin.Import.ValidSelection"));
    auto* SelectionGate = Add<UK2Node_IfThenElse>(Selected->GetGraph(), Selected->NodePosX - 240, Selected->NodePosY, TEXT("Rodin.Import.SelectionGate")); SelectionGate->AllocateDefaultPins();
    auto* SelectionSource = SelectedExec->LinkedTo[0]; SelectedExec->BreakAllPinLinks();
    SelectionSource->MakeLinkTo(SelectionGate->FindPinChecked(TEXT("execute")));
    ValidSelection->FindPinChecked(UEdGraphSchema_K2::PN_ReturnValue)->MakeLinkTo(SelectionGate->FindPinChecked(TEXT("Condition")));
    SelectionGate->FindPinChecked(TEXT("then"))->MakeLinkTo(SelectedExec);
    SelectionGate->FindPinChecked(TEXT("else"))->MakeLinkTo(Failed->FindPinChecked(TEXT("execute")));
    FCompilerResultsLog Results; FKismetEditorUtilities::CompileBlueprint(Panel, EBlueprintCompileOptions::None, &Results);
    Panel->GetOutermost()->SetDirtyFlag(WasDirty);
    if (Results.NumErrors || Panel->Status == BS_Error) { Error = TEXT("Rodin import path repair failed to compile."); return false; }
    return true;
}
}
