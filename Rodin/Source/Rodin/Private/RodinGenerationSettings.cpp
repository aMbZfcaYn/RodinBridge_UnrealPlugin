#include "RodinGenerationSettings.h"
#include "RodinImport.h"
#include "RodinGenerationConfig.h"
#include "RodinPanelStyle.h"
#include "RodinTransport.h"
#include "RodinWSServer.h"
#include "Editor.h"
#include "Styling/AppStyle.h"
#include "Blueprint/WidgetTree.h"
#include "Components/Border.h"
#include "Components/Button.h"
#include "Components/CheckBox.h"
#include "Components/HorizontalBox.h"
#include "Components/HorizontalBoxSlot.h"
#include "Components/ScrollBox.h"
#include "Components/Slider.h"
#include "Components/SpinBox.h"
#include "Components/TextBlock.h"
#include "Components/VerticalBox.h"
#include "Components/VerticalBoxSlot.h"
#include "Components/WidgetSwitcher.h"
#include "Dom/JsonObject.h"
#include "Serialization/JsonSerializer.h"
#include "UObject/UnrealType.h"

namespace
{
    const TArray<FString> TextureEfforts{TEXT("Extreme-Low"), TEXT("Low"), TEXT("Medium"), TEXT("High"), TEXT("Extreme High")};
    const TArray<FString> Enhancements{TEXT("Off"), TEXT("HD"), TEXT("8K")};

    UButton* FindButton(const UUserWidget* Widget, const TCHAR* Name)
    {
        return Cast<UButton>(Widget->GetWidgetFromName(Name));
    }

    bool ReadBool(const UObject* Object, const TCHAR* Name)
    {
        const FBoolProperty* Property = FindFProperty<FBoolProperty>(Object->GetClass(), Name);
        return Property && Property->GetPropertyValue_InContainer(Object);
    }

    FString ReadString(const UObject* Object, const TCHAR* Name)
    {
        const FStrProperty* Property = FindFProperty<FStrProperty>(Object->GetClass(), Name);
        return Property ? Property->GetPropertyValue_InContainer(Object) : FString();
    }

    void StringProperty(UObject* Object, const TCHAR* Name, const FString& Value)
    {
        if (Object) if (FStrProperty* P = FindFProperty<FStrProperty>(Object->GetClass(), Name)) P->SetPropertyValue_InContainer(Object, Value);
    }
    void BoolProperty(UObject* Object, const TCHAR* Name, bool Value)
    {
        if (Object) if (FBoolProperty* P = FindFProperty<FBoolProperty>(Object->GetClass(), Name)) P->SetPropertyValue_InContainer(Object, Value);
    }
    UTextBlock* Label(UWidgetTree* Tree, const FString& Text, int32 Size = 12)
    {
        UTextBlock* W = Tree->ConstructWidget<UTextBlock>();
        W->SetText(FText::FromString(Text));
        FSlateFontInfo Font = W->GetFont(); Font.Size = Size; W->SetFont(Font);
        W->SetColorAndOpacity(FSlateColor(FLinearColor(0.82f, 0.85f, 0.9f)));
        return W;
    }
    void Add(UVerticalBox* Box, UWidget* Child, float Bottom = 8.f)
    {
        Box->AddChildToVerticalBox(Child)->SetPadding(FMargin(0, 0, 0, Bottom));
    }
    UComboBoxString* Combo(UWidgetTree* Tree, const TArray<FString>& Options, FName Name = NAME_None)
    {
        UComboBoxString* C = Tree->ConstructWidget<UComboBoxString>(UComboBoxString::StaticClass(), Name);
        for (const FString& Option : Options) C->AddOption(Option);
        RodinPanelStyle::Combo(C);
        return C;
    }
    UButton* VersionButton(UWidgetTree* Tree, UHorizontalBox* Row, const FString& Text)
    {
        UButton* B = Tree->ConstructWidget<UButton>();
        B->SetContent(Label(Tree, Text, 13));
        auto* Slot = Row->AddChildToHorizontalBox(B);
        Slot->SetSize(FSlateChildSize(ESlateSizeRule::Fill));
        Slot->SetPadding(FMargin(0, 0, 5, 0));
        B->SetToolTipText(FText::FromString(Text + TEXT(" generation")));
        CastChecked<UTextBlock>(B->GetContent())->SetColorAndOpacity(RodinPanelStyle::ChoiceText);
        return B;
    }
}

