#pragma once
#include "CoreMinimal.h"
#include "Kismet/BlueprintFunctionLibrary.h"
#include "RodinTransport.generated.h"

/** Shared limits and bounded diagnostics for the browser bridge. */
UCLASS()
class RODIN_API URodinTransport : public UBlueprintFunctionLibrary
{
    GENERATED_BODY()
public:
    /** JSON/base64 message limit. Configure [Rodin.Transport] MaxIncomingMessageMiB in DefaultEngine.ini. */
    UFUNCTION(BlueprintPure, Category="Rodin|Transport") static int64 ModelMessageLimit();
    UFUNCTION(BlueprintPure, Category="Rodin|Transport") static FString SummarizeMessage(const FString& Message);
};
