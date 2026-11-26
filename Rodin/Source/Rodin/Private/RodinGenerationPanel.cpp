#include "RodinGenerationPanel.h"
#include "RodinGenerationSettings.h"
#include "RodinPanelStyle.h"
#include "Components/Image.h"
#include "Blueprint/WidgetTree.h"
#include "Components/Border.h"
#include "Components/Button.h"
#include "Components/ButtonSlot.h"
#include "Components/ComboBoxString.h"
#include "Components/HorizontalBox.h"
#include "Components/HorizontalBoxSlot.h"
#include "Components/ScrollBox.h"
#include "Components/ScrollBoxSlot.h"
#include "Components/SizeBox.h"
#include "Components/ScaleBox.h"
#include "Components/ScaleBoxSlot.h"
#include "Components/WidgetSwitcher.h"
#include "Components/WidgetSwitcherSlot.h"
#include "Components/TextBlock.h"
#include "Components/VerticalBox.h"
#include "Components/VerticalBoxSlot.h"
#include "EdGraph/EdGraph.h"
#include "EdGraph/EdGraphPin.h"
#include "EdGraphSchema_K2.h"
#include "EditorUtilityWidgetBlueprint.h"
#include "K2Node_CallFunction.h"
#include "Kismet2/BlueprintEditorUtils.h"
#include "Kismet2/CompilerResultsLog.h"
#include "Kismet2/KismetEditorUtilities.h"
#include "UObject/Package.h"

