#include "RodinMaterialResolutionPanel.h"

#include "Components/ComboBoxString.h"
#include "EdGraph/EdGraph.h"
#include "EdGraph/EdGraphPin.h"
#include "EdGraphSchema_K2.h"
#include "Engine/Blueprint.h"
#include "K2Node_CallFunction.h"
#include "K2Node_ComponentBoundEvent.h"
#include "K2Node_Event.h"
#include "K2Node_VariableGet.h"
#include "K2Node_VariableSet.h"
#include "Kismet2/CompilerResultsLog.h"
#include "Kismet2/KismetEditorUtilities.h"
#include "UObject/Package.h"
#include "UObject/UnrealType.h"

namespace RodinMaterialResolutionPanel
{
namespace
{
    const FName ResolutionName(TEXT("Resolution Mat"));
    const FName ComboName(TEXT("ComboBoxString"));
    const TCHAR* ReadMarker = TEXT("Rodin.MaterialResolution.ReadSelection");
    const TCHAR* ChangeMarker = TEXT("Rodin.MaterialResolution.SelectionChanged");
    const TCHAR* InitMarker = TEXT("Rodin.MaterialResolution.InitialSelection");

    template<class T> T* AddNode(UEdGraph* Graph, int32 X, int32 Y)
    {
        T* Node = NewObject<T>(Graph);
        Graph->AddNode(Node, false, false);
        Node->CreateNewGuid();
        Node->NodePosX = X;
        Node->NodePosY = Y;
        return Node;
    }

    UK2Node_CallFunction* ReadSelection(UEdGraph* Graph, int32 X, int32 Y)
    {
        UK2Node_VariableGet* Combo = AddNode<UK2Node_VariableGet>(Graph, X, Y);
        Combo->VariableReference.SetSelfMember(ComboName);
        Combo->AllocateDefaultPins();
        UK2Node_CallFunction* Read = AddNode<UK2Node_CallFunction>(Graph, X + 180, Y);
        Read->FunctionReference.SetExternalMember(
            GET_FUNCTION_NAME_CHECKED(UComboBoxString, GetSelectedOption), UComboBoxString::StaticClass());
        Read->NodeComment = ReadMarker;
        Read->AllocateDefaultPins();
        Combo->FindPinChecked(ComboName)->MakeLinkTo(Read->FindPinChecked(UEdGraphSchema_K2::PN_Self));
        return Read;
    }