TSharedRef<SWidget> URodinGenerationSettings::RebuildWidget()
{
    if (!WidgetTree) WidgetTree = NewObject<UWidgetTree>(this, TEXT("WidgetTree"));
    if (!WidgetTree->RootWidget)
    {
        UBorder* Frame = WidgetTree->ConstructWidget<UBorder>();
        Frame->SetBrushColor(FLinearColor(0.035f, 0.045f, 0.065f));
        Frame->SetPadding(FMargin(14));
        UVerticalBox* Body = WidgetTree->ConstructWidget<UVerticalBox>();
        Frame->SetContent(Body); WidgetTree->RootWidget = Frame;
        Add(Body, Label(WidgetTree, TEXT("GENERATION"), 11), 10);
        UHorizontalBox* Versions = WidgetTree->ConstructWidget<UHorizontalBox>();
        Gen25Button = VersionButton(WidgetTree, Versions, TEXT("Gen-2.5"));
        Gen2Button = VersionButton(WidgetTree, Versions, TEXT("Gen-2"));
        Gen15Button = VersionButton(WidgetTree, Versions, TEXT("Gen-1.5"));
        Add(Body, Versions, 12);
        Gen25Button->OnClicked.AddDynamic(this, &URodinGenerationSettings::Gen25Clicked);
        Gen2Button->OnClicked.AddDynamic(this, &URodinGenerationSettings::Gen2Clicked);
        Gen15Button->OnClicked.AddDynamic(this, &URodinGenerationSettings::Gen15Clicked);
        LegacyGroup = WidgetTree->ConstructWidget<UVerticalBox>();
        Add(LegacyGroup, Label(WidgetTree, TEXT("Generation mode")), 5);
        LegacyCombo = Combo(WidgetTree, {TEXT("Default"), TEXT("Detail"), TEXT("Smooth"), TEXT("Fast")});
        Add(LegacyGroup, LegacyCombo, 0); Add(Body, LegacyGroup, 12);
        LegacyCombo->OnSelectionChanged.AddDynamic(this, &URodinGenerationSettings::LegacyChanged);
        EffortGroup = WidgetTree->ConstructWidget<UVerticalBox>();
        Add(EffortGroup, Label(WidgetTree, TEXT("Thinking effort")), 5);
        EffortCombo = Combo(WidgetTree, {TEXT("Extreme-Low"), TEXT("Low"), TEXT("Medium"), TEXT("High"), TEXT("Extreme-High")});
        Add(EffortGroup, EffortCombo, 0); Add(Body, EffortGroup, 12);
        EffortCombo->OnSelectionChanged.AddDynamic(this, &URodinGenerationSettings::EffortChanged);
        Add(Body, Label(WidgetTree, TEXT("GEOMETRY"), 11), 8);
        TopologyCombo = Combo(WidgetTree, {TEXT("Raw"), TEXT("Quad")});
        Add(Body, TopologyCombo);
        TopologyCombo->OnSelectionChanged.AddDynamic(this, &URodinGenerationSettings::TopologyChanged);
        Add(Body, Label(WidgetTree, TEXT("Target polygons")), 5);
        QualityInput = WidgetTree->ConstructWidget<USpinBox>();
        QualityInput->SetWidgetStyle(FAppStyle::Get().GetWidgetStyle<FSpinBoxStyle>(TEXT("SpinBox")));
        QualityInput->SetForegroundColor(FSlateColor(FLinearColor::White));
        QualityInput->SetFont(FAppStyle::GetFontStyle(TEXT("NormalFont")));
        QualityInput->SetMinValue(1000); QualityInput->SetMinSliderValue(1000);
        QualityInput->SetDelta(1000); QualityInput->SetMinFractionalDigits(0); QualityInput->SetMaxFractionalDigits(0);
        Add(Body, QualityInput, 5);
        QualityInput->OnValueChanged.AddDynamic(this, &URodinGenerationSettings::QualityChanged);
        QualitySlider = WidgetTree->ConstructWidget<USlider>(); Add(Body, QualitySlider, 5);
        QualitySlider->OnValueChanged.AddDynamic(this, &URodinGenerationSettings::SliderChanged);
        RangeLabel = Label(WidgetTree, TEXT(""), 10); Add(Body, RangeLabel, 8);
        HighPoly = WidgetTree->ConstructWidget<UCheckBox>();
        HighPoly->SetContent(Label(WidgetTree, TEXT("10 million polygons")));
        HighPoly->SetToolTipText(FText::FromString(TEXT("Available with Gen-2.5 / Raw / Extreme-High.")));
        Add(Body, HighPoly, 0);
        HighPoly->OnCheckStateChanged.AddDynamic(this, &URodinGenerationSettings::HighPolyChanged);

        TextureGroup = WidgetTree->ConstructWidget<UVerticalBox>(UVerticalBox::StaticClass(), TEXT("RodinTextureGroup"));
        Add(Body, TextureGroup, 0);
        auto* TextureHeading = Label(WidgetTree, TEXT("TEXTURE"), 11);
        TextureHeading->SetMargin(FMargin(0, 12, 0, 0));
        Add(TextureGroup, TextureHeading, 8);
        TextureFamilyCombo = Combo(WidgetTree, {TEXT("Native"), TEXT("Legacy")}, TEXT("RodinTextureFamily"));
        TextureFamilyCombo->SetToolTipText(FText::FromString(TEXT("Texture generation mode")));
        Add(TextureGroup, TextureFamilyCombo);
        TextureFamilyCombo->OnSelectionChanged.AddDynamic(this, &URodinGenerationSettings::TextureFamilyChanged);
        TextureEffortGroup = WidgetTree->ConstructWidget<UVerticalBox>();
        Add(TextureEffortGroup, Label(WidgetTree, TEXT("Native texture mode")), 5);
        TextureEffortCombo = Combo(WidgetTree, TextureEfforts, TEXT("RodinTextureEffort"));
        Add(TextureEffortGroup, TextureEffortCombo, 0);
        Add(TextureGroup, TextureEffortGroup);
        TextureEffortCombo->OnSelectionChanged.AddDynamic(this, &URodinGenerationSettings::TextureEffortChanged);
        Add(TextureGroup, Label(WidgetTree, TEXT("Texture enhancement")), 5);
        EnhancementCombo = Combo(WidgetTree, Enhancements, TEXT("RodinTextureEnhancement"));
        Add(TextureGroup, EnhancementCombo);
        EnhancementCombo->OnSelectionChanged.AddDynamic(this, &URodinGenerationSettings::EnhancementChanged);
        DelightCheck = WidgetTree->ConstructWidget<UCheckBox>(UCheckBox::StaticClass(), TEXT("RodinTextureDelight"));
        DelightCheck->SetContent(Label(WidgetTree, TEXT("De-light")));
        DelightCheck->SetToolTipText(FText::FromString(TEXT("Remove lighting from generated textures")));
        Add(TextureGroup, DelightCheck, 0);
        DelightCheck->OnCheckStateChanged.AddDynamic(this, &URodinGenerationSettings::DelightChanged);
    }
    TSharedRef<SWidget> Result = Super::RebuildWidget();
    Refresh();
    return Result;
}
FString URodinGenerationSettings::Mode() const
{
    if (Version == TEXT("Gen-1.5")) return LegacyMode;
    return Version == TEXT("Gen-2.5") ? ThinkingEffort : TEXT("Brilliant");
}
int32 URodinGenerationSettings::Quality() const
{
    return bTenMillion && RodinGeneration::HighPolyAvailable(Mode(), Topology) ? RodinGeneration::HighPolyQuality : StandardQuality;
}
FString URodinGenerationSettings::MaterialResolution() const
{
    return RodinGeneration::ResolutionWireValue(Mode(), bHighResolution);
}
FRodinTextureSettings URodinGenerationSettings::TextureSettings() const
{
    FRodinTextureSettings Settings;
    Settings.Mode = bLegacyTexture ? ERodinTextureMode::Legacy : NativeTextureMode;
    Settings.Enhancement = TextureEnhancement;
    Settings.bDelight = bTextureDelight;
    return Settings;
}
void URodinGenerationSettings::AttachPanel(UUserWidget* InPanel)
{
    Panel = InPanel;
    // Replace legacy material handlers that coupled texture options to the old Fast mode.
    if (UButton* B = Cast<UButton>(Panel->GetWidgetFromName(TEXT("mat_Shaded_BTN"))))
    {
        B->OnClicked.Clear(); B->OnClicked.AddDynamic(this, &URodinGenerationSettings::ShadedClicked);
    }
    if (UButton* B = Cast<UButton>(Panel->GetWidgetFromName(TEXT("mat_PBR_BTN"))))
    {
        B->OnClicked.Clear(); B->OnClicked.AddDynamic(this, &URodinGenerationSettings::PBRClicked);
    }
    if (auto* Combo = Cast<UComboBoxString>(Panel->GetWidgetFromName(TEXT("ComboBoxString"))))
        Combo->OnSelectionChanged.AddUniqueDynamic(this, &URodinGenerationSettings::ResolutionChanged);
    if (auto* Workflow = Cast<UComboBoxString>(Panel->GetWidgetFromName(TEXT("ModeWindowsClick"))))
        Workflow->OnSelectionChanged.AddUniqueDynamic(this, &URodinGenerationSettings::WorkflowChanged);
    const bool bPBR = ReadBool(Panel, TEXT("bMatPBR"));
    RodinPanelStyle::SetChoice(FindButton(Panel, TEXT("mat_PBR_BTN")), bPBR);
    RodinPanelStyle::SetChoice(FindButton(Panel, TEXT("mat_Shaded_BTN")), !bPBR);
    Refresh();
}
void URodinGenerationSettings::WorkflowChanged(FString Selection, ESelectInfo::Type Type)
{
    Refresh();
}
void URodinGenerationSettings::Refresh()
{
    if (bRefreshing) return;
    TGuardValue<bool> Guard(bRefreshing, true);
    const FString CurrentMode = Mode();
    const int32 Maximum = RodinGeneration::MaxQuality(CurrentMode, Topology);
    StandardQuality = FMath::Clamp(StandardQuality, RodinGeneration::MinQuality, Maximum);
    const bool bHighAvailable = RodinGeneration::HighPolyAvailable(CurrentMode, Topology);
    if (!bHighAvailable) bTenMillion = false;
    if (LegacyGroup) LegacyGroup->SetVisibility(Version == TEXT("Gen-1.5") ? ESlateVisibility::Visible : ESlateVisibility::Collapsed);
    if (EffortGroup) EffortGroup->SetVisibility(Version == TEXT("Gen-2.5") ? ESlateVisibility::Visible : ESlateVisibility::Collapsed);
    if (LegacyCombo) LegacyCombo->SetSelectedOption(LegacyMode);
    if (EffortCombo)
    {
        const int32 Index = ThinkingEffort == TEXT("gen-2.5-extreme-low") ? 0 : ThinkingEffort == TEXT("gen-2.5-low") ? 1 : ThinkingEffort == TEXT("gen-2.5-medium") ? 2 : ThinkingEffort == TEXT("gen-2.5-high") ? 3 : 4;
        EffortCombo->SetSelectedIndex(Index);
    }
    if (TopologyCombo) TopologyCombo->SetSelectedOption(Topology);
    RodinPanelStyle::SetChoice(Gen15Button, Version == TEXT("Gen-1.5"));
    RodinPanelStyle::SetChoice(Gen2Button, Version == TEXT("Gen-2"));
    RodinPanelStyle::SetChoice(Gen25Button, Version == TEXT("Gen-2.5"));
    if (QualityInput)
    {
        QualityInput->SetMaxValue(bTenMillion ? RodinGeneration::HighPolyQuality : Maximum);
        QualityInput->SetMaxSliderValue(Maximum);
        QualityInput->SetValue(Quality()); QualityInput->SetIsEnabled(!bTenMillion);
    }
    if (QualitySlider)
    {
        QualitySlider->SetValue(float(StandardQuality - RodinGeneration::MinQuality) / float(Maximum - RodinGeneration::MinQuality));
        QualitySlider->SetIsEnabled(!bTenMillion);
    }
    if (RangeLabel) RangeLabel->SetText(FText::FromString(FString::Printf(TEXT("Range: 1,000 - %s  |  %s"), *FText::AsNumber(Maximum).ToString(), *Topology)));
    if (HighPoly)
    {
        HighPoly->SetVisibility(bHighAvailable ? ESlateVisibility::Visible : ESlateVisibility::Collapsed);
        HighPoly->SetIsChecked(bTenMillion);
    }
    const auto* Workflow = Panel ? Cast<UComboBoxString>(Panel->GetWidgetFromName(TEXT("ModeWindowsClick"))) : nullptr;
    const bool bManual = Workflow && Workflow->GetSelectedOption() == TEXT("Manual");
    if (UWidget* Material = Panel ? Panel->GetWidgetFromName(TEXT("RodinMaterialGroup")) : nullptr)
        Material->SetVisibility(bManual ? ESlateVisibility::Collapsed : ESlateVisibility::Visible);
    const bool bGen25 = RodinGeneration::IsGen25(CurrentMode);
    const bool bExtreme = bGen25 && !bLegacyTexture && NativeTextureMode == ERodinTextureMode::ExtremeHigh;
    if (bExtreme) TextureEnhancement = ERodinTextureEnhancement::Off;
    if (TextureGroup)
    {
        TextureGroup->SetVisibility(bManual || Version == TEXT("Gen-2") ? ESlateVisibility::Collapsed : ESlateVisibility::Visible);
        TextureGroup->SetIsEnabled(bGen25);
        TextureFamilyCombo->SetSelectedIndex(bLegacyTexture ? 1 : 0);
        TextureEffortGroup->SetVisibility(bGen25 && !bLegacyTexture ? ESlateVisibility::Visible : ESlateVisibility::Collapsed);
        TextureEffortCombo->SetSelectedIndex(static_cast<int32>(NativeTextureMode));
        EnhancementCombo->SetSelectedIndex(static_cast<int32>(TextureEnhancement));
        EnhancementCombo->SetIsEnabled(!bExtreme);
        DelightCheck->SetIsChecked(bTextureDelight);
    }
    if (!Panel) return;
    StringProperty(Panel, TEXT("Mode Generation Expansion"), CurrentMode);
    StringProperty(Panel, TEXT("Polygons"), Topology);
    if (FIntProperty* P = FindFProperty<FIntProperty>(Panel->GetClass(), TEXT("Quality"))) P->SetPropertyValue_InContainer(Panel, Quality());
    if (UComboBoxString* Resolution = Cast<UComboBoxString>(Panel->GetWidgetFromName(TEXT("ComboBoxString"))))
    {
        const bool bFast = CurrentMode == TEXT("Fast");
        const FRodinTextureSettings Texture = TextureSettings();
        TArray<FString> Expected{RodinGeneration::ResolutionLabel(CurrentMode, Texture, false)};
        if (!bFast) Expected.Add(RodinGeneration::ResolutionLabel(CurrentMode, Texture, true));
        bool bSame = Resolution->GetOptionCount() == Expected.Num();
        for (int32 I = 0; bSame && I < Expected.Num(); ++I) bSame = Resolution->GetOptionAtIndex(I) == Expected[I];
        if (!bSame)
        {
            Resolution->ClearOptions();
            for (const FString& Option : Expected) Resolution->AddOption(Option);
        }
        Resolution->SetSelectedOption(Expected[!bFast && bHighResolution ? 1 : 0]);
        Resolution->SetIsEnabled(!bFast);
        StringProperty(Panel, TEXT("Resolution Mat"), Resolution->GetSelectedOption());
    }
}
void URodinGenerationSettings::SelectVersion(FString NewVersion)
{
    if (NewVersion != TEXT("Gen-1.5") && NewVersion != TEXT("Gen-2") && NewVersion != TEXT("Gen-2.5")) return;
    Version = NewVersion; Refresh();
}
void URodinGenerationSettings::SelectLegacyMode(FString NewMode)
{
    if (!RodinGeneration::IsLegacy(NewMode)) return;
    LegacyMode = NewMode; Refresh();
}
void URodinGenerationSettings::SelectThinkingEffort(FString NewEffort)
{
    if (!RodinGeneration::IsGen25(NewEffort)) return;
    ThinkingEffort = NewEffort; Refresh();
}
void URodinGenerationSettings::SelectTopology(FString NewTopology)
{
    if (NewTopology != TEXT("Raw") && NewTopology != TEXT("Quad")) return;
    Topology = NewTopology; Refresh();
}
void URodinGenerationSettings::SetHighPoly(bool bEnabled) { bTenMillion = bEnabled; Refresh(); }
void URodinGenerationSettings::SetQuality(int32 Value) { StandardQuality = Value; Refresh(); }
void URodinGenerationSettings::Gen15Clicked() { SelectVersion(TEXT("Gen-1.5")); }
void URodinGenerationSettings::Gen2Clicked() { SelectVersion(TEXT("Gen-2")); }
void URodinGenerationSettings::Gen25Clicked() { SelectVersion(TEXT("Gen-2.5")); }
void URodinGenerationSettings::LegacyChanged(FString Selection, ESelectInfo::Type Type) { if (!bRefreshing) SelectLegacyMode(Selection); }
void URodinGenerationSettings::EffortChanged(FString Selection, ESelectInfo::Type Type)
{
    if (bRefreshing) return;
    SelectThinkingEffort(TEXT("gen-2.5-") + Selection.ToLower());
}
void URodinGenerationSettings::TopologyChanged(FString Selection, ESelectInfo::Type Type) { if (!bRefreshing) SelectTopology(Selection); }
void URodinGenerationSettings::QualityChanged(float Value) { if (!bRefreshing) SetQuality(FMath::RoundToInt(Value)); }
void URodinGenerationSettings::SliderChanged(float Value)
{
    if (!bRefreshing) SetQuality(FMath::RoundToInt(FMath::Lerp(float(RodinGeneration::MinQuality), float(RodinGeneration::MaxQuality(Mode(), Topology)), Value)));
}
void URodinGenerationSettings::HighPolyChanged(bool bChecked) { if (!bRefreshing) SetHighPoly(bChecked); }
void URodinGenerationSettings::SelectMaterial(bool bPBR)
{
    if (!Panel) return;
    BoolProperty(Panel, TEXT("bMatShaded"), !bPBR); BoolProperty(Panel, TEXT("bMatPBR"), bPBR);
    StringProperty(Panel, TEXT("Type Mat"), bPBR ? TEXT("[\"PBR\"]") : TEXT("[\"Shaded\"]"));
    RodinPanelStyle::SetChoice(FindButton(Panel, TEXT("mat_Shaded_BTN")), !bPBR);
    RodinPanelStyle::SetChoice(FindButton(Panel, TEXT("mat_PBR_BTN")), bPBR);
    Refresh();
}
void URodinGenerationSettings::ShadedClicked() { SelectMaterial(false); }
void URodinGenerationSettings::PBRClicked() { SelectMaterial(true); }
void URodinGenerationSettings::TextureFamilyChanged(FString Selection, ESelectInfo::Type Type)
{
    if (bRefreshing || !RodinGeneration::IsGen25(Mode())) return;
    bLegacyTexture = Selection == TEXT("Legacy");
    Refresh();
}
void URodinGenerationSettings::TextureEffortChanged(FString Selection, ESelectInfo::Type Type)
{
    if (bRefreshing || !RodinGeneration::IsGen25(Mode())) return;
    const int32 Index = TextureEfforts.IndexOfByKey(Selection);
    if (Index != INDEX_NONE) { NativeTextureMode = static_cast<ERodinTextureMode>(Index); Refresh(); }
}
void URodinGenerationSettings::EnhancementChanged(FString Selection, ESelectInfo::Type Type)
{
    if (bRefreshing || !RodinGeneration::IsGen25(Mode())) return;
    const int32 Index = Enhancements.IndexOfByKey(Selection);
    if (Index != INDEX_NONE) { TextureEnhancement = static_cast<ERodinTextureEnhancement>(Index); Refresh(); }
}
void URodinGenerationSettings::DelightChanged(bool bChecked)
{
    if (!bRefreshing && RodinGeneration::IsGen25(Mode())) bTextureDelight = bChecked;
}
void URodinGenerationSettings::ResolutionChanged(FString Selection, ESelectInfo::Type Type)
{
    if (bRefreshing || Mode() == TEXT("Fast")) return;
    const FRodinTextureSettings Texture = TextureSettings();
    if (Selection == RodinGeneration::ResolutionLabel(Mode(), Texture, true)) bHighResolution = true;
    else if (Selection == RodinGeneration::ResolutionLabel(Mode(), Texture, false)) bHighResolution = false;
}

