#include "RodinBridgeSubsystem.h"
#include "RodinGenerationSettings.h"
#include "RodinTransport.h"
#include "Components/TextBlock.h"
#include "HAL/PlatformProcess.h"
#include "Misc/App.h"
#include "UObject/UnrealType.h"

namespace
{
    void SetServer(URodinTaskPanel* Panel, URodinWSServer* Server)
    {
        if (auto* Property = FindFProperty<FObjectProperty>(Panel->GetClass(), TEXT("Rodin WS Server")))
            Property->SetObjectPropertyValue_InContainer(Panel, Server);
    }
    void SetStatus(URodinTaskPanel* Panel, const FString& Status)
    {
        if (auto* Label = Cast<UTextBlock>(Panel->GetWidgetFromName(TEXT("TaskQueue"))))
            Label->SetText(FText::FromString(Status));
    }
}

void URodinBridgeSubsystem::RegisterPanel(URodinTaskPanel* Panel)
{
    if (bDeinitializing || !IsValid(Panel)) return;
    Panels.RemoveAll([](const auto& Entry) { return !Entry.IsValid(); });
    const bool bNewPanel = !Panels.Contains(Panel);
    Panels.AddUnique(Panel);
    if (!ActivePanel.IsValid()) ActivePanel = Panel;
    EnsureListening();
    SetServer(Panel, Server);
    if (bNewPanel && Client && Client->IsConnected())
        Panel->ReceiveBridgeEvent(ERodinBridgeEvent::NewClient, Server, Client, FString(), ERodinWSOpCode::None, 0);
    else if (!Client && Server && Server->GetServerState() == ERodinWSServerState::Running)
        SetStatus(Panel, TEXT("Waiting for the Rodin webpage to connect."));
}

void URodinBridgeSubsystem::EnsureListening()
{
    if (bDeinitializing || Panels.IsEmpty()) return;
    if (!Server)
    {
        Server = NewObject<URodinWSServer>(this);
        Server->OnRodinWSOpened.AddDynamic(this, &ThisClass::OnNewClient);
        Server->OnRodinWSMessage.AddDynamic(this, &ThisClass::OnMessage);
        Server->OnRodinWSClosed.AddDynamic(this, &ThisClass::OnClientLeft);
        Server->OnRodinWSServerClosed.AddDynamic(this, &ThisClass::OnServerClosed);
    }
    for (auto& Entry : Panels) if (auto* Panel = Entry.Get()) SetServer(Panel, Server);
    if (bListenAttempt)
    {
        if (bStopRequested || Server->GetServerState() == ERodinWSServerState::Closing ||
            Server->GetServerState() == ERodinWSServerState::Closed) bRestartWhenClosed = true;
        return;
    }
    Server->SetMaxPayloadLength(URodinTransport::ModelMessageLimit());
    Server->SetMaxBackPressure(209715200);
    bListenAttempt = true;
    bStopRequested = false;
    for (auto& Entry : Panels) if (auto* Panel = Entry.Get()) SetStatus(Panel, TEXT("Starting the Rodin browser bridge..."));
    Server->Listen(TEXT("/*"), Port, FOnRodinWSServerListening::CreateUObject(this, &ThisClass::OnListening));
}

void URodinBridgeSubsystem::OnListening(bool bSuccess)
{
    if (bDeinitializing || Panels.IsEmpty() || bStopRequested)
    {
        Server->StopListening();
        return;
    }
    const FString Status = bSuccess ? TEXT("Waiting for the Rodin webpage to connect.")
        : FString::Printf(TEXT("Could not listen on port %d. Check whether another editor is using it, then click Generate to retry."), Port);
    for (auto& Entry : Panels) if (auto* Panel = Entry.Get())
    {
        if (!bSuccess) Panel->HandleTransportDisconnected(nullptr, 0, Status);
        SetStatus(Panel, Status);
    }
    Broadcast(bSuccess ? ERodinBridgeEvent::Listening : ERodinBridgeEvent::Error, nullptr, Status);
}