    UK2Node_VariableSet* SetResolution(UEdGraph* Graph, int32 X, int32 Y)
    {
        UK2Node_VariableSet* Set = AddNode<UK2Node_VariableSet>(Graph, X, Y);
        Set->VariableReference.SetSelfMember(ResolutionName);
        Set->AllocateDefaultPins();
        return Set;
    }
}

bool Apply(UBlueprint* Panel, FString& OutError)
{
    OutError.Reset();
    if (!Panel || !Panel->GeneratedClass || !Panel->SkeletonGeneratedClass)
    {
        OutError = TEXT("The Rodin panel class is unavailable for material resolution synchronization.");
        return false;
    }
    FObjectProperty* ComboProperty = FindFProperty<FObjectProperty>(Panel->GeneratedClass, ComboName);
    FStrProperty* ResolutionProperty = FindFProperty<FStrProperty>(Panel->GeneratedClass, ResolutionName);
    FMulticastDelegateProperty* Delegate = FindFProperty<FMulticastDelegateProperty>(
        UComboBoxString::StaticClass(), GET_MEMBER_NAME_CHECKED(UComboBoxString, OnSelectionChanged));
    UFunction* ReadFunction = UComboBoxString::StaticClass()->FindFunctionByName(
        GET_FUNCTION_NAME_CHECKED(UComboBoxString, GetSelectedOption));
    if (!ComboProperty || !ComboProperty->PropertyClass->IsChildOf(UComboBoxString::StaticClass()) ||
        !ResolutionProperty || !Delegate || !ReadFunction || !ReadFunction->HasAnyFunctionFlags(FUNC_BlueprintPure))
    {
        OutError = TEXT("The panel does not expose the verified material resolution dropdown and string property.");
        return false;
    }

    TArray<UEdGraph*> Graphs = Panel->UbergraphPages;
    Graphs.Append(Panel->FunctionGraphs);
    TArray<UK2Node_VariableGet*> LegacyReads;
    UK2Node_Event* Construct = nullptr;
    UK2Node_ComponentBoundEvent* SelectionEvent = nullptr;
    UK2Node_VariableSet* InitialSet = nullptr;
    int32 ReadCount = 0;
    for (UEdGraph* Graph : Graphs)
    {
        for (UEdGraphNode* Node : Graph->Nodes)
        {
            if (UK2Node_VariableGet* Get = Cast<UK2Node_VariableGet>(Node))
                if (Get->VariableReference.GetMemberName() == ResolutionName) LegacyReads.Add(Get);
            if (UK2Node_ComponentBoundEvent* Event = Cast<UK2Node_ComponentBoundEvent>(Node))
            {
                if (Event->ComponentPropertyName == ComboName && Event->DelegatePropertyName == TEXT("OnSelectionChanged"))
                {
                    if (SelectionEvent || Event->NodeComment != ChangeMarker)
                    {
                        OutError = TEXT("The material resolution dropdown already has a different selection handler. No graph changes were made.");
                        return false;
                    }
                    SelectionEvent = Event;
                }
            }
            else if (UK2Node_Event* WidgetEvent = Cast<UK2Node_Event>(Node))
            {
                if (WidgetEvent->EventReference.GetMemberName() == TEXT("Construct"))
                {
                    if (Construct)
                    {
                        OutError = TEXT("The panel has more than one Construct event. No graph changes were made.");
                        return false;
                    }
                    Construct = WidgetEvent;
                }
            }
            if (Node->NodeComment == InitMarker) InitialSet = Cast<UK2Node_VariableSet>(Node);
            if (Node->NodeComment == ReadMarker) ++ReadCount;
        }
    }
    UEdGraphPin* ConstructNext = Construct ? Construct->FindPin(UEdGraphSchema_K2::PN_Then, EGPD_Output) : nullptr;
    if (SelectionEvent || InitialSet || ReadCount)
    {
        // Only accept a complete previous adaptation. Never layer duplicate handlers on a partial graph.
        bool bComplete = SelectionEvent && InitialSet && ReadCount == 4 && LegacyReads.Num() == 3 &&
            ConstructNext && ConstructNext->LinkedTo.Num() == 1 && ConstructNext->LinkedTo[0]->GetOwningNode() == InitialSet;
        for (UK2Node_VariableGet* Read : LegacyReads)
        {
            UEdGraphPin* Output = Read->FindPin(ResolutionName, EGPD_Output);
            bComplete &= Output && Output->LinkedTo.IsEmpty();
        }
        if (bComplete && Panel->Status != BS_Error) return true;
        OutError = TEXT("The panel material resolution adaptation is incomplete or failed to compile. Reload the panel before retrying.");
        return false;
    }
    if (LegacyReads.Num() != 3 || !ConstructNext || ConstructNext->LinkedTo.Num() != 1)
    {
        OutError = TEXT("Could not verify the legacy Submit/Export resolution reads and Construct chain. No graph changes were made.");
        return false;
    }
    for (UK2Node_VariableGet* Read : LegacyReads)
    {
        UEdGraphPin* Output = Read->FindPin(ResolutionName, EGPD_Output);
        if (!Output || Output->PinType.PinCategory != UEdGraphSchema_K2::PC_String || Output->LinkedTo.IsEmpty())
        {
            OutError = TEXT("The legacy material resolution read is not connected as expected. No graph changes were made.");
            return false;
        }
    }

    UPackage* Package = Panel->GetOutermost();
    const bool bWasDirty = Package->IsDirty();
    // Submit and Export must read the current widget, not a possibly stale cached property.
    for (UK2Node_VariableGet* Legacy : LegacyReads)
    {
        UEdGraphPin* OldOutput = Legacy->FindPinChecked(ResolutionName);
        TArray<UEdGraphPin*> Consumers = OldOutput->LinkedTo;
        UK2Node_CallFunction* Read = ReadSelection(Legacy->GetGraph(), Legacy->NodePosX, Legacy->NodePosY + 120);
        OldOutput->BreakAllPinLinks();
        for (UEdGraphPin* Consumer : Consumers)
            Read->FindPinChecked(UEdGraphSchema_K2::PN_ReturnValue)->MakeLinkTo(Consumer);
    }

    // Keep the cached property synchronized as well, including programmatic changes when material type changes.
    UEdGraph* EventGraph = Construct->GetGraph();
    UK2Node_ComponentBoundEvent* Changed = AddNode<UK2Node_ComponentBoundEvent>(EventGraph, -500, -600);
    Changed->InitializeComponentBoundEventParams(ComboProperty, Delegate);
    Changed->NodeComment = ChangeMarker;
    Changed->AllocateDefaultPins();
    UK2Node_VariableSet* SetChanged = SetResolution(EventGraph, -200, -600);
    Changed->FindPinChecked(UEdGraphSchema_K2::PN_Then)->MakeLinkTo(SetChanged->FindPinChecked(UEdGraphSchema_K2::PN_Execute));
    Changed->FindPinChecked(TEXT("SelectedItem"))->MakeLinkTo(SetChanged->FindPinChecked(ResolutionName));

    // Initial UI is 1K while the shipped CDO says 2K. Match what the user actually sees on each construction.
    UEdGraphPin* Continuation = ConstructNext->LinkedTo[0];
    UK2Node_CallFunction* InitialRead = ReadSelection(EventGraph, Construct->NodePosX, Construct->NodePosY - 160);
    UK2Node_VariableSet* SetInitial = SetResolution(EventGraph, Construct->NodePosX + 400, Construct->NodePosY);
    SetInitial->NodeComment = InitMarker;
    InitialRead->FindPinChecked(UEdGraphSchema_K2::PN_ReturnValue)->MakeLinkTo(SetInitial->FindPinChecked(ResolutionName));
    ConstructNext->BreakAllPinLinks();
    ConstructNext->MakeLinkTo(SetInitial->FindPinChecked(UEdGraphSchema_K2::PN_Execute));
    SetInitial->FindPinChecked(UEdGraphSchema_K2::PN_Then)->MakeLinkTo(Continuation);

    FCompilerResultsLog Results;
    FKismetEditorUtilities::CompileBlueprint(Panel, EBlueprintCompileOptions::None, &Results);
    Package->SetDirtyFlag(bWasDirty);
    if (Results.NumErrors || Panel->Status == BS_Error)
    {
        OutError = TEXT("The Rodin material resolution adaptation could not compile. The panel will not be opened.");
        return false;
    }
    return true;
}
}