URodinGenerationSettings* URodinTaskPanel::Settings() const
{
    return Cast<URodinGenerationSettings>(GetWidgetFromName(TEXT("RodinGenerationSettings")));
}
void URodinTaskPanel::StyleChoices(UButton* First, UButton* Second, UButton* Third, UButton* Fourth, UButton* Selected)
{
    for (UButton* Button : {First, Second, Third, Fourth})
    {
        RodinPanelStyle::SetChoice(Button, Button == Selected);
    }
}

bool URodinTaskPanel::IsSingleReferenceSelected() const
{
    const auto* Switcher = Cast<UWidgetSwitcher>(GetWidgetFromName(TEXT("Switcher_image_1orMore")));
    return !Switcher || Switcher->GetActiveWidget() == GetWidgetFromName(TEXT("A_imagePreview"));
}

bool URodinTaskPanel::HasSelectedReference() const
{
    if (IsSingleReferenceSelected()) return !ReadString(this, TEXT("Image Path")).IsEmpty();
    const auto* Paths = FindFProperty<FMapProperty>(GetClass(), TEXT("Image Path_list_0"));
    const auto* PathValue = Paths ? CastField<FStrProperty>(Paths->ValueProp) : nullptr;
    if (!PathValue) return false;
    const FScriptMapHelper MultiPaths(Paths, Paths->ContainerPtrToValuePtr<void>(this));
    for (FScriptMapHelper::FIterator It(MultiPaths); It; ++It)
    {
        if (!PathValue->GetPropertyValue(MultiPaths.GetValuePtr(It)).IsEmpty()) return true;
    }
    return false;
}

