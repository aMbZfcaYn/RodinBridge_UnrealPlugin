#include "RodinTransportPanel.h"
#include "RodinGenerationSettings.h"
#include "RodinTransport.h"
#include "Engine/Blueprint.h"
#include "EdGraph/EdGraph.h"
#include "EdGraph/EdGraphPin.h"
#include "EdGraphSchema_K2.h"
#include "K2Node_AsyncAction.h"
#include "K2Node_CallFunction.h"
#include "Kismet2/CompilerResultsLog.h"
#include "Kismet2/KismetEditorUtilities.h"
#include "UObject/Package.h"

namespace RodinTransportPanel
{
namespace
{
    UK2Node_CallFunction* Call(UEdGraph* Graph, UClass* Owner, FName Function, int32 X, int32 Y, const TCHAR* Marker)
    {
        auto* Node = NewObject<UK2Node_CallFunction>(Graph); Graph->AddNode(Node, false, false); Node->CreateNewGuid();
        Node->FunctionReference.SetExternalMember(Function, Owner); Node->NodePosX = X; Node->NodePosY = Y;
        Node->NodeComment = Marker; Node->AllocateDefaultPins(); return Node;
    }
}
bool Apply(UBlueprint* Panel, FString& Error)
{
    Error.Reset();
    if (!Panel || !Panel->GeneratedClass || !Panel->GeneratedClass->IsChildOf(URodinTaskPanel::StaticClass()))
    { Error = TEXT("Rodin transport requires the current native task panel."); return false; }
    TArray<UEdGraph*> Graphs = Panel->UbergraphPages; Graphs.Append(Panel->FunctionGraphs);
    TArray<UK2Node_CallFunction*> Limits, Prints;
    UK2Node_AsyncAction* Listen = nullptr;
    int32 LimitMarkers = 0, DisconnectMarkers = 0, ConnectMarkers = 0;
    for (auto* Graph : Graphs) for (UEdGraphNode* Node : Graph->Nodes)
    {
        if (Node->NodeComment == TEXT("Rodin.Transport.ConfiguredLimit")) ++LimitMarkers;
        if (Node->NodeComment == TEXT("Rodin.Transport.Disconnected")) ++DisconnectMarkers;
        if (Node->NodeComment == TEXT("Rodin.Transport.Connected")) ++ConnectMarkers;
        if (auto* Function = Cast<UK2Node_CallFunction>(Node))
        {
            if (Function->GetFunctionName() == TEXT("SetMaxPayloadLength")) Limits.Add(Function);
            if (Function->GetFunctionName() == TEXT("PrintString")) Prints.Add(Function);
        }
        if (auto* Async = Cast<UK2Node_AsyncAction>(Node))
            if (Async->FindPin(TEXT("OnClientLeft")) && Async->FindPin(TEXT("OnNewClient"))) Listen = Async;
    }
    if (Limits.Num() != 1 || !Listen) { Error = TEXT("Could not verify the Rodin transport configuration and events."); return false; }
    if (LimitMarkers || DisconnectMarkers || ConnectMarkers)
    {
        const bool Complete = LimitMarkers == 1 && DisconnectMarkers == 1 && ConnectMarkers == 1 &&
            Listen->FindPinChecked(TEXT("OnClientLeft"))->LinkedTo.Num() == 1 && Panel->Status != BS_Error;
        if (Complete) return true;
        Error = TEXT("Rodin transport migration is incomplete."); return false;
    }
    UEdGraphPin* Left = Listen->FindPinChecked(TEXT("OnClientLeft"));
    UEdGraphPin* Open = Listen->FindPinChecked(TEXT("OnNewClient"));
    if (!Left->LinkedTo.IsEmpty() || Open->LinkedTo.Num() != 1)
    { Error = TEXT("The Rodin client event graph has unexpected existing handlers."); return false; }
    const bool WasDirty = Panel->GetOutermost()->IsDirty();
    auto* Limit = Call(Limits[0]->GetGraph(), URodinTransport::StaticClass(), GET_FUNCTION_NAME_CHECKED(URodinTransport, ModelMessageLimit),
        Limits[0]->NodePosX - 220, Limits[0]->NodePosY + 130, TEXT("Rodin.Transport.ConfiguredLimit"));
    auto* Input = Limits[0]->FindPinChecked(TEXT("InMaxPayloadLength")); Input->BreakAllPinLinks();
    Input->DefaultValue = TEXT("536870912");
    Limit->FindPinChecked(UEdGraphSchema_K2::PN_ReturnValue)->MakeLinkTo(Input);
    auto* Disconnected = Call(Listen->GetGraph(), URodinTaskPanel::StaticClass(), GET_FUNCTION_NAME_CHECKED(URodinTaskPanel, HandleTransportDisconnected),
        Listen->NodePosX + 300, Listen->NodePosY + 700, TEXT("Rodin.Transport.Disconnected"));
    Left->MakeLinkTo(Disconnected->FindPinChecked(UEdGraphSchema_K2::PN_Execute));
    Listen->FindPinChecked(TEXT("ClientRodinWS"))->MakeLinkTo(Disconnected->FindPinChecked(TEXT("Socket")));
    Listen->FindPinChecked(TEXT("CloseCode"))->MakeLinkTo(Disconnected->FindPinChecked(TEXT("CloseCode")));
    Listen->FindPinChecked(TEXT("Message"))->MakeLinkTo(Disconnected->FindPinChecked(TEXT("Reason")));
    auto* Connected = Call(Listen->GetGraph(), URodinTaskPanel::StaticClass(), GET_FUNCTION_NAME_CHECKED(URodinTaskPanel, HandleTransportConnected),
        Listen->NodePosX + 300, Listen->NodePosY + 480, TEXT("Rodin.Transport.Connected"));
    auto* Continuation = Open->LinkedTo[0]; Open->BreakAllPinLinks();
    Open->MakeLinkTo(Connected->FindPinChecked(UEdGraphSchema_K2::PN_Execute));
    Connected->FindPinChecked(UEdGraphSchema_K2::PN_Then)->MakeLinkTo(Continuation);
    Listen->FindPinChecked(TEXT("ClientRodinWS"))->MakeLinkTo(Connected->FindPinChecked(TEXT("Socket")));
    for (auto* Print : Prints)
    {
        auto* In = Print->FindPin(TEXT("InString")); if (!In) continue;
        auto* Summary = Call(Print->GetGraph(), URodinTransport::StaticClass(), GET_FUNCTION_NAME_CHECKED(URodinTransport, SummarizeMessage),
            Print->NodePosX - 180, Print->NodePosY + 120, TEXT("Rodin.Transport.BoundedLog"));
        auto* Message = Summary->FindPinChecked(TEXT("Message")); Message->DefaultValue = In->DefaultValue;
        const auto Sources = In->LinkedTo; In->BreakAllPinLinks();
        for (auto* Source : Sources) Source->MakeLinkTo(Message);
        Summary->FindPinChecked(UEdGraphSchema_K2::PN_ReturnValue)->MakeLinkTo(In);
    }
    FCompilerResultsLog Results;
    FKismetEditorUtilities::CompileBlueprint(Panel, EBlueprintCompileOptions::None, &Results);
    Panel->GetOutermost()->SetDirtyFlag(WasDirty);
    if (Results.NumErrors || Panel->Status == BS_Error) { Error = TEXT("The Rodin transport panel failed to compile."); return false; }
    return true;
}
}
