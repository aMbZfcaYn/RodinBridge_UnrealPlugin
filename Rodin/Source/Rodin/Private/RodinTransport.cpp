#include "RodinTransport.h"
#include "Misc/ConfigCacheIni.h"

int64 URodinTransport::ModelMessageLimit()
{
    int32 MiB = 512;
    if (GConfig) GConfig->GetInt(TEXT("Rodin.Transport"), TEXT("MaxIncomingMessageMiB"), MiB, GEngineIni);
    // Both the protocol and UE's transient arrays have finite index/length ranges.
    return int64(FMath::Clamp(MiB, 1, 1024)) * 1024 * 1024;
}
FString URodinTransport::SummarizeMessage(const FString& Message)
{
    if (Message.Len() <= 2048 && !Message.Contains(TEXT("base64,"))) return Message;
    return FString::Printf(TEXT("Rodin message: %d characters (payload omitted; see transport byte-count log)."), Message.Len());
}