void URodinTaskPanel::SelectReferenceMode(bool bSingle)
{
    if (auto* Switcher = Cast<UWidgetSwitcher>(GetWidgetFromName(TEXT("Switcher_image_1orMore"))))
    {
        UWidget* Page = GetWidgetFromName(bSingle ? TEXT("A_imagePreview") : TEXT("ScaleBox_148"));
        if (Page && Switcher->GetActiveWidget() != Page)
        {
            if (!bSingle)
            {
                // Match the first card's position in Single Image when returning from a scrolled strip.
                if (auto* Strip = Cast<UScrollBox>(GetWidgetFromName(TEXT("preview_ScrollBox"))))
                    Strip->SetScrollOffset(0.f);
            }
            Switcher->SetActiveWidget(Page);
        }
    }
    RodinPanelStyle::SetChoice(FindButton(this, TEXT("Button_213")), bSingle);
    RodinPanelStyle::SetChoice(FindButton(this, TEXT("switchImg_BTN")), !bSingle);
}

void URodinTaskPanel::SelectSingleReference() { SelectReferenceMode(true); }
void URodinTaskPanel::SelectMultiReference() { SelectReferenceMode(false); }

void URodinTaskPanel::NativeConstruct()
{
    Super::NativeConstruct();
    if (URodinGenerationSettings* S = Settings()) S->AttachPanel(this);
    if (auto* Single = FindButton(this, TEXT("Button_213")))
        Single->OnClicked.AddUniqueDynamic(this, &URodinTaskPanel::SelectSingleReference);
    if (auto* Multi = FindButton(this, TEXT("switchImg_BTN")))
        Multi->OnClicked.AddUniqueDynamic(this, &URodinTaskPanel::SelectMultiReference);
    SelectReferenceMode(IsSingleReferenceSelected());

    const bool bText = ReadBool(this, TEXT("Text To?"));
    RodinPanelStyle::SetChoice(FindButton(this, TEXT("image_BBOX_BTN")), !bText);
    RodinPanelStyle::SetChoice(FindButton(this, TEXT("text_BBOX_BTN")), bText);
    const FString Condition = ReadString(this, TEXT("Mode Control Net"));
    RodinPanelStyle::SetChoice(FindButton(this, TEXT("G_None")), Condition.IsEmpty() || Condition == TEXT("Image"));
    RodinPanelStyle::SetChoice(FindButton(this, TEXT("G_BBox")), Condition == TEXT("bbox"));
    RodinPanelStyle::SetChoice(FindButton(this, TEXT("G_Voxel")), Condition == TEXT("voxel"));
    RodinPanelStyle::SetChoice(FindButton(this, TEXT("G_PointCloud")), Condition == TEXT("pointCloud"));
    if (auto* Bridge = GEditor ? GEditor->GetEditorSubsystem<URodinBridgeSubsystem>() : nullptr) Bridge->RegisterPanel(this);
}
void URodinTaskPanel::NativeDestruct()
{
    if (auto* Bridge = GEditor ? GEditor->GetEditorSubsystem<URodinBridgeSubsystem>() : nullptr) Bridge->UnregisterPanel(this);
    Super::NativeDestruct();
}
void URodinTaskPanel::PrepareBridgeSubmission()
{
    if (auto* Bridge = GEditor ? GEditor->GetEditorSubsystem<URodinBridgeSubsystem>() : nullptr) Bridge->PrepareSubmission(this);
}
FString URodinTaskPanel::GenerationMode() const { auto* S = Settings(); return S ? S->Mode() : TEXT("gen-2.5-medium"); }
FString URodinTaskPanel::GenerationTopology() const { auto* S = Settings(); return S ? S->Topology : TEXT("Raw"); }
int32 URodinTaskPanel::GenerationQuality() const { auto* S = Settings(); return S ? S->Quality() : RodinGeneration::DefaultQuality; }
FString URodinTaskPanel::GenerationMaterialResolution() const { auto* S = Settings(); return S ? S->MaterialResolution() : TEXT("4K"); }
FRodinTextureSettings URodinTaskPanel::GenerationTextureSettings() const { auto* S = Settings(); return S ? S->TextureSettings() : FRodinTextureSettings{}; }
FString URodinTaskPanel::NormalizeOutgoingMessage(const FString& Message) const
{
    TSharedPtr<FJsonObject> Root;
    if (!FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(Message), Root) || !Root) return Message;
    FString Type; Root->TryGetStringField(TEXT("type"), Type);
    const TSharedPtr<FJsonObject>* Config = nullptr;
    // Task JSON was built at submission time, before any browser fetch or reconnect.
    if (Type != TEXT("fetch_material_config_return") || !Root->TryGetObjectField(TEXT("config"), Config)) return Message;
    FString Error;
    const FString Mode = GenerationMode();
    if (!RodinGeneration::Apply(**Config, Mode, GenerationTopology(), GenerationQuality(), Error)) return FString();
    RodinGeneration::ApplyTexture(**Config, Mode, GenerationTextureSettings());
    (*Config)->SetStringField(TEXT("model"), RodinGeneration::ModelFormat);
    const TSharedPtr<FJsonObject>* Material;
    if ((*Config)->TryGetObjectField(TEXT("material"), Material))
        (*Material)->SetStringField(TEXT("resolution"), GenerationMaterialResolution());
    FString Result; FJsonSerializer::Serialize(Root.ToSharedRef(), TJsonWriterFactory<>::Create(&Result));
    return Result;
}

