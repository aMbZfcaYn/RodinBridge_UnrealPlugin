#include "RodinTransport.h"
#include "RodinTransportPanel.h"
#include "RodinGenerationSettings.h"
#include "RodinWSServer.h"
#if WITH_DEV_AUTOMATION_TESTS
#include "RodinWSServerInternal.h"
#include "RodinModelBundle.h"
#include "Async/Async.h"
#include "Async/TaskGraphInterfaces.h"
#include "Misc/AutomationTest.h"
#include "Misc/Base64.h"
#include "Misc/ConfigCacheIni.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "Misc/ScopeExit.h"
#include "HAL/FileManager.h"
#include "Editor.h"
#include "Engine/Blueprint.h"
#include "EdGraph/EdGraph.h"
#include "K2Node_AsyncAction.h"
#include "K2Node_CallFunction.h"
#include "K2Node_SwitchEnum.h"
#include "Components/Button.h"
#include "Components/TextBlock.h"
#include "Sockets.h"
#include "SocketSubsystem.h"
#include "IPAddress.h"
#include "UObject/UnrealType.h"
#include <string>

namespace
{
    constexpr auto TransportFlags = EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter;
    bool PumpUntil(TFunctionRef<bool()> Done, double Timeout = 30)
    {
        const double Deadline = FPlatformTime::Seconds() + Timeout;
        while (!Done() && FPlatformTime::Seconds() < Deadline)
        {
            FTaskGraphInterface::Get().ProcessThreadUntilIdle(ENamedThreads::GameThread);
            FPlatformProcess::Sleep(0.002f);
        }
        return Done();
    }
    bool SendAll(FSocket* Socket, const uint8* Data, int32 Count)
    {
        while (Count > 0)
        {
            int32 Sent = 0;
            if (!Socket->Send(Data, Count, Sent) || Sent <= 0) return false;
            Count -= Sent; Data += Sent;
        }
        return true;
    }
    FSocket* Connect(int32 Port)
    {
        auto* Subsystem = ISocketSubsystem::Get(PLATFORM_SOCKETSUBSYSTEM);
        FSocket* Socket = Subsystem->CreateSocket(NAME_Stream, TEXT("Rodin offline transport regression"), false);
        auto Address = Subsystem->CreateInternetAddr(); bool Valid;
        Address->SetIp(TEXT("127.0.0.1"), Valid); Address->SetPort(Port);
        Socket->SetNonBlocking(false); Socket->SetNoDelay(true);
        if (!Socket->Connect(*Address)) { Subsystem->DestroySocket(Socket); return nullptr; }
        const ANSICHAR* Handshake = "GET / HTTP/1.1\r\nHost: 127.0.0.1\r\nUpgrade: websocket\r\nConnection: Upgrade\r\nSec-WebSocket-Key: dGhlIHNhbXBsZSBub25jZQ==\r\nSec-WebSocket-Version: 13\r\n\r\n";
        if (!SendAll(Socket, reinterpret_cast<const uint8*>(Handshake), FCStringAnsi::Strlen(Handshake))) { Subsystem->DestroySocket(Socket); return nullptr; }
        uint8 Response[4096] = {}; int32 Read = 0;
        if (!Socket->Wait(ESocketWaitConditions::WaitForRead, FTimespan::FromSeconds(5)) || !Socket->Recv(Response, 4095, Read) || Read <= 0 || std::string(reinterpret_cast<char*>(Response), Read).find("101") == std::string::npos)
        { Subsystem->DestroySocket(Socket); return nullptr; }
        return Socket;
    }
    bool Header(FSocket* Socket, uint64 Length, uint8 Op = 0x81)
    {
        uint8 Frame[14] = {Op, 0xff};
        for (int32 I = 0; I < 8; ++I) Frame[2 + I] = uint8(Length >> ((7 - I) * 8));
        Frame[10] = 1; Frame[11] = 2; Frame[12] = 3; Frame[13] = 4;
        return SendAll(Socket, Frame, 14);
    }
    bool Payload(FSocket* Socket, const std::string& Message)
    {
        if (!Header(Socket, Message.size())) return false;
        TArray<uint8> Buffer; Buffer.SetNumUninitialized(256 * 1024);
        const uint8 Mask[] = {1,2,3,4};
        for (size_t Offset = 0; Offset < Message.size();)
        {
            const int32 Count = int32(FMath::Min<size_t>(Buffer.Num(), Message.size() - Offset));
            for (int32 I = 0; I < Count; ++I) Buffer[I] = uint8(Message[Offset + I]) ^ Mask[(Offset + I) & 3];
            if (!SendAll(Socket, Buffer.GetData(), Count)) return false;
            Offset += Count;
        }
        return true;
    }
    struct FClientResult { bool Ok = false; FString Error; int64 MessageBytes = 0; };
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FRodinTransportFbxBundleTest, "Rodin.Transport.FbxBundle", TransportFlags)
bool FRodinTransportFbxBundleTest::RunTest(const FString& Parameters)
{
    const FString Cache = FPaths::ProjectSavedDir() / TEXT("Rodin") / FGuid::NewGuid().ToString(EGuidFormats::Digits);
    ON_SCOPE_EXIT { IFileManager::Get().DeleteDirectory(*Cache, false, true); };
    const FString Message = TEXT(R"json({"type":"send_model","data":{"files":[
        {"filename":"shaded.png","format":"png","content":"data:image/png;base64,AQ=="},
        {"filename":"base_basic_shaded.fbx","format":"fbx","content":"data:model/fbx;base64,Ag=="},
        {"filename":"Walk.fbx","format":"fbx","content":"Aw=="}
    ]}})json");
    FString Manifest, Error;
    if (!TestTrue(TEXT("Save every supported file"), RodinModelBundle::Save(Message, Cache, Manifest, Error))) return false;
    TestEqual(TEXT("Return a transfer manifest"), FPaths::GetExtension(Manifest), FString(TEXT("rodinbundle")));
    const FString Folder = FPaths::GetPath(Manifest);
    TArray<uint8> Bytes;
    int32 Expected = 0;
    for (const TCHAR* Name : {TEXT("shaded.png"), TEXT("base_basic_shaded.fbx"), TEXT("Walk.fbx")})
    {
        ++Expected;
        if (TestTrue(TEXT("Preserve filename and payload"), FFileHelper::LoadFileToArray(Bytes, *(Folder / Name)) && Bytes.Num() == 1))
            TestEqual(TEXT("Decoded file content"), int32(Bytes[0]), Expected);
    }
    FString SecondManifest;
    TestTrue(TEXT("A repeated transfer gets its own cache"), RodinModelBundle::Save(Message, Cache, SecondManifest, Error) && SecondManifest != Manifest);
    const FString Invalid = Message.Replace(TEXT("Aw=="), TEXT("!bad"));
    TestFalse(TEXT("A corrupt second FBX fails the transfer"), RodinModelBundle::Save(Invalid, Cache, SecondManifest, Error));
    TestTrue(TEXT("Report offending filename"), Error.Contains(TEXT("Walk.fbx")) && SecondManifest.IsEmpty());
    TArray<FString> Directories;
    IFileManager::Get().FindFiles(Directories, *(Cache / TEXT("*")), false, true);
    TestEqual(TEXT("No partial files are retained"), Directories.Num(), 2);
    const FString Traversal = Message.Replace(TEXT("Walk.fbx"), TEXT("../Walk.fbx"));
    TestFalse(TEXT("Reject filenames outside the transfer folder"), RodinModelBundle::Save(Traversal, Cache, SecondManifest, Error));
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FRodinTransportPanelTest, "Rodin.Transport.PanelLimitsAndRecovery", TransportFlags)
bool FRodinTransportPanelTest::RunTest(const FString& Parameters)
{
    TestEqual(TEXT("Default model message ceiling"), URodinTransport::ModelMessageLimit(), int64(512) * 1024 * 1024);
    TestEqual(TEXT("Small diagnostics retained"), URodinTransport::SummarizeMessage(TEXT("hello")), FString(TEXT("hello")));
    TestFalse(TEXT("Base64 omitted even in short messages"), URodinTransport::SummarizeMessage(TEXT("data:model/usdz;base64,secret")).Contains(TEXT("secret")));
    TestTrue(TEXT("Large logs are bounded"), URodinTransport::SummarizeMessage(FString::ChrN(10000, TEXT('x'))).Len() < 200);
    int32 Previous = 0; const bool HadPrevious = GConfig->GetInt(TEXT("Rodin.Transport"), TEXT("MaxIncomingMessageMiB"), Previous, GEngineIni);
    GConfig->SetInt(TEXT("Rodin.Transport"), TEXT("MaxIncomingMessageMiB"), 256, GEngineIni);
    TestEqual(TEXT("INI override honored"), URodinTransport::ModelMessageLimit(), int64(256) * 1024 * 1024);
    GConfig->SetInt(TEXT("Rodin.Transport"), TEXT("MaxIncomingMessageMiB"), 99999, GEngineIni);
    TestEqual(TEXT("Limit bounded for UE arrays"), URodinTransport::ModelMessageLimit(), int64(1024) * 1024 * 1024);
    if (HadPrevious) GConfig->SetInt(TEXT("Rodin.Transport"), TEXT("MaxIncomingMessageMiB"), Previous, GEngineIni);
    else GConfig->RemoveKey(TEXT("Rodin.Transport"), TEXT("MaxIncomingMessageMiB"), GEngineIni);
    for (const TCHAR* Name : {TEXT("TaskPanel"), TEXT("TaskPanel_wide")})
    {
        UBlueprint* BP = LoadObject<UBlueprint>(nullptr, *FString::Printf(TEXT("/Rodin/%s.%s"), Name, Name));
        FString Error;
        if (!TestTrue(TEXT("Transport panel adapted"), RodinTransportPanel::Apply(BP, Error))) { AddError(Error); return false; }
        TArray<UEdGraph*> Graphs = BP->UbergraphPages; Graphs.Append(BP->FunctionGraphs);
        int32 Before = 0, After = 0, Limits = 0, Left = 0;
        for (auto* Graph : Graphs)
        {
            Before += Graph->Nodes.Num();
            for (UEdGraphNode* Node : Graph->Nodes)
            {
                if (auto* Function = Cast<UK2Node_CallFunction>(Node))
                {
                    if (Function->GetFunctionName() == TEXT("SetMaxPayloadLength"))
                    {
                        ++Limits; auto* In = Function->FindPinChecked(TEXT("InMaxPayloadLength"));
                        TestTrue(TEXT("No hard-coded 100 MiB override"), In->LinkedTo.Num() == 1 && In->LinkedTo[0]->GetOwningNode()->NodeComment == TEXT("Rodin.Transport.ConfiguredLimit"));
                    }
                    if (Function->GetFunctionName() == TEXT("PrintString"))
                    {
                        auto* In = Function->FindPinChecked(TEXT("InString"));
                        TestTrue(TEXT("All blueprint diagnostics bounded"), In->LinkedTo.Num() == 1 && In->LinkedTo[0]->GetOwningNode()->NodeComment == TEXT("Rodin.Transport.BoundedLog"));
                    }
                }
                if (auto* Dispatch = Cast<UK2Node_SwitchEnum>(Node))
                    if (Node->NodeComment == TEXT("Rodin.Transport.SharedBridgeDispatch"))
                    {
                        ++Left;
                        auto* Pin = Dispatch->FindPinChecked(FName(*StaticEnum<ERodinBridgeEvent>()->GetNameStringByValue(int64(ERodinBridgeEvent::ClientLeft))));
                        TestEqual(TEXT("Disconnected event wired"), Pin->LinkedTo.Num(), 1);
                    }
            }
        }
        TestEqual(TEXT("Exactly one effective limit"), Limits, 1); TestEqual(TEXT("One client disconnect event"), Left, 1);
        TestTrue(TEXT("Repeat transport adaptation"), RodinTransportPanel::Apply(BP, Error));
        for (auto* Graph : Graphs) After += Graph->Nodes.Num(); TestEqual(TEXT("No duplicate migration nodes"), After, Before);
        auto* Panel = CreateWidget<URodinTaskPanel>(GEditor->GetEditorWorldContext().World(), TSubclassOf<UUserWidget>(BP->GeneratedClass.Get()));
        Panel->TakeWidget();
        auto* ClientProperty = FindFProperty<FObjectProperty>(Panel->GetClass(), TEXT("Clients_1"));
        auto* Pending = FindFProperty<FBoolProperty>(Panel->GetClass(), TEXT("willSend"));
        auto* Submit = Panel->GetWidgetFromName(TEXT("Submit_BTN"));
        URodinWS* First = NewObject<URodinWS>(); URodinWS* Next = NewObject<URodinWS>();
        Panel->HandleTransportConnected(First); Pending->SetPropertyValue_InContainer(Panel, true); Submit->SetIsEnabled(false);
        Panel->HandleTransportDisconnected(First, 1006, TEXT("Received too big message"));
        TestFalse(TEXT("No stale queued task after disconnect"), Pending->GetPropertyValue_InContainer(Panel));
        TestTrue(TEXT("Retry enabled"), Submit->GetIsEnabled());
        TestNull(TEXT("Stale socket cleared"), ClientProperty->GetObjectPropertyValue_InContainer(Panel));
        TestTrue(TEXT("Actionable size status"), Cast<UTextBlock>(Panel->GetWidgetFromName(TEXT("TaskQueue")))->GetText().ToString().Contains(TEXT("512 MiB")));
        Panel->HandleTransportConnected(Next); Pending->SetPropertyValue_InContainer(Panel, true);
        Panel->HandleTransportDisconnected(First, 1006, TEXT("late close"));
        TestEqual(TEXT("Late close preserves current socket"), ClientProperty->GetObjectPropertyValue_InContainer(Panel), static_cast<UObject*>(Next));
        TestTrue(TEXT("Late close preserves queued task"), Pending->GetPropertyValue_InContainer(Panel));
        Panel->RemoveFromParent();
    }
    return true;
}


