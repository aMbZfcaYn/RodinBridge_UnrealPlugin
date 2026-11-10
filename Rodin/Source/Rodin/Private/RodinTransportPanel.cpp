#include "RodinTransportPanel.h"
#include "RodinGenerationSettings.h"
#include "RodinTransport.h"
#include "Engine/Blueprint.h"
#include "EdGraph/EdGraph.h"
#include "EdGraph/EdGraphPin.h"
#include "EdGraphSchema_K2.h"
#include "K2Node_AsyncAction.h"
#include "K2Node_CallFunction.h"
#include "K2Node_ComponentBoundEvent.h"
#include "K2Node_Event.h"
#include "K2Node_ExecutionSequence.h"
#include "K2Node_SwitchEnum.h"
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
static bool AdaptLegacyTransport(UBlueprint* Panel, FString& Error)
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

namespace
{
    void MoveLinks(UEdGraphPin* From, UEdGraphPin* To)
    {
        const auto Links = From->LinkedTo;
        From->BreakAllPinLinks();
        for (auto* Link : Links) To->MakeLinkTo(Link);
    }
}

bool Apply(UBlueprint* Panel, FString& Error)
{
    Error.Reset();
    if (!Panel || !Panel->GeneratedClass || !Panel->GeneratedClass->IsChildOf(URodinTaskPanel::StaticClass()))
    { Error = TEXT("Rodin bridge requires the current native task panel."); return false; }
    TArray<UEdGraph*> Graphs = Panel->UbergraphPages; Graphs.Append(Panel->FunctionGraphs);
    int32 EventMarkers = 0, SubmitMarkers = 0, DispatchMarkers = 0, Listeners = 0;
    for (auto* Graph : Graphs) for (UEdGraphNode* Node : Graph->Nodes)
    {
        EventMarkers += Node->NodeComment == TEXT("Rodin.Transport.SharedBridgeEvent");
        SubmitMarkers += Node->NodeComment == TEXT("Rodin.Transport.PrepareSubmission");
        DispatchMarkers += Node->NodeComment == TEXT("Rodin.Transport.SharedBridgeDispatch");
        if (auto* Async = Cast<UK2Node_AsyncAction>(Node))
            Listeners += Async->FindPin(TEXT("OnClientLeft")) != nullptr;
    }
    if (EventMarkers || SubmitMarkers || DispatchMarkers)
    {
        if (EventMarkers == 1 && SubmitMarkers == 1 && DispatchMarkers == 1 && Listeners == 0 && Panel->Status != BS_Error)
            return true;
        Error = TEXT("Rodin automatic bridge migration is incomplete."); return false;
    }
    if (!AdaptLegacyTransport(Panel, Error)) return false;

    UK2Node_AsyncAction* Listen = nullptr;
    UK2Node_ComponentBoundEvent* Submit = nullptr;
    UK2Node_Event* Destruct = nullptr;
    for (auto* Graph : Graphs) for (UEdGraphNode* Node : Graph->Nodes)
    {
        if (auto* Async = Cast<UK2Node_AsyncAction>(Node))
            if (Async->FindPin(TEXT("OnClientLeft"))) Listen = Async;
        if (auto* Event = Cast<UK2Node_ComponentBoundEvent>(Node))
            if (Event->ComponentPropertyName == TEXT("Submit_BTN")) Submit = Event;
        if (auto* Event = Cast<UK2Node_Event>(Node))
            if (Event->EventReference.GetMemberName() == TEXT("Destruct")) Destruct = Event;
    }
    auto* SubmitOut = Submit ? Submit->FindPin(UEdGraphSchema_K2::PN_Then) : nullptr;
    auto* Sequence = SubmitOut && SubmitOut->LinkedTo.Num() == 1
        ? Cast<UK2Node_ExecutionSequence>(SubmitOut->LinkedTo[0]->GetOwningNode()) : nullptr;
    if (!Listen || !Sequence || !Sequence->FindPin(TEXT("then_0")) || !Destruct)
    { Error = TEXT("Could not verify the Rodin panel lifecycle and submission graph."); return false; }

    // Find only the socket close reached from Destruct; cancelling a task keeps its existing behavior.
    TArray<UEdGraphNode*> Pending{Destruct}; TSet<UEdGraphNode*> Visited;
    TArray<UK2Node_CallFunction*> DestructCloses;
    while (!Pending.IsEmpty())
    {
        auto* Node = Pending.Pop();
        if (Visited.Contains(Node)) continue;
        Visited.Add(Node);
        if (auto* Function = Cast<UK2Node_CallFunction>(Node))
            if (Function->GetFunctionName() == TEXT("Close")) DestructCloses.Add(Function);
        for (auto* Pin : Node->Pins)
            if (Pin->Direction == EGPD_Output && Pin->PinType.PinCategory == UEdGraphSchema_K2::PC_Exec)
                for (auto* Link : Pin->LinkedTo) Pending.Add(Link->GetOwningNode());
    }
    if (DestructCloses.Num() != 1)
    { Error = TEXT("Could not verify Rodin panel socket cleanup."); return false; }

    const bool WasDirty = Panel->GetOutermost()->IsDirty();
    UEdGraph* Graph = Listen->GetGraph();
    auto* Event = NewObject<UK2Node_Event>(Graph);
    Graph->AddNode(Event, false, false); Event->CreateNewGuid();
    Event->EventReference.SetExternalMember(GET_FUNCTION_NAME_CHECKED(URodinTaskPanel, ReceiveBridgeEvent), URodinTaskPanel::StaticClass());
    Event->bOverrideFunction = true;
    Event->NodeComment = TEXT("Rodin.Transport.SharedBridgeEvent");
    Event->NodePosX = Listen->NodePosX; Event->NodePosY = Listen->NodePosY;
    Event->AllocateDefaultPins();
    auto* Dispatch = NewObject<UK2Node_SwitchEnum>(Graph);
    Graph->AddNode(Dispatch, false, false); Dispatch->CreateNewGuid();
    Dispatch->Enum = StaticEnum<ERodinBridgeEvent>();
    Dispatch->NodeComment = TEXT("Rodin.Transport.SharedBridgeDispatch");
    Dispatch->NodePosX = Event->NodePosX + 240; Dispatch->NodePosY = Event->NodePosY;
    Dispatch->AllocateDefaultPins();
    Event->FindPinChecked(UEdGraphSchema_K2::PN_Then)->MakeLinkTo(Dispatch->FindPinChecked(UEdGraphSchema_K2::PN_Execute));
    Event->FindPinChecked(TEXT("Event"))->MakeLinkTo(Dispatch->FindPinChecked(TEXT("Selection")));
    const TCHAR* Branches[] = {TEXT("OnListening"), TEXT("OnError"), TEXT("OnNewClient"),
        TEXT("OnMessage"), TEXT("OnClientLeft"), TEXT("OnServerClosed")};
    for (int32 Index = 0; Index < UE_ARRAY_COUNT(Branches); ++Index)
        MoveLinks(Listen->FindPinChecked(Branches[Index]), Dispatch->FindPinChecked(Dispatch->EnumEntries[Index]));
    for (const TCHAR* Name : {TEXT("RodinWSServer"), TEXT("ClientRodinWS"), TEXT("Message"), TEXT("OpCode"), TEXT("CloseCode")})
        MoveLinks(Listen->FindPinChecked(Name, EGPD_Output), Event->FindPinChecked(Name));
    // The old async continuation opened a browser immediately after starting a listener.
    // Submission now owns that action; opening/restoring a panel must only start listening.
    Listen->BreakAllNodeLinks(); Graph->RemoveNode(Listen);
    auto* Prepare = Call(Sequence->GetGraph(), URodinTaskPanel::StaticClass(),
        GET_FUNCTION_NAME_CHECKED(URodinTaskPanel, PrepareBridgeSubmission), Sequence->NodePosX + 240,
        Sequence->NodePosY - 160, TEXT("Rodin.Transport.PrepareSubmission"));
    auto* Startup = Sequence->FindPinChecked(TEXT("then_0")); Startup->BreakAllPinLinks();
    Startup->MakeLinkTo(Prepare->FindPinChecked(UEdGraphSchema_K2::PN_Execute));

    // A shared connection is released by the subsystem after the final panel closes.
    auto* Close = DestructCloses[0];
    const auto Before = Close->FindPinChecked(UEdGraphSchema_K2::PN_Execute)->LinkedTo;
    const auto After = Close->FindPinChecked(UEdGraphSchema_K2::PN_Then)->LinkedTo;
    Close->BreakAllNodeLinks(); Close->GetGraph()->RemoveNode(Close);
    for (auto* Input : Before) for (auto* Output : After) Input->MakeLinkTo(Output);

    FCompilerResultsLog Results;
    FKismetEditorUtilities::CompileBlueprint(Panel, EBlueprintCompileOptions::None, &Results);
    Panel->GetOutermost()->SetDirtyFlag(WasDirty);
    if (Results.NumErrors || Panel->Status == BS_Error)
    { Error = TEXT("The automatic Rodin bridge panel failed to compile."); return false; }
    return true;
}
}
