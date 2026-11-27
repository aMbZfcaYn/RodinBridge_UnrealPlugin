#pragma once
#include "CoreMinimal.h"
#include "RodinTextureSettings.h"
class FJsonObject;

namespace RodinGeneration
{
    constexpr const TCHAR* ModelFormat = TEXT("fbx");
    constexpr int32 MinQuality = 1000;
    constexpr int32 DefaultQuality = 18000;
    constexpr int32 HighPolyQuality = 10000000;
    bool IsLegacy(const FString& Mode);
    bool IsGen25(const FString& Mode);
    bool HighPolyAvailable(const FString& Mode, const FString& Polygons);
    int32 MaxQuality(const FString& Mode, const FString& Polygons);
    bool Apply(FJsonObject& Config, const FString& Mode, const FString& Polygons, int32 Quality, FString& Error);
    FString ResolutionLabel(const FString& Mode, const FRodinTextureSettings& Texture, bool bHigh);
    FString ResolutionWireValue(const FString& Mode, bool bHigh);
    void ApplyTexture(FJsonObject& Config, const FString& Mode, const FRodinTextureSettings& Texture);
    void AuditSentMessage(const FString& Message);
}