IMPLEMENT_SIMPLE_AUTOMATION_TEST(FRodinAutoBridgeTest, "Rodin.Transport.WindowAutoListenAndLifecycle", TransportFlags)
bool FRodinAutoBridgeTest::RunTest(const FString& Parameters)
{
    auto* Bridge = GEditor->GetEditorSubsystem<URodinBridgeSubsystem>();
    auto MakePanel = [this](const TCHAR* Name)
    {
        auto* BP = LoadObject<UBlueprint>(nullptr, *FString::Printf(TEXT("/Rodin/%s.%s"), Name, Name));
        FString Error;
        if (!BP || !RodinTransportPanel::Apply(BP, Error)) { AddError(Error); return static_cast<URodinTaskPanel*>(nullptr); }
        return CreateWidget<URodinTaskPanel>(GEditor->GetEditorWorldContext().World(), TSubclassOf<UUserWidget>(BP->GeneratedClass.Get()));
    };
    auto* First = MakePanel(TEXT("TaskPanel"));
    auto* Wide = MakePanel(TEXT("TaskPanel_wide"));
    if (!First || !Wide) return false;
    TSharedPtr<SWidget> FirstSlate = First->TakeWidget();
    TSharedPtr<SWidget> WideSlate;
    FSocket* Browser = nullptr;
    ON_SCOPE_EXIT
    {
        if (Browser) { Browser->Close(); ISocketSubsystem::Get(PLATFORM_SOCKETSUBSYSTEM)->DestroySocket(Browser); }
        FirstSlate.Reset(); WideSlate.Reset();
        PumpUntil([&] { return !Bridge->GetServer() || Bridge->GetServer()->GetServerState() == ERodinWSServerState::Closed; });
    };
    if (!TestTrue(TEXT("Opening a panel starts listening without Generate"), PumpUntil([&]
        { return Bridge->GetServer() && Bridge->GetServer()->GetServerState() == ERodinWSServerState::Running; }))) return false;
    auto* Server = Bridge->GetServer();
    auto* ServerProperty = FindFProperty<FObjectProperty>(First->GetClass(), TEXT("Rodin WS Server"));
    TestEqual(TEXT("Legacy submission uses the shared server"), ServerProperty->GetObjectPropertyValue_InContainer(First), static_cast<UObject*>(Server));
    auto* Pending = FindFProperty<FBoolProperty>(First->GetClass(), TEXT("willSend"));
    TestFalse(TEXT("Opening a panel does not queue generation"), Pending->GetPropertyValue_InContainer(First));
    TestTrue(TEXT("Waiting status is visible"), PumpUntil([&] { return Cast<UTextBlock>(First->GetWidgetFromName(TEXT("TaskQueue")))->GetText().ToString().Contains(TEXT("Waiting")); }));
    WideSlate = Wide->TakeWidget();
    TestEqual(TEXT("Both layouts share a single listener"), Bridge->GetServer(), Server);
    Browser = Connect(URodinBridgeSubsystem::Port);
    if (!TestNotNull(TEXT("A browser connects before Generate"), Browser)) return false;
    if (!TestTrue(TEXT("Connection event reaches the panel"), PumpUntil([&] { return Bridge->GetClient() != nullptr; }))) return false;
    auto* Connected = Bridge->GetClient();
    auto* WideClient = FindFProperty<FObjectProperty>(Wide->GetClass(), TEXT("Clients_1"));
    TestEqual(TEXT("Both layouts see the connected browser"), WideClient->GetObjectPropertyValue_InContainer(Wide), static_cast<UObject*>(Connected));
    auto CheckMaterialReply = [&]
    {
        if (!Payload(Browser, std::string(R"({"type":"fetch_material_config"})"))) return false;
        uint32 Available = 0;
        if (!PumpUntil([&] { return Browser->HasPendingData(Available) && Available > 0; }, 10)) return false;
        TArray<uint8> Response; Response.SetNumUninitialized(Available);
        int32 Read = 0;
        if (!Browser->Recv(Response.GetData(), Response.Num(), Read)) return false;
        const std::string Text(reinterpret_cast<const char*>(Response.GetData()), Read);
        const size_t Match = Text.find("fetch_material_config_return");
        if (Match == std::string::npos || Text.find("fetch_material_config_return", Match + 1) != std::string::npos) return false;
        const double Settled = FPlatformTime::Seconds() + 0.05;
        PumpUntil([&] { return FPlatformTime::Seconds() >= Settled; }, 0.2);
        return !Browser->HasPendingData(Available);
    };
    TestTrue(TEXT("Two open layouts dispatch each webpage message only once"), CheckMaterialReply());
    // Closing one layout must leave the browser and the other layout usable, without retaining a queued task.
    Pending->SetPropertyValue_InContainer(First, true);
    FirstSlate.Reset();
    TestFalse(TEXT("Closing a panel clears its queued generation"), Pending->GetPropertyValue_InContainer(First));
    TestTrue(TEXT("Closing one layout preserves the connection"), Connected->IsConnected());
    TestEqual(TEXT("Listener survives with another panel open"), Server->GetServerState(), ERodinWSServerState::Running);
    TestTrue(TEXT("Existing webpage export configuration works without generation"), CheckMaterialReply());
    TestFalse(TEXT("Webpage requests do not queue generation"), FindFProperty<FBoolProperty>(Wide->GetClass(), TEXT("willSend"))->GetPropertyValue_InContainer(Wide));
    Wide->PrepareBridgeSubmission();
    TestEqual(TEXT("Generate preparation reuses the listener"), Bridge->GetServer(), Server);
    TestEqual(TEXT("Generate preparation reuses the browser socket"), Bridge->GetClient(), Connected);
    Browser->Close(); ISocketSubsystem::Get(PLATFORM_SOCKETSUBSYSTEM)->DestroySocket(Browser); Browser = nullptr;
    TestTrue(TEXT("Disconnect clears the active client"), PumpUntil([&] { return !Bridge->GetClient(); }));
    TestEqual(TEXT("Disconnect keeps the listener available"), Server->GetServerState(), ERodinWSServerState::Running);
    Browser = Connect(URodinBridgeSubsystem::Port);
    if (!TestNotNull(TEXT("Webpage reconnects without Generate"), Browser)) return false;
    TestTrue(TEXT("Reconnect updates panel state"), PumpUntil([&] { return Bridge->GetClient() != nullptr; }));
    TestTrue(TEXT("Reconnected webpage receives one valid response"), CheckMaterialReply());
    Browser->Close(); ISocketSubsystem::Get(PLATFORM_SOCKETSUBSYSTEM)->DestroySocket(Browser); Browser = nullptr;
    WideSlate.Reset();
    TestTrue(TEXT("Closing the final panel releases the port"), PumpUntil([&] { return Server->GetServerState() == ERodinWSServerState::Closed; }));
    // Immediately close during Starting, then reopen before its callback arrives.
    FirstSlate = First->TakeWidget();
    FirstSlate.Reset();
    WideSlate = Wide->TakeWidget();
    TestTrue(TEXT("Immediate close/reopen recovers from a pending listen"), PumpUntil([&] { return Server->GetServerState() == ERodinWSServerState::Running; }));
    WideSlate.Reset();
    TestTrue(TEXT("Immediate reopen listener is released"), PumpUntil([&] { return Server->GetServerState() == ERodinWSServerState::Closed; }));

    // A bind failure must be visible and retryable, rather than silently waiting forever.
    auto* Sockets = ISocketSubsystem::Get(PLATFORM_SOCKETSUBSYSTEM);
    FSocket* Occupied = Sockets->CreateSocket(NAME_Stream, TEXT("Rodin occupied-port regression"), false);
    ON_SCOPE_EXIT { Occupied->Close(); Sockets->DestroySocket(Occupied); };
    auto Address = Sockets->CreateInternetAddr(); Address->SetAnyAddress(); Address->SetPort(URodinBridgeSubsystem::Port);
    if (!TestTrue(TEXT("Reserve bridge port"), Occupied->Bind(*Address) && Occupied->Listen(1))) return false;
    AddExpectedError(TEXT("Failed to start RodinWS server."), EAutomationExpectedErrorFlags::Contains, 1);
    FirstSlate = First->TakeWidget();
    TestTrue(TEXT("Bind failure is reported in the panel"), PumpUntil([&]
    {
        return Cast<UTextBlock>(First->GetWidgetFromName(TEXT("TaskQueue")))->GetText().ToString().Contains(TEXT("Could not listen")) &&
            Server->GetServerState() == ERodinWSServerState::Closed;
    }));
    Occupied->Close();
    First->PrepareBridgeSubmission();
    TestTrue(TEXT("Retry starts the listener after the port is released"), PumpUntil([&] { return Server->GetServerState() == ERodinWSServerState::Running; }));
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FRodinLargeTransferTest, "Rodin.Transport.LargeModelLoopbackAndOversizeRecovery", TransportFlags)
bool FRodinLargeTransferTest::RunTest(const FString& Parameters)
{
    // Real TCP/WebSocket, the bundled server, and the production decode/save path. No webpage or generation credits.
    auto Server = MakeShared<TRodinWSServerInternal<false>, ESPMode::ThreadSafe>();
    const int64 Limit = URodinTransport::ModelMessageLimit(); Server->SetMaxPayloadLength(Limit);
    bool Listening = false, Received = false, Saved = false, Complete = false, ServerClosed = false, OversizedRejected = false;
    int32 CloseCode = 0, OpenCount = 0; FString CloseReason, SavedPath;
    int64 ReceivedBytes = 0;
    TStrongObjectPtr<URodinWSServer> Decoder(NewObject<URodinWSServer>());
    Server->OnOpened().BindLambda([&](URodinWS*) { ++OpenCount; });
    Server->OnClosed().BindLambda([&](URodinWS*, int32 Code, const FString& Reason) { CloseCode = Code; CloseReason = Reason; OversizedRejected |= Code == 1006 && Reason.Contains(TEXT("too big")); });
    Server->OnMessage().BindLambda([&](URodinWS* Socket, TArray<uint8> Data, ERodinWSOpCode Code)
    {
        if (Code != ERodinWSOpCode::TEXT) return;
        ReceivedBytes = Data.Num();
        if (Data.Num() > 100 * 1024 * 1024)
        {
            Received = true;
            const FUTF8ToTCHAR Text(reinterpret_cast<const ANSICHAR*>(Data.GetData()), Data.Num());
            FString Json(Text.Length(), Text.Get()); Data.Empty();
            Decoder->ST_MessageParse(Json, Saved, SavedPath);
            Socket->Send(Saved ? TEXT("saved") : TEXT("save failed"));
        }
        else { Complete = true; Socket->Send(TEXT("ready")); }
    });
    // Allocate an ephemeral local port instead of touching the user's bridge endpoint.
    auto* SS = ISocketSubsystem::Get(PLATFORM_SOCKETSUBSYSTEM);
    FSocket* Reserve = SS->CreateSocket(NAME_Stream, TEXT("Rodin test port"), false);
    auto Address = SS->CreateInternetAddr(); bool Valid; Address->SetIp(TEXT("127.0.0.1"), Valid); Address->SetPort(0);
    if (!Reserve->Bind(*Address)) { SS->DestroySocket(Reserve); AddError(TEXT("Cannot allocate loopback port")); return false; }
    Reserve->GetAddress(*Address);
    const int32 Port = Address->GetPort(); Reserve->Close(); SS->DestroySocket(Reserve);
    Server->Listen(TEXT("127.0.0.1"), TEXT("/*"), Port, FOnRodinWSServerListening::CreateLambda([&](bool Success) { Listening = Success; }),
        FOnServerClosed::CreateLambda([&]() { ServerClosed = true; }));
    ON_SCOPE_EXIT
    {
        Server->Close(); PumpUntil([&] { return ServerClosed; }, 5);
        if (!SavedPath.IsEmpty()) IFileManager::Get().Delete(*SavedPath); // Only our generated file in the isolated project.
    };
    if (!TestTrue(TEXT("Loopback server listening"), PumpUntil([&] { return Listening; }, 5))) return false;
    auto Client = Async(EAsyncExecution::Thread, [Port, Limit]()
    {
        FClientResult Result;
        FSocket* Socket = Connect(Port);
        if (!Socket) { Result.Error = TEXT("Initial websocket handshake failed"); return Result; }
        auto* Subsystem = ISocketSubsystem::Get(PLATFORM_SOCKETSUBSYSTEM);
        ON_SCOPE_EXIT { if (Socket) { Socket->Close(); Subsystem->DestroySocket(Socket); } };
        const int32 RawBytes = 80 * 1024 * 1024 + 1; // Divisible by 3, decodes to a repeated 0x5a byte pattern.
        const std::string Prefix = "{\"type\":\"send_model\",\"data\":{\"files\":[{\"content\":\"data:model/usdz;base64,";
        const size_t Encoded = size_t(RawBytes / 3) * 4;
        std::string Json; Json.reserve(Prefix.size() + Encoded + 10); Json += Prefix;
        for (size_t I = 0; I < Encoded; I += 4) Json += "Wlpa";
        Json += "\"}]}}"; Result.MessageBytes = Json.size();
        if (!Payload(Socket, Json)) { Result.Error = TEXT("Large model socket send failed"); return Result; }
        Json.clear(); Json.shrink_to_fit();
        uint8 Response[128] = {}; int32 Count = 0;
        if (!Socket->Wait(ESocketWaitConditions::WaitForRead, FTimespan::FromSeconds(40)) || !Socket->Recv(Response, 127, Count) || std::string(reinterpret_cast<char*>(Response), Count).find("saved") == std::string::npos)
        { Result.Error = TEXT("Large model acknowledgement missing"); return Result; }
        // Same connection must still work after parsing and disk IO.
        if (!Payload(Socket, "{\"type\":\"ping_after_large_model\"}")) { Result.Error = TEXT("Post-transfer send failed"); return Result; }
        if (!Socket->Wait(ESocketWaitConditions::WaitForRead, FTimespan::FromSeconds(10)) || !Socket->Recv(Response, 127, Count) || std::string(reinterpret_cast<char*>(Response), Count).find("ready") == std::string::npos)
        { Result.Error = TEXT("Post-transfer connection lost"); return Result; }
        // Oversized header is rejected without allocating or sending 512 MiB.
        if (!Header(Socket, uint64(Limit) + 1)) { Result.Error = TEXT("Oversized frame header send failed"); return Result; }
        if (!Socket->Wait(ESocketWaitConditions::WaitForRead, FTimespan::FromSeconds(5))) { Result.Error = TEXT("Oversized peer not closed"); return Result; }
        Socket->Recv(Response, 127, Count);
        Socket->Close(); Subsystem->DestroySocket(Socket); Socket = nullptr;
        // A rejected client must not kill the listening server.
        Socket = Connect(Port);
        if (!Socket || !Payload(Socket, "{\"type\":\"ping_after_reconnect\"}")) { Result.Error = TEXT("Reconnect after rejection failed"); return Result; }
        if (!Socket->Wait(ESocketWaitConditions::WaitForRead, FTimespan::FromSeconds(10)) || !Socket->Recv(Response, 127, Count) || std::string(reinterpret_cast<char*>(Response), Count).find("ready") == std::string::npos)
        { Result.Error = TEXT("Reconnected client cannot exchange messages"); return Result; }
        Result.Ok = true; return Result;
    });
    // Keep the editor responsive to socket callbacks while the independent client sends.
    if (!TestTrue(TEXT("Large transfer completes within deadline"), PumpUntil([&] { return Client.IsReady(); }, 55)))
    { Client.Wait(); return false; }
    const FClientResult Result = Client.Get();
    if (!Result.Ok) AddError(Result.Error);
    TestTrue(TEXT("Received message larger than former 100 MiB ceiling"), Received && Result.MessageBytes > 100 * 1024 * 1024);
    TestTrue(TEXT("Large model saved by production parser"), Saved);
    TestEqual(TEXT("Decoded model byte count"), IFileManager::Get().FileSize(*SavedPath), int64(80 * 1024 * 1024 + 1));
    TArray<uint8> Bytes;
    if (TestTrue(TEXT("Read saved model"), FFileHelper::LoadFileToArray(Bytes, *SavedPath)))
    {
        bool Correct = true; for (uint8 Byte : Bytes) if (Byte != 0x5a) { Correct = false; break; }
        TestTrue(TEXT("All decoded bytes match synthetic source"), Correct);
    }
    // Let pending close notifications arrive, including the rejection reason from the first client.
    TestTrue(TEXT("Socket remains usable after transfer"), Complete);
    TestTrue(TEXT("Reconnect opens a second client"), OpenCount >= 2);
    TestTrue(TEXT("Oversize reason available in close callback"), OversizedRejected);
    AddInfo(FString::Printf(TEXT("Large loopback model: %lld wire bytes, %lld decoded bytes; new cap %lld bytes. Last close code=%d reason=%s"),
        Result.MessageBytes, IFileManager::Get().FileSize(*SavedPath), Limit, CloseCode, *CloseReason));
    return Result.Ok;
}
#endif
