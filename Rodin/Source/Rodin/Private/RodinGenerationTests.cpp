#include "RodinGenerationConfig.h"
#include "RodinGenerationPanel.h"
#include "RodinGenerationSettings.h"
#include "RodinWSServer.h"
#if WITH_DEV_AUTOMATION_TESTS
#include "Misc/AutomationTest.h"
#include "Blueprint/WidgetTree.h"
#include "Components/Button.h"
#include "Components/ComboBoxString.h"
#include "Components/SpinBox.h"
#include "Components/CheckBox.h"
#include "Dom/JsonObject.h"
#include "Editor.h"
#include "Engine/Blueprint.h"
#include "EdGraph/EdGraph.h"
#include "K2Node_CallFunction.h"
#include "Misc/CommandLine.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "HAL/FileManager.h"
#include "Engine/TextureRenderTarget2D.h"
#include "TextureResource.h"
#include "ImageUtils.h"
#include "RenderingThread.h"
#include "Serialization/JsonSerializer.h"
#include "Slate/WidgetRenderer.h"
#include "UObject/Package.h"
#include "UObject/UnrealType.h"

namespace
{
    constexpr EAutomationTestFlags Flags = EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter;
    TArray<FString> Modes()
    {
        return {TEXT("Default"), TEXT("Detail"), TEXT("Smooth"), TEXT("Fast"), TEXT("Brilliant"),
            TEXT("gen-2.5-extreme-low"), TEXT("gen-2.5-low"), TEXT("gen-2.5-medium"), TEXT("gen-2.5-high"), TEXT("gen-2.5-extreme-high")};
    }
    bool Config(const FString& Json, TSharedPtr<FJsonObject>& Out)
    {
        TSharedPtr<FJsonObject> Root;
        if (!FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(Json), Root) || !Root) return false;
        const TSharedPtr<FJsonObject>* Task;
        if (Root->TryGetObjectField(TEXT("task"), Task)) Out = (*Task)->GetObjectField(TEXT("config"));
        else Out = Root->GetObjectField(TEXT("config"));
        return Out.IsValid();
    }
    void Select(URodinGenerationSettings* Settings, const FString& Mode)
    {
        Settings->SelectVersion(RodinGeneration::IsLegacy(Mode) ? TEXT("Gen-1.5") : RodinGeneration::IsGen25(Mode) ? TEXT("Gen-2.5") : TEXT("Gen-2"));
        if (RodinGeneration::IsLegacy(Mode)) Settings->SelectLegacyMode(Mode);
        if (RodinGeneration::IsGen25(Mode)) Settings->SelectThinkingEffort(Mode);
    }
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FRodinGenerationConfigTest, "Rodin.Generation.VersionMappingAndConstraints", Flags)
bool FRodinGenerationConfigTest::RunTest(const FString& Parameters)
{
    // Reference: Max libs/generation_config.py and _build_config. Reuse an object to catch stale fields.
    FJsonObject Config;
    FString Error;
    for (const FString& Mode : Modes()) for (const FString& Topology : {FString(TEXT("Raw")), FString(TEXT("Quad"))})
    {
        Config.SetStringField(TEXT("brilliant_mode"), TEXT("stale"));
        TestTrue(TEXT("Valid generation mapping"), RodinGeneration::Apply(Config, Mode, Topology, INT32_MAX, Error));
        TestEqual(TEXT("Wire mode"), Config.GetStringField(TEXT("mode")), RodinGeneration::IsGen25(Mode) ? FString(TEXT("Brilliant")) : Mode);
        TestEqual(TEXT("Only Gen-2.5 has thinking effort"), Config.HasField(TEXT("brilliant_mode")), RodinGeneration::IsGen25(Mode));
        if (RodinGeneration::IsGen25(Mode)) TestEqual(TEXT("Effort preserved"), Config.GetStringField(TEXT("brilliant_mode")), Mode);
        const int32 ExpectedMax = RodinGeneration::IsLegacy(Mode) ? (Topology == TEXT("Raw") ? 200000 : 100000) : RodinGeneration::IsGen25(Mode) ? (Topology == TEXT("Raw") ? 2000000 : 200000) : 1000000;
        TestEqual(TEXT("Max matches Max reference"), int32(Config.GetNumberField(TEXT("quality"))), ExpectedMax);
        TestFalse(TEXT("No implicit high poly"), Config.GetBoolField(TEXT("tenMillion")));
        RodinGeneration::Apply(Config, Mode, Topology, 0, Error);
        TestEqual(TEXT("Minimum quality"), int32(Config.GetNumberField(TEXT("quality"))), 1000);
        RodinGeneration::Apply(Config, Mode, Topology, 10000000, Error);
        const bool ExpectedHigh = Mode == TEXT("gen-2.5-extreme-high") && Topology == TEXT("Raw");
        TestEqual(TEXT("High poly availability"), Config.GetBoolField(TEXT("tenMillion")), ExpectedHigh);
        TestEqual(TEXT("High poly quality"), int32(Config.GetNumberField(TEXT("quality"))), ExpectedHigh ? 10000000 : ExpectedMax);
    }
    TestFalse(TEXT("Unknown version rejected"), RodinGeneration::Apply(Config, TEXT("gen2.5"), TEXT("Raw"), 18000, Error));
    TestFalse(TEXT("Unknown topology rejected"), RodinGeneration::Apply(Config, TEXT("Brilliant"), TEXT("Triangles"), 18000, Error));
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FRodinGenerationSubmissionTest, "Rodin.Generation.SingleAndMultiSubmission", Flags)
bool FRodinGenerationSubmissionTest::RunTest(const FString& Parameters)
{
    URodinWSServer* Server = NewObject<URodinWSServer>();
    for (const FString& Mode : Modes()) for (bool Multi : {false, true}) for (bool PBR : {false, true})
    {
        bool Loaded = false, Ready = false;
        FString Json, Id;
        if (Multi)
            Server->ST_SubmitInfo_Multi(TEXT("Image"), TEXT("offline generation audit"), TEXT("OneClick"), !PBR, PBR, true, true,
                TEXT("4K"), TEXT("Center"), {}, TEXT("Raw"), TEXT(""), TEXT("Rough"), Mode, 1, 1, 0.1f, 18000, Loaded, Ready, Json, Id);
        else
            Server->ST_SubmitInfo(TEXT("Image"), TEXT("offline generation audit"), TEXT("Manual"), !PBR, PBR, true, true,
                TEXT("4K"), TEXT("Center"), TEXT(""), TEXT("Raw"), TEXT(""), TEXT("Rough"), Mode, 1, 1, 0.1f, 18000, Loaded, Ready, Json, Id);
        TestTrue(TEXT("Submission constructed without send"), Ready && Loaded);
        TSharedPtr<FJsonObject> C;
        if (!TestTrue(TEXT("Parse submission"), Config(Json, C))) return false;
        TestEqual(TEXT("Actual wire mode"), C->GetStringField(TEXT("mode")), RodinGeneration::IsGen25(Mode) ? FString(TEXT("Brilliant")) : Mode);
        TestEqual(TEXT("Effort absent on legacy/Gen2"), C->HasField(TEXT("brilliant_mode")), RodinGeneration::IsGen25(Mode));
        TestEqual(TEXT("Material type"), C->GetObjectField(TEXT("material"))->GetArrayField(TEXT("type"))[0]->AsString(), FString(PBR ? TEXT("PBR") : TEXT("Shaded")));
        TestEqual(TEXT("Requested texture resolution"), C->GetObjectField(TEXT("material"))->GetStringField(TEXT("resolution")), FString(TEXT("4K")));
    }
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FRodinGenerationPanelTest, "Rodin.Generation.PanelInteractionAndExport", Flags)
bool FRodinGenerationPanelTest::RunTest(const FString& Parameters)
{
    if (!TestNotNull(TEXT("Editor world"), GEditor)) return false;
    UWorld* World = GEditor->GetEditorWorldContext().World();
    TSharedRef<FJsonObject> Evidence = MakeShared<FJsonObject>();
    TArray<TSharedPtr<FJsonValue>> PanelEvidence;
    for (const TCHAR* Name : {TEXT("TaskPanel"), TEXT("TaskPanel_wide")})
    {
        UBlueprint* BP = LoadObject<UBlueprint>(nullptr, *FString::Printf(TEXT("/Rodin/%s.%s"), Name, Name));
        if (!TestNotNull(TEXT("Panel blueprint"), BP)) return false;
        FString Error;
        if (!TestTrue(TEXT("Updated panel adapts"), RodinGenerationPanel::Apply(BP, Error))) { AddError(Error); return false; }
        int32 NodesBefore = 0, NodesAfter = 0, Normalizers = 0, SubmitCalls = 0;
        TArray<UEdGraph*> Graphs = BP->UbergraphPages; Graphs.Append(BP->FunctionGraphs);
        for (UEdGraph* Graph : Graphs)
        {
            NodesBefore += Graph->Nodes.Num();
            for (UEdGraphNode* Node : Graph->Nodes) if (auto* Call = Cast<UK2Node_CallFunction>(Node))
            {
                if (Call->GetFunctionName() == TEXT("NormalizeOutgoingMessage")) ++Normalizers;
                if (Call->GetFunctionName() == TEXT("ST_SubmitInfo") || Call->GetFunctionName() == TEXT("ST_SubmitInfo_Multi"))
                {
                    ++SubmitCalls;
                    for (const TCHAR* Pin : {TEXT("modeGenerationExpansion"), TEXT("quality"), TEXT("polygons")})
                    {
                        UEdGraphPin* P = Call->FindPin(Pin);
                        TestTrue(TEXT("Actual submission reads native configuration"), P && P->LinkedTo.Num() == 1 && P->LinkedTo[0]->GetOwningNode()->NodeComment == TEXT("Rodin.Generation.NativeConfiguration"));
                    }
                }
            }
        }
        TestEqual(TEXT("Both submission graph paths hooked"), SubmitCalls, 2);
        TestEqual(TEXT("All websocket Send endpoints normalized"), Normalizers, 7);
        TestTrue(TEXT("Repeat adaptation"), RodinGenerationPanel::Apply(BP, Error));
        for (UEdGraph* Graph : Graphs) NodesAfter += Graph->Nodes.Num();
        TestEqual(TEXT("No duplicate graph nodes"), NodesAfter, NodesBefore);
        auto* Panel = CreateWidget<URodinTaskPanel>(World, TSubclassOf<UUserWidget>(BP->GeneratedClass.Get()));
        if (!TestNotNull(TEXT("Native panel parent"), Panel)) return false;
        TSharedRef<SWidget> Slate = Panel->TakeWidget();
        auto* S = Panel->Settings();
        if (!TestNotNull(TEXT("Shared generation controls"), S)) return false;
        auto* Resolution = Cast<UComboBoxString>(Panel->GetWidgetFromName(TEXT("ComboBoxString")));
        if (!TestNotNull(TEXT("Resolution dropdown"), Resolution)) return false;
        TestEqual(TEXT("Default version"), S->Version, FString(TEXT("Gen-2.5")));
        TestEqual(TEXT("Default effort"), Panel->GenerationMode(), FString(TEXT("gen-2.5-medium")));
        TestEqual(TEXT("Default resolution"), Resolution->GetSelectedOption(), FString(TEXT("4K")));
        const FString Export = TEXT("{\"type\":\"fetch_material_config_return\",\"config\":{\"mode\":\"Fast\",\"brilliant_mode\":\"stale\",\"material\":{\"type\":[\"Shaded\"],\"resolution\":\"1K\"}}}");
        TArray<TSharedPtr<FJsonValue>> ModeEvidence;
        for (const FString& Mode : Modes())
        {
            Select(S, Mode);
            TSharedPtr<FJsonObject> C;
            const FString Message = Panel->NormalizeOutgoingMessage(Export);
            if (!TestTrue(TEXT("Export builds valid config"), Config(Message, C))) return false;
            TestEqual(TEXT("Export mode equals selection"), C->GetStringField(TEXT("mode")), RodinGeneration::IsGen25(Mode) ? FString(TEXT("Brilliant")) : Mode);
            TestEqual(TEXT("Export clears stale effort"), C->HasField(TEXT("brilliant_mode")), RodinGeneration::IsGen25(Mode));
            if (RodinGeneration::IsGen25(Mode)) TestEqual(TEXT("Export effort matches selection"), C->GetStringField(TEXT("brilliant_mode")), Mode);
            if (Mode == TEXT("Fast"))
            {
                TestEqual(TEXT("Legacy Fast restricted to 1K"), Resolution->GetSelectedOption(), FString(TEXT("1K")));
                TestEqual(TEXT("Only one Fast texture option"), Resolution->GetOptionCount(), 1);
            }
            auto E = MakeShared<FJsonObject>(); E->SetStringField(TEXT("selected_mode"), Mode); E->SetObjectField(TEXT("export_config"), C);
            ModeEvidence.Add(MakeShared<FJsonValueObject>(E));
        }
        S->SelectVersion(TEXT("Gen-2.5"));
        S->SelectThinkingEffort(TEXT("gen-2.5-extreme-high"));
        S->SelectTopology(TEXT("Raw")); S->SetQuality(24000); S->SetHighPoly(true);
        TestEqual(TEXT("High poly enabled"), Panel->GenerationQuality(), 10000000);
        S->SelectTopology(TEXT("Quad"));
        TestFalse(TEXT("Switching topology resets high poly"), S->bTenMillion);
        TestEqual(TEXT("Standard quality restored"), Panel->GenerationQuality(), 24000);
        S->SetQuality(900000); TestEqual(TEXT("Quad limit applied"), Panel->GenerationQuality(), 200000);
        S->SelectVersion(TEXT("Gen-1.5")); TestTrue(TEXT("Legacy clamp applied"), Panel->GenerationQuality() <= 100000);
        S->SelectVersion(TEXT("Gen-2.5")); S->SelectThinkingEffort(TEXT("gen-2.5-medium")); S->SelectTopology(TEXT("Raw")); S->SetQuality(18000);
        auto* PBR = Cast<UButton>(Panel->GetWidgetFromName(TEXT("mat_PBR_BTN")));
        auto* Shaded = Cast<UButton>(Panel->GetWidgetFromName(TEXT("mat_Shaded_BTN")));
        PBR->OnClicked.Broadcast();
        TestTrue(TEXT("PBR cache selected"), FindFProperty<FBoolProperty>(Panel->GetClass(), TEXT("bMatPBR"))->GetPropertyValue_InContainer(Panel));
        TestEqual(TEXT("Material switch preserves 4K"), Resolution->GetSelectedOption(), FString(TEXT("4K")));
        Shaded->OnClicked.Broadcast();
        TestTrue(TEXT("Shaded cache selected"), FindFProperty<FBoolProperty>(Panel->GetClass(), TEXT("bMatShaded"))->GetPropertyValue_InContainer(Panel));
        TestEqual(TEXT("No task envelope remains unchanged"), Panel->NormalizeOutgoingMessage(TEXT("{\"type\":\"fetch_task_return\",\"task\":null}")), FString(TEXT("{\"type\":\"fetch_task_return\",\"task\":null}")));
        if (FParse::Param(FCommandLine::Get(), TEXT("RodinRenderPanels")))
        {
            const FVector2D Size(FString(Name).Contains(TEXT("wide")) ? 1080 : 500, 1200);
            FWidgetRenderer Renderer(true);
            UTextureRenderTarget2D* Target = Renderer.DrawWidget(Slate, Size);
            FlushRenderingCommands();
            TArray<FColor> Pixels;
            FReadSurfaceDataFlags ReadFlags; ReadFlags.SetLinearToGamma(false);
            if (TestNotNull(TEXT("Panel rendering target"), Target) && TestTrue(TEXT("Read panel pixels"), Target->GameThread_GetRenderTargetResource()->ReadPixels(Pixels, ReadFlags)))
            {
                TArray64<uint8> PNG;
                FImageUtils::PNGCompressImageArray(int32(Size.X), int32(Size.Y), Pixels, PNG);
                FString Dir = FPaths::ProjectSavedDir() / TEXT("RodinPanelPreviews"); IFileManager::Get().MakeDirectory(*Dir, true);
                TestTrue(TEXT("Save panel screenshot"), FFileHelper::SaveArrayToFile(PNG, *(Dir / (FString(Name) + TEXT(".png")))));
            }
        }
        auto Item = MakeShared<FJsonObject>(); Item->SetStringField(TEXT("panel"), Name); Item->SetArrayField(TEXT("modes"), ModeEvidence); PanelEvidence.Add(MakeShared<FJsonValueObject>(Item));
        Panel->RemoveFromParent();
    }
    Evidence->SetArrayField(TEXT("panels"), PanelEvidence);
    FString Json; FJsonSerializer::Serialize(Evidence, TJsonWriterFactory<>::Create(&Json));
    FFileHelper::SaveStringToFile(Json, *(FPaths::ProjectSavedDir() / TEXT("generation-panel-evidence.json")));
    return true;
}
#endif