void URodinBridgeSubsystem::PrepareSubmission(URodinTaskPanel* Panel)
{
    RegisterPanel(Panel);
    ActivePanel = Panel;
    // Opening a panel starts only the local listener. Opening the webpage remains a user submission action.
    if (!Client && !IsRunningCommandlet() && !FApp::IsUnattended())
    {
        const FString URL = URodinWSServer::WebURL() + TEXT("?show=plugin");
        FPlatformProcess::LaunchURL(*URL, nullptr, nullptr);
    }
}

void URodinBridgeSubsystem::Broadcast(ERodinBridgeEvent Event, URodinWS* Socket,
    const FString& Message, ERodinWSOpCode OpCode, int32 CloseCode)
{
    const auto Snapshot = Panels;
    for (auto& Entry : Snapshot) if (auto* Panel = Entry.Get())
        Panel->ReceiveBridgeEvent(Event, Server, Socket, Message, OpCode, CloseCode);
}

void URodinBridgeSubsystem::OnNewClient(URodinWS* Socket)
{
    if (bDeinitializing || Panels.IsEmpty() || bStopRequested) { Socket->Close(); return; }
    if (Client && Client != Socket) Client->Close();
    Client = Socket;
    Broadcast(ERodinBridgeEvent::NewClient, Socket);
}

void URodinBridgeSubsystem::OnMessage(URodinWS* Socket, const FString& Message, ERodinWSOpCode OpCode)
{
    // Both layouts may be open, but each message (especially model import) must run exactly once.
    if (Socket != Client || bStopRequested || bDeinitializing) return;
    if (auto* Panel = ActivePanel.Get())
        Panel->ReceiveBridgeEvent(ERodinBridgeEvent::Message, Server, Socket, Message, OpCode, 0);
}

void URodinBridgeSubsystem::OnClientLeft(URodinWS* Socket, int32 Code, const FString& Message)
{
    if (Socket != Client) return;
    Client = nullptr;
    Broadcast(ERodinBridgeEvent::ClientLeft, Socket, Message, ERodinWSOpCode::CLOSE, Code);
}

void URodinBridgeSubsystem::UnregisterPanel(URodinTaskPanel* Panel)
{
    Panels.RemoveAll([Panel](const auto& Entry) { return !Entry.IsValid() || Entry.Get() == Panel; });
    SetServer(Panel, nullptr);
    if (auto* Pending = FindFProperty<FBoolProperty>(Panel->GetClass(), TEXT("willSend")))
        Pending->SetPropertyValue_InContainer(Panel, false);
    if (auto* Property = FindFProperty<FObjectProperty>(Panel->GetClass(), TEXT("Clients_1")))
        Property->SetObjectPropertyValue_InContainer(Panel, nullptr);
    if (ActivePanel.Get() == Panel)
    {
        ActivePanel.Reset();
        if (!Panels.IsEmpty()) ActivePanel = Panels[0];
    }
    if (Panels.IsEmpty()) StopBridge();
}

void URodinBridgeSubsystem::StopBridge()
{
    bStopRequested = true;
    bRestartWhenClosed = false;
    if (Client) { Client->Close(); Client = nullptr; }
    if (Server) Server->StopListening();
}

void URodinBridgeSubsystem::OnServerClosed()
{
    bListenAttempt = false;
    Client = nullptr;
    if (bDeinitializing) return;
    Broadcast(ERodinBridgeEvent::ServerClosed, nullptr, TEXT("Bridge listener closed."), ERodinWSOpCode::CLOSE);
    if (bRestartWhenClosed && !Panels.IsEmpty())
    {
        bRestartWhenClosed = false;
        EnsureListening();
    }
}

void URodinBridgeSubsystem::Deinitialize()
{
    bDeinitializing = true;
    Panels.Empty();
    ActivePanel.Reset();
    StopBridge();
    Super::Deinitialize();
}
