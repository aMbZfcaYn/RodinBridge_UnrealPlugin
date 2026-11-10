#pragma once

#include "CoreMinimal.h"
#include "EditorSubsystem.h"
#include "RodinWSServer.h"
#include "RodinBridgeSubsystem.generated.h"

class URodinTaskPanel;

UENUM(BlueprintType)
enum class ERodinBridgeEvent : uint8
{
    Listening,
    Error,
    NewClient,
    Message,
    ClientLeft,
    ServerClosed
};

/** One browser bridge per editor, shared by the two task-panel layouts. */
UCLASS()
class RODIN_API URodinBridgeSubsystem : public UEditorSubsystem
{
    GENERATED_BODY()
public:
    static constexpr int32 Port = 61893;
    void RegisterPanel(URodinTaskPanel* Panel);
    void UnregisterPanel(URodinTaskPanel* Panel);
    void PrepareSubmission(URodinTaskPanel* Panel);
    virtual void Deinitialize() override;
    URodinWSServer* GetServer() const { return Server; }
    URodinWS* GetClient() const { return Client; }
private:
    UPROPERTY(Transient) TObjectPtr<URodinWSServer> Server;
    UPROPERTY(Transient) TObjectPtr<URodinWS> Client;
    TArray<TWeakObjectPtr<URodinTaskPanel>> Panels;
    TWeakObjectPtr<URodinTaskPanel> ActivePanel;
    bool bListenAttempt = false;
    bool bStopRequested = false;
    bool bRestartWhenClosed = false;
    bool bDeinitializing = false;
    void EnsureListening();
    void OnListening(bool bSuccess);
    void StopBridge();
    void Broadcast(ERodinBridgeEvent Event, URodinWS* Socket = nullptr,
        const FString& Message = FString(), ERodinWSOpCode OpCode = ERodinWSOpCode::None, int32 CloseCode = 0);
    UFUNCTION() void OnNewClient(URodinWS* Socket);
    UFUNCTION() void OnMessage(URodinWS* Socket, const FString& Message, ERodinWSOpCode OpCode);
    UFUNCTION() void OnClientLeft(URodinWS* Socket, int32 Code, const FString& Message);
    UFUNCTION() void OnServerClosed();
};