void URodinTaskPanel::HandleTransportDisconnected(URodinWS* Socket, int32 CloseCode, const FString& Reason)
{
    FObjectProperty* Client = FindFProperty<FObjectProperty>(GetClass(), TEXT("Clients_1"));
    UObject* Current = Client ? Client->GetObjectPropertyValue_InContainer(this) : nullptr;
    // A delayed close from a superseded connection must not reset the newly connected browser.
    if (Socket && Current && Current != Socket) return;
    if (Client) Client->SetObjectPropertyValue_InContainer(this, nullptr);
    BoolProperty(this, TEXT("willSend"), false);
    BoolProperty(this, TEXT("bClose"), true);
    SetIsEnabled(true);
    if (UWidget* Generate = GetWidgetFromName(TEXT("Submit_BTN"))) Generate->SetIsEnabled(true);
    if (UWidget* Cancel = GetWidgetFromName(TEXT("cancelBTN"))) Cancel->SetVisibility(ESlateVisibility::Hidden);
    const bool bTooLarge = Reason.Contains(TEXT("too big"), ESearchCase::IgnoreCase);
    const FString Status = bTooLarge
        ? FString::Printf(TEXT("Transfer exceeded %lld MiB. Reconnect and export the completed asset."), URodinTransport::ModelMessageLimit() / (1024 * 1024))
        : TEXT("Disconnected. Reconnect the webpage, then export the completed asset to retry.");
    if (auto* Label = Cast<UTextBlock>(GetWidgetFromName(TEXT("TaskQueue")))) Label->SetText(FText::FromString(Status));
    if (auto* Label = Cast<UTextBlock>(GetWidgetFromName(TEXT("TaskQueue_Time")))) Label->SetText(FText::GetEmpty());
    UE_LOG(LogTemp, Display, TEXT("Rodin panel transfer reset: code=%d reason=%s. No task is automatically resubmitted."), CloseCode, *URodinTransport::SummarizeMessage(Reason));
}
void URodinTaskPanel::HandleTransportConnected(URodinWS* Socket)
{
    if (FObjectProperty* Client = FindFProperty<FObjectProperty>(GetClass(), TEXT("Clients_1"))) Client->SetObjectPropertyValue_InContainer(this, Socket);
    BoolProperty(this, TEXT("bClose"), false);
    if (UWidget* Generate = GetWidgetFromName(TEXT("Submit_BTN"))) Generate->SetIsEnabled(true);
    if (auto* Label = Cast<UTextBlock>(GetWidgetFromName(TEXT("TaskQueue")))) Label->SetText(FText::FromString(TEXT("Connected. Ready for transfer.")));
}

void URodinTaskPanel::HandleImportFailure()
{
    BoolProperty(this, TEXT("willSend"), false);
    SetIsEnabled(true);
    if (UWidget* Submit = GetWidgetFromName(TEXT("Submit_BTN"))) Submit->SetIsEnabled(true);
    if (UWidget* Cancel = GetWidgetFromName(TEXT("cancelBTN"))) Cancel->SetVisibility(ESlateVisibility::Hidden);
    const FString Error = URodinImport::ConsumeTransferError();
    if (auto* Label = Cast<UTextBlock>(GetWidgetFromName(TEXT("TaskQueue"))))
        Label->SetText(FText::FromString(Error.IsEmpty()
            ? TEXT("Model import or placement failed. Check the log, then export the completed asset to retry.")
            : FString::Printf(TEXT("Model import failed: %s"), *Error)));
    if (auto* Label = Cast<UTextBlock>(GetWidgetFromName(TEXT("TaskQueue_Time")))) Label->SetText(FText::GetEmpty());
    UE_LOG(LogTemp, Warning, TEXT("Rodin import/placement stopped safely. No empty actor selection was accessed."));
}