namespace RodinGenerationPanel
{
namespace
{
    bool FitReferencePreviews(UWidgetTree* Tree, FString& Error)
    {
        auto* Switcher = Cast<UWidgetSwitcher>(Tree->FindWidget(TEXT("Switcher_image_1orMore")));
        auto* Preview = Switcher ? Cast<USizeBox>(Switcher->GetParent()) : nullptr;
        const TCHAR* Names[] = {TEXT("previewImg"), TEXT("previewImg_0"), TEXT("previewImg_1"),
            TEXT("previewImg_2"), TEXT("previewImg_3"), TEXT("previewImg_4")};
        auto* MultiPreview = Cast<UScrollBox>(Tree->FindWidget(TEXT("preview_ScrollBox")));
        if (!Preview || !MultiPreview)
        {
            Error = TEXT("The reference image preview container is missing.");
            return false;
        }
        for (const TCHAR* Name : Names)
        {
            UWidget* Image = Tree->FindWidget(Name);
            if (!Cast<UImage>(Image) || !Cast<UVerticalBox>(Image->GetParent()))
            {
                Error = FString::Printf(TEXT("The reference image layout is unavailable: %s"), Name);
                return false;
            }
        }

        // The old 200px limit also included labels and buttons. Slate squeezed only
        // the image height, even though the brush already had the correct aspect ratio.
        Preview->ClearHeightOverride();
        // Both modern panels use a horizontal strip; the legacy wide asset used
        // a vertical list whose desired height expanded with every reference.
        MultiPreview->SetOrientation(Orient_Horizontal);
        if (auto* Scale = Cast<UScaleBox>(MultiPreview->GetParent())) Scale->SetStretch(EStretch::None);
        if (auto* Slot = Cast<UWidgetSwitcherSlot>(Tree->FindWidget(TEXT("previewImg"))->GetParent()->Slot))
        {
            Slot->SetHorizontalAlignment(HAlign_Fill);
            Slot->SetVerticalAlignment(VAlign_Fill);
        }
        for (int32 Index = 0; Index < UE_ARRAY_COUNT(Names); ++Index)
        {
            UWidget* Image = Tree->FindWidget(Names[Index]);
            auto* Parent = CastChecked<UVerticalBox>(Image->GetParent());
            const int32 ChildIndex = Parent->GetChildIndex(Image);
            const FMargin Padding = CastChecked<UVerticalBoxSlot>(Image->Slot)->GetPadding();
            Image->RemoveFromParent();

            auto* Viewport = Tree->ConstructWidget<USizeBox>(USizeBox::StaticClass(),
                FName(*FString::Printf(TEXT("RodinReferenceViewport_%s"), Names[Index])));
            Viewport->SetHeightOverride(Index == 0 ? 280.f : 128.f);
            if (Index != 0) Viewport->SetWidthOverride(128.f);
            auto* Fit = Tree->ConstructWidget<UScaleBox>();
            Fit->SetStretch(EStretch::ScaleToFit);
            Fit->SetStretchDirection(EStretchDirection::Both);
            Fit->SetContent(Image);
            auto* FitSlot = CastChecked<UScaleBoxSlot>(Image->Slot);
            FitSlot->SetHorizontalAlignment(HAlign_Center);
            FitSlot->SetVerticalAlignment(VAlign_Center);
            Viewport->SetContent(Fit);

            auto* Slot = CastChecked<UVerticalBoxSlot>(Parent->InsertChildAt(ChildIndex, Viewport));
            Slot->SetSize(FSlateChildSize(ESlateSizeRule::Automatic));
            Slot->SetHorizontalAlignment(Index == 0 ? HAlign_Fill : HAlign_Center);
            Slot->SetPadding(Padding);
        }
        return true;
    }
    bool CompilePanel(UEditorUtilityWidgetBlueprint* Panel, bool WasDirty, FString& Error)
    {
        FBlueprintEditorUtils::MarkBlueprintAsStructurallyModified(Panel);
        FBlueprintEditorUtils::RefreshAllNodes(Panel);
        FCompilerResultsLog Results;
        FKismetEditorUtilities::CompileBlueprint(Panel, EBlueprintCompileOptions::None, &Results);
        Panel->GetOutermost()->SetDirtyFlag(WasDirty);
        if (Results.NumErrors || Panel->Status == BS_Error)
        {
            Error = TEXT("The updated Rodin task panel failed to compile.");
            return false;
        }
        return true;
    }
    UK2Node_CallFunction* NativeCall(UEdGraph* Graph, FName Function, int32 X, int32 Y)
    {
        auto* Node = NewObject<UK2Node_CallFunction>(Graph);
        Graph->AddNode(Node, false, false); Node->CreateNewGuid();
        Node->NodePosX = X; Node->NodePosY = Y;
        Node->NodeComment = TEXT("Rodin.Generation.NativeConfiguration");
        Node->FunctionReference.SetExternalMember(Function, URodinTaskPanel::StaticClass());
        Node->AllocateDefaultPins();
        return Node;
    }
    void Getter(UK2Node_CallFunction* Target, const TCHAR* PinName, FName Function)
    {
        UEdGraphPin* Pin = Target->FindPinChecked(PinName);
        auto* Call = NativeCall(Target->GetGraph(), Function, Target->NodePosX - 230, Target->NodePosY + 100);
        Pin->BreakAllPinLinks();
        Call->FindPinChecked(UEdGraphSchema_K2::PN_ReturnValue)->MakeLinkTo(Pin);
    }
    bool EnsureTextureInputs(UBlueprint* Panel, bool& bChanged, FString& Error)
    {
        TArray<UEdGraph*> Graphs = Panel->UbergraphPages;
        Graphs.Append(Panel->FunctionGraphs);
        TArray<UK2Node_CallFunction*> Submits;
        for (UEdGraph* Graph : Graphs) for (UEdGraphNode* Node : Graph->Nodes)
            if (auto* Call = Cast<UK2Node_CallFunction>(Node))
                if (Call->GetFunctionName() == TEXT("ST_SubmitInfo") || Call->GetFunctionName() == TEXT("ST_SubmitInfo_Multi")) Submits.Add(Call);
        if (Submits.Num() != 2)
        {
            Error = TEXT("Could not verify the Rodin texture submission endpoints."); return false;
        }
        const TPair<const TCHAR*, FName> Inputs[] = {
            {TEXT("resolution_mat"), GET_FUNCTION_NAME_CHECKED(URodinTaskPanel, GenerationMaterialResolution)},
            {TEXT("TextureSettings"), GET_FUNCTION_NAME_CHECKED(URodinTaskPanel, GenerationTextureSettings)}
        };
        for (auto* Submit : Submits)
        {
            if (!Submit->FindPin(TEXT("TextureSettings"))) Submit->ReconstructNode();
            for (const auto& Input : Inputs)
            {
                UEdGraphPin* Pin = Submit->FindPin(Input.Key);
                if (!Pin)
                {
                    Error = TEXT("Could not verify the Rodin texture configuration pins."); return false;
                }
                auto* Current = Pin->LinkedTo.Num() == 1 ? Cast<UK2Node_CallFunction>(Pin->LinkedTo[0]->GetOwningNode()) : nullptr;
                if (Current && Current->GetFunctionName() == Input.Value) continue;
                Getter(Submit, Input.Key, Input.Value);
                bChanged = true;
            }
        }
        return true;
    }
    UTextBlock* Heading(UWidgetTree* Tree, const TCHAR* Text)
    {
        UTextBlock* W = Tree->ConstructWidget<UTextBlock>();
        W->SetText(FText::FromString(Text)); FSlateFontInfo Font = W->GetFont(); Font.Size = 11; W->SetFont(Font);
        W->SetColorAndOpacity(FSlateColor(FLinearColor(0.5f, 0.62f, 0.76f)));
        return W;
    }
    void Add(UVerticalBox* Box, UWidget* W, float Padding = 8)
    {
        W->RemoveFromParent(); Box->AddChildToVerticalBox(W)->SetPadding(FMargin(0, 0, 0, Padding));
    }
}
bool Apply(UBlueprint* Blueprint, FString& Error)
{
    Error.Reset();
    auto* Panel = Cast<UEditorUtilityWidgetBlueprint>(Blueprint);
    if (!Panel || !Panel->WidgetTree || !Panel->GeneratedClass)
    {
        Error = TEXT("Rodin task panel is unavailable."); return false;
    }
    UWidgetTree* Tree = Panel->WidgetTree;
    if (Tree->FindWidget(TEXT("RodinGenerationSettings")))
    {
        if (Panel->ParentClass != URodinTaskPanel::StaticClass() || Panel->Status == BS_Error)
        {
            Error = TEXT("Rodin generation panel migration is incomplete."); return false;
        }
        const bool WasDirty = Panel->GetOutermost()->IsDirty();
        bool bChanged = false;
        if (!EnsureTextureInputs(Panel, bChanged, Error)) return false;
        if (!Tree->FindWidget(TEXT("RodinReferenceViewport_previewImg")))
        {
            if (!FitReferencePreviews(Tree, Error)) return false;
            bChanged = true;
        }
        return !bChanged || CompilePanel(Panel, WasDirty, Error);
    }
    for (const TCHAR* Name : {TEXT("ModeWindowsClick"), TEXT("A_matSelect"), TEXT("ComboBoxString"), TEXT("Submit_BTN"), TEXT("ImageText_WidgetSwitcher"), TEXT("A_controlNetPanel"), TEXT("G_None"), TEXT("G_BBox"), TEXT("G_Voxel"), TEXT("G_PointCloud"), TEXT("Switcher_image_1orMore"), TEXT("cancelBTN"), TEXT("ScrollBox_277")})
        if (!Tree->FindWidget(Name)) { Error = FString::Printf(TEXT("Required panel widget is missing: %s"), Name); return false; }
    TArray<UEdGraph*> Graphs = Panel->UbergraphPages; Graphs.Append(Panel->FunctionGraphs);
    TArray<UK2Node_CallFunction*> Submits, Sends;
    for (UEdGraph* Graph : Graphs) for (UEdGraphNode* Node : Graph->Nodes)
        if (auto* Call = Cast<UK2Node_CallFunction>(Node))
        {
            if (Call->GetFunctionName() == TEXT("ST_SubmitInfo") || Call->GetFunctionName() == TEXT("ST_SubmitInfo_Multi")) Submits.Add(Call);
            if (Call->GetFunctionName() == TEXT("Send") && Call->FindPin(TEXT("Message"))) Sends.Add(Call);
        }
    if (Submits.Num() != 2 || Sends.IsEmpty()) { Error = TEXT("Could not verify Submit and WebSocket graph endpoints."); return false; }
    const bool WasDirty = Panel->GetOutermost()->IsDirty();
    Panel->ParentClass = URodinTaskPanel::StaticClass();
    bool bTextureInputsChanged = false;
    if (!EnsureTextureInputs(Panel, bTextureInputsChanged, Error)) return false;
    for (auto* Submit : Submits)
    {
        Getter(Submit, TEXT("modeGenerationExpansion"), GET_FUNCTION_NAME_CHECKED(URodinTaskPanel, GenerationMode));
        Getter(Submit, TEXT("quality"), GET_FUNCTION_NAME_CHECKED(URodinTaskPanel, GenerationQuality));
        Getter(Submit, TEXT("polygons"), GET_FUNCTION_NAME_CHECKED(URodinTaskPanel, GenerationTopology));
    }
    for (auto* Send : Sends)
    {
        UEdGraphPin* Pin = Send->FindPinChecked(TEXT("Message"));
        auto* Normalize = NativeCall(Send->GetGraph(), GET_FUNCTION_NAME_CHECKED(URodinTaskPanel, NormalizeOutgoingMessage), Send->NodePosX - 210, Send->NodePosY + 150);
        UEdGraphPin* Input = Normalize->FindPinChecked(TEXT("Message"));
        TArray<UEdGraphPin*> Sources = Pin->LinkedTo;
        Input->DefaultValue = Pin->DefaultValue;
        Pin->BreakAllPinLinks();
        for (auto* Source : Sources) Source->MakeLinkTo(Input);
        Normalize->FindPinChecked(UEdGraphSchema_K2::PN_ReturnValue)->MakeLinkTo(Pin);
    }
    // Retain all old widgets under a collapsed tree so existing transport/ControlNet graph references remain valid.
    UWidget* OldRoot = Tree->RootWidget;
    auto* Frame = Tree->ConstructWidget<UBorder>(UBorder::StaticClass(), TEXT("RodinModernFrame"));
    Frame->SetPadding(FMargin(16)); Frame->SetBrushColor(FLinearColor(0.018f, 0.022f, 0.03f));
    auto* Scroll = Tree->ConstructWidget<UScrollBox>(); Frame->SetContent(Scroll);
    auto* Root = Tree->ConstructWidget<UVerticalBox>(); Scroll->AddChild(Root);
    Add(Root, Heading(Tree, TEXT("RODIN BRIDGE  /  UNREAL")), 14);
    const bool bWide = Panel->GetName().Contains(TEXT("wide"));
    auto* Input = Tree->ConstructWidget<UVerticalBox>();
    auto* Options = Tree->ConstructWidget<UVerticalBox>();
    if (bWide)
    {
        auto* Columns = Tree->ConstructWidget<UHorizontalBox>();
        auto* Left = Columns->AddChildToHorizontalBox(Input); Left->SetSize(FSlateChildSize(ESlateSizeRule::Fill)); Left->SetPadding(FMargin(0,0,20,0));
        auto* Right = Columns->AddChildToHorizontalBox(Options); Right->SetSize(FSlateChildSize(ESlateSizeRule::Fill));
        Add(Root, Columns);
    }
    else { Add(Root, Input); Add(Root, Options); }
    Add(Input, Heading(Tree, TEXT("INPUT")));
    Add(Input, Tree->FindWidget(TEXT("hori")));
    Add(Input, Tree->FindWidget(TEXT("ImageText_WidgetSwitcher")));
    auto* Preview = Tree->ConstructWidget<USizeBox>();
    UWidget* Image = Tree->FindWidget(TEXT("Switcher_image_1orMore")); Image->RemoveFromParent(); Preview->SetContent(Image); Add(Input, Preview, 14);
    Add(Input, Heading(Tree, TEXT("CONTROLNET")));
    auto* Conditions = Tree->ConstructWidget<UHorizontalBox>();
    const TCHAR* ConditionNames[] = {TEXT("G_None"), TEXT("G_BBox"), TEXT("G_Voxel"), TEXT("G_PointCloud")};
    const TCHAR* ConditionLabels[] = {TEXT("None"), TEXT("Box"), TEXT("Voxel"), TEXT("Points")};
    for (int32 I = 0; I < 4; ++I)
    {
        UWidget* W = Tree->FindWidget(ConditionNames[I]); W->RemoveFromParent();
        auto* Slot = Conditions->AddChildToHorizontalBox(W); Slot->SetSize(FSlateChildSize(ESlateSizeRule::Fill)); Slot->SetPadding(FMargin(0,0,4,0));
        if (auto* B = Cast<UButton>(W)) B->SetContent(Heading(Tree, ConditionLabels[I]));
    }
    Add(Input, Conditions);
    Add(Input, Tree->FindWidget(TEXT("A_controlNetPanel")));
    auto* Generation = Tree->ConstructWidget<URodinGenerationSettings>(URodinGenerationSettings::StaticClass(), TEXT("RodinGenerationSettings"));
    Add(Options, Generation, 14);
    Add(Options, Heading(Tree, TEXT("MATERIAL & TEXTURE")));
    Add(Options, Tree->FindWidget(TEXT("A_matSelect")), 14);
    Add(Options, Heading(Tree, TEXT("WORKFLOW")));
    Add(Options, Tree->FindWidget(TEXT("ModeWindowsClick")), 12);
    Add(Options, Tree->FindWidget(TEXT("Submit_BTN")), 8);
    Add(Options, Tree->FindWidget(TEXT("cancelBTN")), 8);
    Add(Options, Tree->FindWidget(TEXT("ScrollBox_277")), 0);
    OldRoot->SetVisibility(ESlateVisibility::Collapsed); Add(Root, OldRoot, 0);
    Tree->RootWidget = Frame;
    Tree->ForEachWidget([](UWidget* W)
    {
        if (auto* T = Cast<UTextBlock>(W))
        {
            FSlateFontInfo Font = T->GetFont(); Font.Size = FMath::Min(Font.Size, 13); T->SetFont(Font);
        }
        if (auto* C = Cast<UComboBoxString>(W)) RodinPanelStyle::Combo(C);
        if (auto* B = Cast<UButton>(W))
        {
            B->SetStyle(RodinPanelStyle::Button());
            B->SetBackgroundColor(FLinearColor(0.1f,0.13f,0.18f));
            if (auto* Slot = Cast<UButtonSlot>(B->GetContent() ? B->GetContent()->Slot : nullptr)) Slot->SetPadding(FMargin(8,8));
        }
    });
    if (auto* Toggle = Cast<UButton>(Tree->FindWidget(TEXT("switchImg_BTN"))))
    {
        UWidget* Icon = Toggle->GetContent();
        if (Icon) { Icon->RemoveFromParent(); Icon->SetVisibility(ESlateVisibility::Collapsed); }
        auto* Content = Tree->ConstructWidget<UHorizontalBox>();
        if (Icon) Content->AddChild(Icon); Content->AddChild(Heading(Tree, TEXT("Multi-view")));
        Toggle->SetContent(Content);
        if (auto* Slot = Cast<UHorizontalBoxSlot>(Toggle->Slot)) { FSlateChildSize Size(ESlateSizeRule::Fill); Size.Value = 0.3f; Slot->SetSize(Size); }
    }
    if (auto* Single = Tree->FindWidget(TEXT("Button_213")))
        if (auto* Slot = Cast<UHorizontalBoxSlot>(Single->Slot)) { FSlateChildSize Size(ESlateSizeRule::Fill); Size.Value = 0.7f; Slot->SetSize(Size); }
    if (auto* T = Cast<UTextBlock>(Tree->FindWidget(TEXT("TextBlock_2")))) T->SetText(FText::FromString(TEXT("Generate")));
    if (auto* T = Cast<UTextBlock>(Tree->FindWidget(TEXT("TextBlock_25")))) T->SetText(FText::FromString(TEXT("Raw")));
    if (auto* C = Cast<UComboBoxString>(Tree->FindWidget(TEXT("ComboBoxString"))))
    {
        C->ClearOptions(); for (const TCHAR* Option : {TEXT("2K"), TEXT("4K")}) C->AddOption(Option); C->SetSelectedOption(TEXT("4K"));
    }
    if (!FitReferencePreviews(Tree, Error)) return false;
    return CompilePanel(Panel, WasDirty, Error);
}
}
