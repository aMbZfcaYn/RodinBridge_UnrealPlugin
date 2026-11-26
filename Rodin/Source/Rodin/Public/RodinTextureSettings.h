#pragma once

#include "CoreMinimal.h"
#include "RodinTextureSettings.generated.h"

UENUM(BlueprintType)
enum class ERodinTextureMode : uint8
{
    ExtremeLow,
    Low,
    Medium,
    High,
    ExtremeHigh,
    Legacy
};

UENUM(BlueprintType)
enum class ERodinTextureEnhancement : uint8
{
    Off,
    HD,
    Sharp
};

USTRUCT(BlueprintType)
struct RODIN_API FRodinTextureSettings
{
    GENERATED_BODY()

    UPROPERTY() ERodinTextureMode Mode = ERodinTextureMode::Medium;
    UPROPERTY() ERodinTextureEnhancement Enhancement = ERodinTextureEnhancement::Off;
    UPROPERTY() bool bDelight = false;
};
