#include "RodinGenerationConfig.h"
#include "Dom/JsonObject.h"
#include "Serialization/JsonReader.h"
#include "Serialization/JsonSerializer.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "HAL/FileManager.h"

namespace RodinGeneration
{
bool IsLegacy(const FString& Mode)
{
    return Mode == TEXT("Default") || Mode == TEXT("Detail") || Mode == TEXT("Smooth") || Mode == TEXT("Fast");
}
bool IsGen25(const FString& Mode)
{
    return Mode == TEXT("gen-2.5-extreme-low") || Mode == TEXT("gen-2.5-low") ||
        Mode == TEXT("gen-2.5-medium") || Mode == TEXT("gen-2.5-high") || Mode == TEXT("gen-2.5-extreme-high");
}
bool HighPolyAvailable(const FString& Mode, const FString& Polygons)
{
    return Mode == TEXT("gen-2.5-extreme-high") && Polygons == TEXT("Raw");
}
int32 MaxQuality(const FString& Mode, const FString& Polygons)
{
    if (IsLegacy(Mode)) return Polygons == TEXT("Quad") ? 100000 : 200000;
    if (IsGen25(Mode)) return Polygons == TEXT("Quad") ? 200000 : 2000000;
    return 1000000;
}
bool Apply(FJsonObject& Config, const FString& Mode, const FString& Polygons, int32 Quality, FString& Error)
{
    Error.Reset();
    if (!IsLegacy(Mode) && !IsGen25(Mode) && Mode != TEXT("Brilliant"))
    {
        Error = TEXT("Choose a supported generation version and mode.");
        return false;
    }
    if (Polygons != TEXT("Raw") && Polygons != TEXT("Quad"))
    {
        Error = TEXT("Choose Raw or Quad topology.");
        return false;
    }
    Config.SetStringField(TEXT("mode"), IsGen25(Mode) ? TEXT("Brilliant") : Mode);
    Config.RemoveField(TEXT("brilliant_mode"));
    if (IsGen25(Mode)) Config.SetStringField(TEXT("brilliant_mode"), Mode);
    const bool bHighPoly = HighPolyAvailable(Mode, Polygons) && Quality == HighPolyQuality;
    Config.SetBoolField(TEXT("tenMillion"), bHighPoly);
    Config.SetStringField(TEXT("polygons"), Polygons);
    Config.SetNumberField(TEXT("quality"), bHighPoly ? HighPolyQuality : FMath::Clamp(Quality, MinQuality, MaxQuality(Mode, Polygons)));
    return true;
}
namespace
{
    const TCHAR* TextureModeKey = TEXT("texture_mode");
    const TCHAR* SharpKey = TEXT("sharp_texture");
    const TCHAR* SuperresKey = TEXT("superres_texture");
    const TCHAR* DelightKey = TEXT("texture_delight");

    const TCHAR* WireTextureMode(ERodinTextureMode Mode)
    {
        switch (Mode)
        {
        case ERodinTextureMode::ExtremeLow: return TEXT("extreme-low");
        case ERodinTextureMode::Low: return TEXT("low");
        case ERodinTextureMode::High: return TEXT("high");
        case ERodinTextureMode::ExtremeHigh: return TEXT("extreme-high");
        case ERodinTextureMode::Legacy: return TEXT("legacy");
        default: return TEXT("medium");
        }
    }
}

FString ResolutionWireValue(const FString& Mode, bool bHigh)
{
    return Mode == TEXT("Fast") ? TEXT("1K") : bHigh ? TEXT("4K") : TEXT("2K");
}

FString ResolutionLabel(const FString& Mode, const FRodinTextureSettings& Texture, bool bHigh)
{
    if (IsGen25(Mode))
    {
        if (Texture.Mode == ERodinTextureMode::ExtremeHigh) return bHigh ? TEXT("12K") : TEXT("6K");
        if (Texture.Enhancement == ERodinTextureEnhancement::Sharp) return bHigh ? TEXT("8K") : TEXT("4K");
    }
    return ResolutionWireValue(Mode, bHigh);
}

void ApplyTexture(FJsonObject& Config, const FString& Mode, const FRodinTextureSettings& Texture)
{
    if (!IsGen25(Mode))
    {
        for (const TCHAR* Key : {TextureModeKey, SharpKey, SuperresKey, DelightKey}) Config.RemoveField(Key);
        return;
    }
    const bool bEnhancementAllowed = Texture.Mode != ERodinTextureMode::ExtremeHigh;
    Config.SetStringField(TextureModeKey, WireTextureMode(Texture.Mode));
    Config.SetBoolField(SharpKey, bEnhancementAllowed && Texture.Enhancement == ERodinTextureEnhancement::Sharp);
    Config.SetBoolField(SuperresKey, bEnhancementAllowed && Texture.Enhancement == ERodinTextureEnhancement::HD);
    Config.SetBoolField(DelightKey, Texture.bDelight);
}

void AuditSentMessage(const FString& Message)
{
    TSharedPtr<FJsonObject> Root;
    if (!FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(Message), Root) || !Root) return;
    FString Type;
    Root->TryGetStringField(TEXT("type"), Type);
    const TSharedPtr<FJsonObject>* Task = nullptr;
    const TSharedPtr<FJsonObject>* Config = nullptr;
    if (Type == TEXT("fetch_task_return") && Root->TryGetObjectField(TEXT("task"), Task))
        (*Task)->TryGetObjectField(TEXT("config"), Config);
    else if (Type == TEXT("fetch_material_config_return")) Root->TryGetObjectField(TEXT("config"), Config);
    if (!Config) return;
    TSharedRef<FJsonObject> Audit = MakeShared<FJsonObject>();
    Audit->SetStringField(TEXT("sent_at_utc"), FDateTime::UtcNow().ToIso8601());
    Audit->SetStringField(TEXT("type"), Type);
    FString Sid;
    Root->TryGetStringField(TEXT("sid"), Sid);
    if (Sid.IsEmpty() && Task) (*Task)->TryGetStringField(TEXT("id"), Sid);
    Audit->SetStringField(TEXT("sid"), Sid);
    // Deliberately omit prompts, images, condition data, and authentication fields.
    TSharedRef<FJsonObject> SafeConfig = MakeShared<FJsonObject>();
    for (const TCHAR* Key : {TEXT("mode"), TEXT("brilliant_mode"), TEXT("material"), TEXT("quality"), TEXT("polygons"), TEXT("tenMillion"), TEXT("type"),
        TextureModeKey, SharpKey, SuperresKey, DelightKey})
        if (const TSharedPtr<FJsonValue>* Value = (*Config)->Values.Find(Key)) SafeConfig->SetField(Key, *Value);
    Audit->SetObjectField(TEXT("config"), SafeConfig);
    FString Json;
    FJsonSerializer::Serialize(Audit, TJsonWriterFactory<>::Create(&Json));
    UE_LOG(LogTemp, Display, TEXT("Rodin outbound configuration: %s"), *Json);
    const FString Directory = FPaths::ProjectSavedDir() / TEXT("Rodin");
    IFileManager::Get().MakeDirectory(*Directory, true);
    FFileHelper::SaveStringToFile(Json, *(Directory / (Task ? TEXT("last-submitted-config.json") : TEXT("last-export-config.json"))), FFileHelper::EEncodingOptions::ForceUTF8WithoutBOM);
}
}
