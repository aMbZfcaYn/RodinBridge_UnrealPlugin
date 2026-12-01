#include "RodinGenerationConfig.h"
#include "RodinGenerationPanel.h"
#include "RodinGenerationSettings.h"
#include "RodinPanelStyle.h"
#include "RodinWSServer.h"
#if WITH_DEV_AUTOMATION_TESTS
#include "Misc/AutomationTest.h"
#include "Blueprint/WidgetTree.h"
#include "Components/Button.h"
#include "Components/ComboBoxString.h"
#include "Components/EditableText.h"
#include "Components/SpinBox.h"
#include "Components/TextBlock.h"
#include "Components/VerticalBox.h"
#include "Components/WidgetSwitcher.h"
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

    const TCHAR* TextureKeys[] = {TEXT("texture_mode"), TEXT("sharp_texture"), TEXT("superres_texture"), TEXT("texture_delight")};

    void CheckChoiceGroup(FAutomationTestBase& Test, URodinTaskPanel* Panel,
        std::initializer_list<const TCHAR*> Choices, const TCHAR* Selected)
    {
        for (const TCHAR* Name : Choices)
        {
            auto* Button = Cast<UButton>(Panel->GetWidgetFromName(Name));
            if (!Test.TestNotNull(Name, Button)) continue;
            const bool bSelected = FCString::Strcmp(Name, Selected) == 0;
            Test.TestEqual(FString(Name) + TEXT(" background"), Button->GetBackgroundColor(),
                bSelected ? RodinPanelStyle::SelectedChoice : RodinPanelStyle::UnselectedChoice);
            Test.TestEqual(FString(Name) + TEXT(" opaque content"), Button->GetColorAndOpacity(), FLinearColor::White);
            Test.TestTrue(FString(Name) + TEXT(" enabled"), Button->GetIsEnabled());
        }
    }

    void CheckTextureConfig(FAutomationTestBase& Test, const FJsonObject& Config, const TCHAR* Mode,
        bool bSharp = false, bool bHD = false, bool bDelight = false)
    {
        if (!Mode)
        {
            for (const TCHAR* Key : TextureKeys) Test.TestFalse(Key, Config.HasField(Key));
            return;
        }
        FString ActualMode;
        Test.TestTrue(TEXT("Texture mode is a string"), Config.TryGetStringField(TextureKeys[0], ActualMode));
        Test.TestEqual(TEXT("Texture mode"), ActualMode, FString(Mode));
        const bool Expected[] = {bSharp, bHD, bDelight};
        for (int32 Index = 0; Index < UE_ARRAY_COUNT(Expected); ++Index)
        {
            bool bValue = false;
            Test.TestTrue(TextureKeys[Index + 1], Config.TryGetBoolField(TextureKeys[Index + 1], bValue));
            Test.TestEqual(TextureKeys[Index + 1], bValue, Expected[Index]);
        }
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
                TEXT("4K"), TEXT("Center"), {}, TEXT("Raw"), TEXT(""), TEXT("Rough"), Mode, 1, 1, 0.1f, 18000, Loaded, Ready, Json, Id, {});
        else
            Server->ST_SubmitInfo(TEXT("Image"), TEXT("offline generation audit"), TEXT("Manual"), !PBR, PBR, true, true,
                TEXT("4K"), TEXT("Center"), TEXT(""), TEXT("Raw"), TEXT(""), TEXT("Rough"), Mode, 1, 1, 0.1f, 18000, Loaded, Ready, Json, Id, {});
        TestTrue(TEXT("Submission constructed without send"), Ready && Loaded);
        TSharedPtr<FJsonObject> C;
        if (!TestTrue(TEXT("Parse submission"), Config(Json, C))) return false;
        TestEqual(TEXT("Generation requests FBX"), C->GetStringField(TEXT("model")), FString(TEXT("fbx")));
        TestEqual(TEXT("Actual wire mode"), C->GetStringField(TEXT("mode")), RodinGeneration::IsGen25(Mode) ? FString(TEXT("Brilliant")) : Mode);
        TestEqual(TEXT("Effort absent on legacy/Gen2"), C->HasField(TEXT("brilliant_mode")), RodinGeneration::IsGen25(Mode));
        TestEqual(TEXT("Material type"), C->GetObjectField(TEXT("material"))->GetArrayField(TEXT("type"))[0]->AsString(), FString(PBR ? TEXT("PBR") : TEXT("Shaded")));
        TestEqual(TEXT("Requested texture resolution"), C->GetObjectField(TEXT("material"))->GetStringField(TEXT("resolution")), FString(TEXT("4K")));
        CheckTextureConfig(*this, *C, RodinGeneration::IsGen25(Mode) ? TEXT("medium") : nullptr);
    }
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FRodinTextureConfigTest, "Rodin.Generation.TextureModeMatrix", Flags)
bool FRodinTextureConfigTest::RunTest(const FString& Parameters)
{
    const TCHAR* WireModes[] = {TEXT("extreme-low"), TEXT("low"), TEXT("medium"), TEXT("high"), TEXT("extreme-high"), TEXT("legacy")};
    FJsonObject Json;
    for (int32 Index = 0; Index < UE_ARRAY_COUNT(WireModes); ++Index)
    for (ERodinTextureEnhancement Enhancement : {ERodinTextureEnhancement::Off, ERodinTextureEnhancement::HD, ERodinTextureEnhancement::Sharp})
    for (bool bDelight : {false, true})
    for (bool bHigh : {false, true})
    {
        FRodinTextureSettings Texture;
        Texture.Mode = static_cast<ERodinTextureMode>(Index);
        Texture.Enhancement = Enhancement;
        Texture.bDelight = bDelight;
        const bool bExtreme = Texture.Mode == ERodinTextureMode::ExtremeHigh;
        const bool bSharp = !bExtreme && Enhancement == ERodinTextureEnhancement::Sharp;
        const bool bHD = !bExtreme && Enhancement == ERodinTextureEnhancement::HD;
        const FString Wire = bHigh ? TEXT("4K") : TEXT("2K");
        const FString Label = bExtreme ? (bHigh ? TEXT("12K") : TEXT("6K")) : bSharp ? (bHigh ? TEXT("8K") : TEXT("4K")) : Wire;
        for (const FString Geometry : {FString(TEXT("gen-2.5-extreme-low")), FString(TEXT("gen-2.5-extreme-high"))})
        {
            RodinGeneration::ApplyTexture(Json, Geometry, Texture);
            CheckTextureConfig(*this, Json, WireModes[Index], bSharp, bHD, bDelight);
            TestEqual(TEXT("Texture label is independent of geometry effort"), RodinGeneration::ResolutionLabel(Geometry, Texture, bHigh), Label);
            TestEqual(TEXT("Display label does not change the wire value"), RodinGeneration::ResolutionWireValue(Geometry, bHigh), Wire);
        }
        RodinGeneration::ApplyTexture(Json, TEXT("Brilliant"), Texture);
        CheckTextureConfig(*this, Json, nullptr);
        TestEqual(TEXT("Gen-2 ignores saved texture settings"), RodinGeneration::ResolutionLabel(TEXT("Brilliant"), Texture, bHigh), Wire);
        RodinGeneration::ApplyTexture(Json, TEXT("gen-2.5-medium"), Texture);
        RodinGeneration::ApplyTexture(Json, TEXT("Fast"), Texture);
        CheckTextureConfig(*this, Json, nullptr);
        TestEqual(TEXT("Fast always uses 1K"), RodinGeneration::ResolutionLabel(TEXT("Fast"), Texture, bHigh), FString(TEXT("1K")));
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
                    for (const TCHAR* Pin : {TEXT("modeGenerationExpansion"), TEXT("quality"), TEXT("polygons"), TEXT("resolution_mat"), TEXT("TextureSettings")})
                    {
                        UEdGraphPin* P = Call->FindPin(Pin);
                        TestTrue(FString::Printf(TEXT("%s %s reads native %s"), Name, *Call->GetFunctionName().ToString(), Pin),
                            P && P->LinkedTo.Num() == 1 && P->LinkedTo[0]->GetOwningNode()->NodeComment == TEXT("Rodin.Generation.NativeConfiguration"));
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
        auto* Workflow = Cast<UComboBoxString>(Panel->GetWidgetFromName(TEXT("ModeWindowsClick")));
        auto* MaterialGroup = Cast<UVerticalBox>(Panel->GetWidgetFromName(TEXT("RodinMaterialGroup")));
        auto* Options = Cast<UVerticalBox>(S->GetParent());
        if (!TestTrue(TEXT("Workflow and material group are in the generation column"),
            Options && Workflow && MaterialGroup && Workflow->GetParent() == Options && MaterialGroup->GetParent() == Options)) return false;
        TestTrue(TEXT("Workflow precedes texture and generation controls"), Options->GetChildIndex(Workflow) < Options->GetChildIndex(S));
        TestTrue(TEXT("Material row is in the collapsible group"), Panel->GetWidgetFromName(TEXT("A_matSelect"))->GetParent() == MaterialGroup);

        auto* Single = Cast<UButton>(Panel->GetWidgetFromName(TEXT("Button_213")));
        auto* Multi = Cast<UButton>(Panel->GetWidgetFromName(TEXT("switchImg_BTN")));
        auto* SingleLabel = Cast<UTextBlock>(Panel->GetWidgetFromName(TEXT("Text_LoadImage")));
        if (!TestTrue(TEXT("Image mode controls exist"), Single && Multi && SingleLabel)) return false;
        auto* SinglePath = FindFProperty<FStrProperty>(Panel->GetClass(), TEXT("Image Path"));
        auto* MultiPaths = FindFProperty<FMapProperty>(Panel->GetClass(), TEXT("Image Path_list_0"));
        if (!TestTrue(TEXT("Legacy per-mode image inputs exist"), SinglePath && MultiPaths)) return false;
        FScriptMapHelper Paths(MultiPaths, MultiPaths->ContainerPtrToValuePtr<void>(Panel));
        int32 Key = 0;
        FString MultiPath = TEXT("multi.png");
        FString EmptyPath;
        Single->OnClicked.Broadcast();
        TestTrue(TEXT("Single button selects the single preview"), Panel->IsSingleReferenceSelected());
        TestFalse(TEXT("Empty single preview is not ready to submit"), Panel->HasSelectedReference());
        SinglePath->SetPropertyValue_InContainer(Panel, TEXT("single.png"));
        CheckChoiceGroup(*this, Panel, {TEXT("Button_213"), TEXT("switchImg_BTN")}, TEXT("Button_213"));
        for (int32 Click = 0; Click < 2; ++Click)
        {
            Multi->OnClicked.Broadcast();
            TestFalse(TEXT("Re-clicking Multi-view keeps multi selected"), Panel->IsSingleReferenceSelected());
            TestFalse(TEXT("An image in the single slot does not satisfy Multi-view"), Panel->HasSelectedReference());
        }
        Paths.AddPair(&Key, &EmptyPath);
        TestFalse(TEXT("An empty multi slot is not ready to submit"), Panel->HasSelectedReference());
        Paths.AddPair(&Key, &MultiPath);
        TestTrue(TEXT("Multi-view uses its own image paths"), Panel->HasSelectedReference());
        CheckChoiceGroup(*this, Panel, {TEXT("Button_213"), TEXT("switchImg_BTN")}, TEXT("switchImg_BTN"));
        for (int32 Click = 0; Click < 2; ++Click)
        {
            Single->OnClicked.Broadcast();
            TestTrue(TEXT("Re-clicking Single Image keeps single selected"), Panel->IsSingleReferenceSelected());
            TestTrue(TEXT("Returning to Single Image preserves its input"), Panel->HasSelectedReference());
        }
        SinglePath->SetPropertyValue_InContainer(Panel, FString());
        TestFalse(TEXT("Multi-view paths do not satisfy Single Image"), Panel->HasSelectedReference());
        Multi->OnClicked.Broadcast();
        TestTrue(TEXT("Returning to Multi-view preserves its input"), Panel->HasSelectedReference());
        Paths.EmptyValues();
        Single->OnClicked.Broadcast();
        TestEqual(TEXT("Single Image label is fixed"), SingleLabel->GetText().ToString(), FString(TEXT("Single Image")));

        const auto CheckLegacyButtons = [&](std::initializer_list<const TCHAR*> Choices, const TCHAR* Selected)
        {
            if (auto* Button = Cast<UButton>(Panel->GetWidgetFromName(Selected))) Button->OnClicked.Broadcast();
            CheckChoiceGroup(*this, Panel, Choices, Selected);
        };
        CheckLegacyButtons({TEXT("image_BBOX_BTN"), TEXT("text_BBOX_BTN")}, TEXT("text_BBOX_BTN"));
        CheckLegacyButtons({TEXT("image_BBOX_BTN"), TEXT("text_BBOX_BTN")}, TEXT("image_BBOX_BTN"));
        for (const TCHAR* NameChoice : {TEXT("G_BBox"), TEXT("G_Voxel"), TEXT("G_PointCloud"), TEXT("G_None")})
            CheckLegacyButtons({TEXT("G_None"), TEXT("G_BBox"), TEXT("G_Voxel"), TEXT("G_PointCloud")}, NameChoice);

        const auto* Prompt = Cast<UEditableText>(Panel->GetWidgetFromName(TEXT("userInputText")));
        const auto* PromptLabel = Cast<UTextBlock>(Panel->GetWidgetFromName(TEXT("TextBlock_169")));
        if (!TestTrue(TEXT("Prompt input and label exist"), Prompt && PromptLabel)) return false;
        TestEqual(TEXT("Prompt matches its label font size"), Prompt->GetFont().Size, PromptLabel->GetFont().Size);

        const FString Export = TEXT("{\"type\":\"fetch_material_config_return\",\"config\":{\"mode\":\"Fast\",\"brilliant_mode\":\"stale\",\"material\":{\"type\":[\"Shaded\"],\"resolution\":\"1K\"}}}");
        TArray<TSharedPtr<FJsonValue>> ModeEvidence;
        for (const FString& Mode : Modes())
        {
            Select(S, Mode);
            TSharedPtr<FJsonObject> C;
            const FString Message = Panel->NormalizeOutgoingMessage(Export);
            if (!TestTrue(TEXT("Export builds valid config"), Config(Message, C))) return false;
            TestEqual(TEXT("Web export requests FBX"), C->GetStringField(TEXT("model")), FString(TEXT("fbx")));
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
        CheckChoiceGroup(*this, Panel, {TEXT("mat_PBR_BTN"), TEXT("mat_Shaded_BTN")}, TEXT("mat_PBR_BTN"));
        TestTrue(TEXT("PBR cache selected"), FindFProperty<FBoolProperty>(Panel->GetClass(), TEXT("bMatPBR"))->GetPropertyValue_InContainer(Panel));
        TestEqual(TEXT("Material switch preserves 4K"), Resolution->GetSelectedOption(), FString(TEXT("4K")));
        Shaded->OnClicked.Broadcast();
        CheckChoiceGroup(*this, Panel, {TEXT("mat_PBR_BTN"), TEXT("mat_Shaded_BTN")}, TEXT("mat_Shaded_BTN"));
        TestTrue(TEXT("Shaded cache selected"), FindFProperty<FBoolProperty>(Panel->GetClass(), TEXT("bMatShaded"))->GetPropertyValue_InContainer(Panel));
        TestEqual(TEXT("No task envelope remains unchanged"), Panel->NormalizeOutgoingMessage(TEXT("{\"type\":\"fetch_task_return\",\"task\":null}")), FString(TEXT("{\"type\":\"fetch_task_return\",\"task\":null}")));
        auto* Family = Cast<UComboBoxString>(S->GetWidgetFromName(TEXT("RodinTextureFamily")));
        auto* Effort = Cast<UComboBoxString>(S->GetWidgetFromName(TEXT("RodinTextureEffort")));
        auto* Enhancement = Cast<UComboBoxString>(S->GetWidgetFromName(TEXT("RodinTextureEnhancement")));
        auto* Delight = Cast<UCheckBox>(S->GetWidgetFromName(TEXT("RodinTextureDelight")));
        auto* Group = S->GetWidgetFromName(TEXT("RodinTextureGroup"));
        if (!TestTrue(TEXT("Texture controls installed in the panel"), Family && Effort && Enhancement && Delight && Group)) return false;
        TestEqual(TEXT("Default texture family"), Family->GetSelectedOption(), FString(TEXT("Native")));
        TestEqual(TEXT("Default texture effort"), Effort->GetSelectedOption(), FString(TEXT("Medium")));
        Family->SetSelectedOption(TEXT("Legacy"));
        Enhancement->SetSelectedOption(TEXT("8K"));
        Delight->OnCheckStateChanged.Broadcast(true);
        TestEqual(TEXT("High tier follows the new display label"), Resolution->GetSelectedOption(), FString(TEXT("8K")));
        Resolution->SetSelectedOption(TEXT("4K"));
        TestEqual(TEXT("4K displayed for Basic with Sharp"), Panel->GenerationMaterialResolution(), FString(TEXT("2K")));
        Workflow->SetSelectedOption(TEXT("Manual"));
        TestEqual(TEXT("Manual removes the entire material and resolution row"), MaterialGroup->GetVisibility(), ESlateVisibility::Collapsed);
        TestEqual(TEXT("Manual removes the Gen-2.5 texture heading and controls"), Group->GetVisibility(), ESlateVisibility::Collapsed);
        TestTrue(TEXT("Manual keeps geometry controls"), S->IsVisible());
        auto* WorkflowState = FindFProperty<FStrProperty>(Panel->GetClass(), TEXT("Mode Windows Click"));
        if (!TestNotNull(TEXT("Workflow submission state"), WorkflowState)) return false;
        TestEqual(TEXT("Manual reaches the legacy submission state"), WorkflowState->GetPropertyValue_InContainer(Panel), FString(TEXT("Manual")));
        S->SelectVersion(TEXT("Gen-1.5"));
        TestEqual(TEXT("Manual keeps Gen-1.5 texture controls collapsed"), Group->GetVisibility(), ESlateVisibility::Collapsed);
        S->SelectVersion(TEXT("Gen-2"));
        TestEqual(TEXT("Manual keeps Gen-2 material controls collapsed"), MaterialGroup->GetVisibility(), ESlateVisibility::Collapsed);
        S->SelectVersion(TEXT("Gen-2.5"));
        Workflow->SetSelectedOption(TEXT("OneClick"));
        TestEqual(TEXT("OneClick restores material controls"), MaterialGroup->GetVisibility(), ESlateVisibility::Visible);
        TestEqual(TEXT("OneClick restores texture controls"), Group->GetVisibility(), ESlateVisibility::Visible);
        TestEqual(TEXT("OneClick restores texture family"), Family->GetSelectedOption(), FString(TEXT("Legacy")));
        TestEqual(TEXT("OneClick restores enhancement"), Enhancement->GetSelectedOption(), FString(TEXT("8K")));
        TestTrue(TEXT("OneClick restores De-light"), Delight->IsChecked());
        TestEqual(TEXT("OneClick restores the chosen resolution tier"), Resolution->GetSelectedOption(), FString(TEXT("4K")));
        TSharedPtr<FJsonObject> TextureConfig;
        if (!TestTrue(TEXT("Parse current export settings"), Config(Panel->NormalizeOutgoingMessage(Export), TextureConfig))) return false;
        CheckTextureConfig(*this, *TextureConfig, TEXT("legacy"), true, false, true);
        TestEqual(TEXT("Export sends the Basic wire value"), TextureConfig->GetObjectField(TEXT("material"))->GetStringField(TEXT("resolution")), FString(TEXT("2K")));

        auto* Server = NewObject<URodinWSServer>();
        bool bLoaded = false, bReady = false;
        FString Task, Id;
        Server->ST_SubmitInfo_Multi(TEXT("Image"), TEXT("texture snapshot"), TEXT("Manual"), true, false, false, true,
            Panel->GenerationMaterialResolution(), TEXT("Center"), {}, TEXT("Raw"), TEXT(""), TEXT("Rough"), Panel->GenerationMode(),
            1, 1, 0.1f, Panel->GenerationQuality(), bLoaded, bReady, Task, Id, Panel->GenerationTextureSettings());
        if (!TestTrue(TEXT("Task written before fetching"), bLoaded && bReady)) return false;
        Family->SetSelectedOption(TEXT("Native"));
        Effort->SetSelectedOption(TEXT("Extreme High"));
        TestFalse(TEXT("Extreme High disables enhancement"), Enhancement->GetIsEnabled());
        TestEqual(TEXT("Extreme High clears enhancement"), Enhancement->GetSelectedOption(), FString(TEXT("Off")));
        TestEqual(TEXT("Basic Extreme High displays 6K"), Resolution->GetSelectedOption(), FString(TEXT("6K")));
        TestEqual(TEXT("Fetch leaves submitted task intact"), Panel->NormalizeOutgoingMessage(Task), Task);
        if (!TestTrue(TEXT("Parse submitted task"), Config(Task, TextureConfig))) return false;
        CheckTextureConfig(*this, *TextureConfig, TEXT("legacy"), true, false, true);
        if (!TestTrue(TEXT("Parse updated export settings"), Config(Panel->NormalizeOutgoingMessage(Export), TextureConfig))) return false;
        CheckTextureConfig(*this, *TextureConfig, TEXT("extreme-high"), false, false, true);

        S->SelectVersion(TEXT("Gen-2"));
        TestTrue(TEXT("Gen-2 hides extra controls"), Group->GetVisibility() == ESlateVisibility::Collapsed);
        TestEqual(TEXT("Gen-2 has two tiers"), Resolution->GetOptionCount(), 2);
        TestEqual(TEXT("Gen-2 preserves Basic tier"), Resolution->GetSelectedOption(), FString(TEXT("2K")));
        if (!TestTrue(TEXT("Parse Gen-2 export settings"), Config(Panel->NormalizeOutgoingMessage(Export), TextureConfig))) return false;
        CheckTextureConfig(*this, *TextureConfig, nullptr);
        Select(S, TEXT("Fast"));
        TestTrue(TEXT("Gen-1.5 shows disabled extra controls"), Group->GetVisibility() == ESlateVisibility::Visible && !Group->GetIsEnabled());
        TestFalse(TEXT("Fast resolution cannot be edited"), Resolution->GetIsEnabled());
        S->SelectVersion(TEXT("Gen-2.5"));
        TestEqual(TEXT("Switching back restores Basic and Extreme High"), Resolution->GetSelectedOption(), FString(TEXT("6K")));
        Effort->SetSelectedOption(TEXT("Medium"));
        TestEqual(TEXT("Leaving Extreme High does not restore forced-off enhancement"), Enhancement->GetSelectedOption(), FString(TEXT("Off")));
        Resolution->SetSelectedOption(TEXT("4K"));
        if (FParse::Param(FCommandLine::Get(), TEXT("RodinRenderPanels")))
        {
            const FVector2D Size(FString(Name).Contains(TEXT("wide")) ? 1080 : 500, 1200);
            for (const FString& View : {FString(TEXT("OneClick")), FString(TEXT("Manual")), FString(TEXT("Text"))})
            {
                if (View == TEXT("Text"))
                {
                    CastChecked<UButton>(Panel->GetWidgetFromName(TEXT("text_BBOX_BTN")))->OnClicked.Broadcast();
                }
                else
                {
                    Workflow->SetSelectedOption(View);
                    (View == TEXT("Manual") ? Multi : Single)->OnClicked.Broadcast();
                }
                FWidgetRenderer Renderer(false);
                UTextureRenderTarget2D* Target = Renderer.DrawWidget(Slate, Size);
                if (Target) Renderer.DrawWidget(Target, Slate, Size, 0.f);
                FlushRenderingCommands();
                TArray<FColor> Pixels;
                FReadSurfaceDataFlags ReadFlags; ReadFlags.SetLinearToGamma(false);
                if (TestNotNull(TEXT("Panel rendering target"), Target) && TestTrue(TEXT("Read panel pixels"), Target->GameThread_GetRenderTargetResource()->ReadPixels(Pixels, ReadFlags)))
                {
                    TArray64<uint8> PNG;
                    FImageUtils::PNGCompressImageArray(int32(Size.X), int32(Size.Y), Pixels, PNG);
                    FString Dir = FPaths::ProjectSavedDir() / TEXT("RodinPanelPreviews"); IFileManager::Get().MakeDirectory(*Dir, true);
                    TestTrue(TEXT("Save panel screenshot"), FFileHelper::SaveArrayToFile(PNG, *(Dir / (FString::Printf(TEXT("%s-%s.png"), Name, *View)))));
                }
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
