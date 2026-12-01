#include "RodinGenerationPanel.h"
#include "Runtime/Launch/Resources/Version.h"
#include "Animation/WidgetAnimation.h"
#include "RodinGenerationSettings.h"
#include "RodinPanelStyle.h"
#include "Components/Image.h"
#include "Blueprint/WidgetTree.h"
#include "Components/Border.h"
#include "Components/Button.h"
#include "Components/ButtonSlot.h"
#include "Components/ComboBoxString.h"
#include "Components/EditableText.h"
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
#include "K2Node_ComponentBoundEvent.h"
#include "K2Node_FunctionEntry.h"
#include "K2Node_VariableGet.h"
#include "K2Node_VariableSet.h"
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
    bool UnifyReferencePreviews(UEditorUtilityWidgetBlueprint* Panel, bool& bChanged, FString& Error)
    {
        UWidgetTree* Tree = Panel->WidgetTree;
        if (Tree->FindWidget(TEXT("RodinSingleReferenceCard"))) return true;

        auto* Switcher = Cast<UWidgetSwitcher>(Tree->FindWidget(TEXT("Switcher_image_1orMore")));
        auto* Preview = Switcher ? Cast<USizeBox>(Switcher->GetParent()) : nullptr;
        auto* Strip = Cast<UScrollBox>(Tree->FindWidget(TEXT("preview_ScrollBox")));
        auto* StripScale = Strip ? Cast<UScaleBox>(Strip->GetParent()) : nullptr;
        auto* StripSlot = Strip ? Cast<UScaleBoxSlot>(Strip->Slot) : nullptr;
        auto* SingleImage = Cast<UImage>(Tree->FindWidget(TEXT("previewImg")));
        auto* MultiImage = Cast<UImage>(Tree->FindWidget(TEXT("previewImg_0")));
        if (!Preview || !Strip || !StripScale || !StripSlot || !SingleImage || !MultiImage)
        {
            Error = TEXT("Could not locate the reference preview strip.");
            return false;
        }

        struct FReferenceCard
        {
            UVerticalBox* Page;
            USizeBox* Viewport;
            UTextBlock* Caption;
            UButton* Select;
            UHorizontalBox* RemoveGroup;
        };
        TArray<FReferenceCard, TInlineAllocator<6>> Cards;
        for (int32 Index = INDEX_NONE; Index < 5; ++Index)
        {
            const bool bSingle = Index == INDEX_NONE;
            const FString Suffix = bSingle ? FString() : FString::Printf(TEXT("_%d"), Index);
            auto* Viewport = Cast<USizeBox>(Tree->FindWidget(FName(*(TEXT("RodinReferenceViewport_previewImg") + Suffix))));
            auto* Page = Viewport ? Cast<UVerticalBox>(Viewport->GetParent()) : nullptr;
            auto* Caption = Cast<UTextBlock>(Tree->FindWidget(bSingle ? FName(TEXT("imageInfo")) : Index == 0
                ? FName(TEXT("imageInfoText_0")) : FName(*(TEXT("imgInfoText") + Suffix))));
            auto* Select = Cast<UButton>(Tree->FindWidget(bSingle ? FName(TEXT("Button_image")) : FName(*(TEXT("Button_1_image") + Suffix))));
            auto* RemoveGroup = bSingle ? nullptr : Cast<UHorizontalBox>(Tree->FindWidget(FName(*(TEXT("BTN_imgBox") + Suffix))));
            if (!Page || !Caption || !Select || (!bSingle && !RemoveGroup))
            {
                Error = TEXT("Could not locate the controls for a reference card.");
                return false;
            }
            Cards.Add({Page, Viewport, Caption, Select, RemoveGroup});
        }

        constexpr float CardWidth = 192.f;
        constexpr float ImageSize = 128.f;
        constexpr float CardHeight = 208.f;
        const FText EmptyCaption = NSLOCTEXT("RodinReference", "EmptyCaption", "No image selected");
        const FText SelectLabel = NSLOCTEXT("RodinReference", "SelectImage", "Select image");
        const FLinearColor CaptionColor(0.72f, 0.77f, 0.84f);
        SingleImage->SetBrush(MultiImage->GetBrush());
        Preview->SetHeightOverride(CardHeight + 14.f); // Reserve the same space for both rows and the scrollbar.
        Strip->ClearChildren();
        auto* SingleStrip = Tree->ConstructWidget<UScrollBox>();
        SingleStrip->SetWidgetBarStyle(Strip->GetWidgetBarStyle());
        for (UScrollBox* Row : {SingleStrip, Strip})
        {
            Row->SetOrientation(Orient_Horizontal);
            Row->SetAllowOverscroll(false);
            Row->SetScrollbarThickness(FVector2D(6.f, 6.f));
            Row->SetScrollbarPadding(FMargin(0, 4, 0, 0));
        }
        StripScale->SetStretch(EStretch::None);
        StripSlot->SetHorizontalAlignment(HAlign_Fill);
        StripSlot->SetVerticalAlignment(VAlign_Fill);
        for (UWidget* Page : Switcher->GetAllChildren())
        {
            auto* Slot = CastChecked<UWidgetSwitcherSlot>(Page->Slot);
            Slot->SetHorizontalAlignment(HAlign_Fill);
            Slot->SetVerticalAlignment(VAlign_Fill);
        }

        for (int32 Index = 0; Index < Cards.Num(); ++Index)
        {
            const FReferenceCard& Card = Cards[Index];
            const bool bSingle = Index == 0;
            Card.Page->ClearChildren();
            Card.Viewport->SetWidthOverride(ImageSize);
            Card.Viewport->SetHeightOverride(ImageSize);

            auto* CardSize = Tree->ConstructWidget<USizeBox>(USizeBox::StaticClass(), bSingle ? FName(TEXT("RodinSingleReferenceCard")) : NAME_None);
            CardSize->SetWidthOverride(CardWidth);
            CardSize->SetHeightOverride(CardHeight);
            auto* Surface = Tree->ConstructWidget<UBorder>();
            Surface->SetBrushColor(FLinearColor(0.04f, 0.05f, 0.07f));
            Surface->SetPadding(FMargin(8));
            auto* Body = Tree->ConstructWidget<UVerticalBox>();
            Surface->SetContent(Body);
            CardSize->SetContent(Surface);
            if (bSingle)
            {
                Card.Page->AddChildToVerticalBox(SingleStrip)->SetSize(FSlateChildSize(ESlateSizeRule::Fill));
            }
            UWidget* RowItem = CardSize;
            if (!bSingle)
            {
                Card.Page->AddChildToVerticalBox(CardSize);
                RowItem = Card.Page;
            }
            auto* CardSlot = CastChecked<UScrollBoxSlot>((bSingle ? SingleStrip : Strip)->AddChild(RowItem));
            CardSlot->SetVerticalAlignment(VAlign_Top);
            CardSlot->SetPadding(FMargin(0, 0, 8, 0));

            Card.Viewport->RemoveFromParent();
            auto* ImageSlot = Body->AddChildToVerticalBox(Card.Viewport);
            ImageSlot->SetHorizontalAlignment(HAlign_Center);
            ImageSlot->SetPadding(FMargin(0, 0, 0, 4));

            auto* CaptionBox = Tree->ConstructWidget<USizeBox>();
            CaptionBox->SetWidthOverride(CardWidth - 16.f);
            CaptionBox->SetHeightOverride(22.f);
            CaptionBox->SetClipping(EWidgetClipping::ClipToBounds);
            Card.Caption->SetText(EmptyCaption);
            Card.Caption->SetJustification(ETextJustify::Center);
            Card.Caption->SetAutoWrapText(false);
            Card.Caption->SetWrapTextAt(0.f);
            Card.Caption->SetTextOverflowPolicy(ETextOverflowPolicy::Ellipsis);
            Card.Caption->SetColorAndOpacity(CaptionColor);
            CaptionBox->SetContent(Card.Caption);
            Body->AddChildToVerticalBox(CaptionBox)->SetPadding(FMargin(0, 0, 0, 4));

            auto* Actions = Tree->ConstructWidget<UHorizontalBox>();
            Card.Select->RemoveFromParent();
            Card.Select->SetVisibility(ESlateVisibility::Visible);
            if (auto* Label = Cast<UTextBlock>(Card.Select->GetContent())) Label->SetText(SelectLabel);
            Actions->AddChildToHorizontalBox(Card.Select)->SetVerticalAlignment(VAlign_Fill);
            if (Card.RemoveGroup)
            {
                Actions->AddChildToHorizontalBox(Card.RemoveGroup)->SetPadding(FMargin(4, 0, 0, 0));
            }
            UWidgetTree::ForWidgetAndChildren(Actions, [](UWidget* Widget)
            {
                auto* Button = Cast<UButton>(Widget);
                if (!Button) return;
                FButtonStyle Style = RodinPanelStyle::Button();
                Style.SetNormalPadding(FMargin(0));
                Style.SetPressedPadding(FMargin(0));
                Button->SetStyle(Style);
                Button->SetBackgroundColor(FLinearColor(0.1f, 0.13f, 0.18f));
                if (auto* Label = Cast<UTextBlock>(Button->GetContent()))
                {
                    FSlateFontInfo Font = Label->GetFont();
                    Font.Size = 11;
                    Label->SetFont(Font);
                    if (Label->GetText().ToString() == TEXT("remove"))
                        Label->SetText(NSLOCTEXT("RodinReference", "RemoveImage", "Remove"));
                }
                if (auto* Slot = Cast<UButtonSlot>(Button->GetContent() ? Button->GetContent()->Slot : nullptr)) Slot->SetPadding(FMargin(8, 6));
            });
            Body->AddChildToVerticalBox(Actions)->SetHorizontalAlignment(HAlign_Left);
        }

        // The Blueprint restores the same empty caption when a multi-view image is removed.
        for (UEdGraph* Graph : Panel->FunctionGraphs)
        {
            if (Graph->GetFName() != TEXT("removePreImgs")) continue;
            for (UEdGraphNode* Node : Graph->Nodes)
            {
                auto* Set = Cast<UK2Node_VariableSet>(Node);
                if (!Set || Set->GetVarName() != TEXT("Text")) continue;
                if (UEdGraphPin* Pin = Set->FindPin(TEXT("Text"), EGPD_Input)) Pin->DefaultTextValue = EmptyCaption;
            }
        }
        bChanged = true;
        return true;
    }

    void AdjustInputLayout(UEditorUtilityWidgetBlueprint* Panel, bool& bChanged)
    {
        UWidgetTree* Tree = Panel->WidgetTree;
        auto* Prompt = Tree->FindWidget<UEditableText>(TEXT("userInputText"));
        const auto* PromptLabel = Tree->FindWidget<UTextBlock>(TEXT("TextBlock_169"));
        if (Prompt && PromptLabel && Prompt->GetFont().Size != PromptLabel->GetFont().Size)
        {
            FSlateFontInfo Font = Prompt->GetFont();
            Font.Size = PromptLabel->GetFont().Size;
            Prompt->SetFont(Font);
            bChanged = true;
        }

        auto* Card = Tree->FindWidget<USizeBox>(TEXT("RodinSingleReferenceCard"));
        auto* CardSlot = Card ? Cast<UScrollBoxSlot>(Card->Slot) : nullptr;
        auto* Strip = Card ? Cast<UScrollBox>(Card->GetParent()) : nullptr;
        auto* StripSlot = Strip ? Cast<UVerticalBoxSlot>(Strip->Slot) : nullptr;
        if (StripSlot && CardSlot && (StripSlot->GetHorizontalAlignment() != HAlign_Center || CardSlot->GetPadding() != FMargin()))
        {
            CardSlot->SetPadding(FMargin());
            StripSlot->SetHorizontalAlignment(HAlign_Center);
            bChanged = true;
        }

        for (int32 Index = INDEX_NONE; Index < 5; ++Index)
        {
            const FName SelectName = Index == INDEX_NONE ? FName(TEXT("Button_image")) :
                FName(*FString::Printf(TEXT("Button_1_image_%d"), Index));
            const auto* Select = Tree->FindWidget<UButton>(SelectName);
            UWidget* Actions = Select ? Select->GetParent() : nullptr;
            auto* ActionsSlot = Actions ? Cast<UVerticalBoxSlot>(Actions->Slot) : nullptr;
            if (ActionsSlot && ActionsSlot->GetHorizontalAlignment() != HAlign_Center)
            {
                ActionsSlot->SetHorizontalAlignment(HAlign_Center);
                bChanged = true;
            }
            if (Index == INDEX_NONE) continue;

            auto* RemoveGroup = Tree->FindWidget<UHorizontalBox>(FName(*FString::Printf(TEXT("BTN_imgBox_%d"), Index)));
            if (RemoveGroup && RemoveGroup->GetVisibility() == ESlateVisibility::Hidden)
            {
                RemoveGroup->SetVisibility(ESlateVisibility::Collapsed);
                bChanged = true;
            }
        }

        // Removing an image must also release the hidden button's width.
        for (UEdGraph* Graph : Panel->FunctionGraphs)
        {
            if (Graph->GetFName() != TEXT("removePreImgs")) continue;
            for (UEdGraphNode* Node : Graph->Nodes)
            {
                const auto* Set = Cast<UK2Node_VariableSet>(Node);
                if (!Set || Set->GetVarName() != TEXT("Visibility")) continue;
                UEdGraphPin* Pin = Node->FindPin(TEXT("Visibility"), EGPD_Input);
                if (Pin && Pin->LinkedTo.IsEmpty() && Pin->DefaultValue == TEXT("Hidden"))
                {
                    Pin->DefaultValue = TEXT("Collapsed");
                    bChanged = true;
                }
            }
        }
    }

    bool CompilePanel(UEditorUtilityWidgetBlueprint* Panel, bool WasDirty, FString& Error)
    {
#if ENGINE_MAJOR_VERSION > 5 || (ENGINE_MAJOR_VERSION == 5 && ENGINE_MINOR_VERSION >= 6)
        // Native layout migration bypasses the designer's widget-add notification.
        // Register new source widgets before either structural compilation or refresh.
        TArray<UWidget*> TreeWidgets;
        Panel->WidgetTree->GetAllWidgets(TreeWidgets);
        // Match UMG's own cleanup before GUID validation: detached layout objects
        // are still owned by WidgetTree until explicitly moved to transient storage.
        for (UWidget* Widget : Panel->GetAllSourceWidgets())
        {
            if (!TreeWidgets.Contains(Widget))
            {
                Widget->SetFlags(RF_Transient);
                Widget->Rename(nullptr, GetTransientPackage(), REN_DontCreateRedirectors | REN_NonTransactional | REN_DoNotDirty);
            }
        }
        TSet<FName> SourceNames;
        Panel->ForEachSourceWidget([Panel, &SourceNames](UWidget* Widget)
        {
            SourceNames.Add(Widget->GetFName());
            if (!Panel->WidgetVariableNameToGuidMap.Contains(Widget->GetFName()))
                Panel->OnVariableAdded(Widget->GetFName());
        });
        for (UWidgetAnimation* Animation : Panel->Animations)
        {
            if (!Animation) continue;
            SourceNames.Add(Animation->GetFName());
            if (!Panel->WidgetVariableNameToGuidMap.Contains(Animation->GetFName()))
                Panel->OnVariableAdded(Animation->GetFName());
        }
        // Reparenting cards also removes obsolete layout widgets. Keep their old
        // GUIDs only while the widget is still part of the source tree.
        for (auto It = Panel->WidgetVariableNameToGuidMap.CreateIterator(); It; ++It)
            if (!SourceNames.Contains(It.Key())) It.RemoveCurrent();
#endif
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
    bool UpdateWorkflowLayout(UEditorUtilityWidgetBlueprint* Panel, bool& bChanged, FString& Error)
    {
        UWidgetTree* Tree = Panel->WidgetTree;
        if (Tree->FindWidget(TEXT("RodinMaterialGroup"))) return true;

        UWidget* Generation = Tree->FindWidget(TEXT("RodinGenerationSettings"));
        auto* Options = Generation ? Cast<UVerticalBox>(Generation->GetParent()) : nullptr;
        UWidget* Workflow = Tree->FindWidget(TEXT("ModeWindowsClick"));
        UWidget* Material = Tree->FindWidget(TEXT("A_matSelect"));
        auto* Single = Cast<UButton>(Tree->FindWidget(TEXT("Button_213")));
        auto* Multi = Cast<UButton>(Tree->FindWidget(TEXT("switchImg_BTN")));
        auto* ImageModes = Single ? Cast<UHorizontalBox>(Single->GetParent()) : nullptr;
        auto* SingleLabel = Cast<UTextBlock>(Tree->FindWidget(TEXT("Text_LoadImage")));
        UTextBlock* WorkflowHeading = nullptr;
        UTextBlock* MaterialHeading = nullptr;
        if (Options)
        {
            for (UWidget* Child : Options->GetAllChildren())
            {
                if (auto* Text = Cast<UTextBlock>(Child))
                {
                    const FString Value = Text->GetText().ToString();
                    if (Value == TEXT("WORKFLOW")) WorkflowHeading = Text;
                    if (Value == TEXT("MATERIAL & TEXTURE")) MaterialHeading = Text;
                }
            }
        }
        if (!Options || !Workflow || Workflow->GetParent() != Options || !Material || Material->GetParent() != Options ||
            !WorkflowHeading || !MaterialHeading || !ImageModes || !Multi || Multi->GetParent() != ImageModes || !SingleLabel)
        {
            Error = TEXT("Could not locate the workflow, material or image choice controls.");
            return false;
        }

        UK2Node_FunctionEntry* ChoiceEntry = nullptr;
        for (UEdGraph* Graph : Panel->FunctionGraphs)
        {
            if (Graph->GetFName() != TEXT("clickSingle")) continue;
            for (UEdGraphNode* Node : Graph->Nodes)
                if (auto* Entry = Cast<UK2Node_FunctionEntry>(Node)) ChoiceEntry = Entry;
        }
        const TPair<FName, FName> ChoicePins[] = {{TEXT("1_button"), TEXT("First")}, {TEXT("2_button"), TEXT("Second")},
            {TEXT("3_button"), TEXT("Third")}, {TEXT("4_button"), TEXT("Fourth")}, {TEXT("nowChoose"), TEXT("Selected")}};
        if (!ChoiceEntry || !ChoiceEntry->FindPin(UEdGraphSchema_K2::PN_Then))
        {
            Error = TEXT("Could not locate the legacy single-choice styling function.");
            return false;
        }
        for (const auto& Pins : ChoicePins)
        {
            if (!ChoiceEntry->FindPin(Pins.Key))
            {
                Error = TEXT("Could not locate the legacy single-choice styling inputs.");
                return false;
            }
        }

        TArray<UK2Node_ComponentBoundEvent*> ToggleEvents;
        TArray<UK2Node_VariableGet*> ImageStateReads;
        for (UEdGraph* Graph : Panel->UbergraphPages)
        {
            for (UEdGraphNode* Node : Graph->Nodes)
            {
                if (auto* Event = Cast<UK2Node_ComponentBoundEvent>(Node))
                {
                    if (Event->ComponentPropertyName == Single->GetFName() || Event->ComponentPropertyName == Multi->GetFName())
                        ToggleEvents.Add(Event);
                }
                if (auto* Read = Cast<UK2Node_VariableGet>(Node))
                {
                    const FName Name = Read->GetVarName();
                    if (Name == TEXT("singleImg?") || Name == TEXT("imgHave?")) ImageStateReads.Add(Read);
                }
            }
        }
        if (ToggleEvents.Num() != 2 || ImageStateReads.Num() != 2)
        {
            Error = TEXT("Could not verify the legacy image mode and submission state wiring.");
            return false;
        }

        // Preserve the function entry and its callers. Replace the color changes in its body.
        UEdGraph* ChoiceGraph = ChoiceEntry->GetGraph();
        const auto PreviousNodes = ChoiceGraph->Nodes;
        for (UEdGraphNode* Node : PreviousNodes)
            if (Node != ChoiceEntry) ChoiceGraph->RemoveNode(Node);
        auto* Style = NativeCall(ChoiceGraph, GET_FUNCTION_NAME_CHECKED(URodinTaskPanel, StyleChoices),
            ChoiceEntry->NodePosX + 320, ChoiceEntry->NodePosY);
        ChoiceEntry->FindPinChecked(UEdGraphSchema_K2::PN_Then)->MakeLinkTo(Style->GetExecPin());
        for (const auto& Pins : ChoicePins) ChoiceEntry->FindPinChecked(Pins.Key)->MakeLinkTo(Style->FindPinChecked(Pins.Value));

        // Independent buttons replace the old shared toggle and its preview reset.
        for (auto* Event : ToggleEvents) Event->GetGraph()->RemoveNode(Event);
        for (auto* Read : ImageStateReads)
        {
            const FName Name = Read->GetVarName();
            const FName Function = Name == TEXT("singleImg?") ? GET_FUNCTION_NAME_CHECKED(URodinTaskPanel, IsSingleReferenceSelected)
                : GET_FUNCTION_NAME_CHECKED(URodinTaskPanel, HasSelectedReference);
            auto* Native = NativeCall(Read->GetGraph(), Function, Read->NodePosX, Read->NodePosY);
            UEdGraphPin* LegacyPin = Read->FindPinChecked(Name);
            const auto Consumers = LegacyPin->LinkedTo;
            LegacyPin->BreakAllPinLinks();
            for (UEdGraphPin* Consumer : Consumers) Native->GetReturnValuePin()->MakeLinkTo(Consumer);
            Read->GetGraph()->RemoveNode(Read);
        }

        WorkflowHeading->RemoveFromParent();
        Workflow->RemoveFromParent();
        Options->InsertChildAt(0, WorkflowHeading);
        Options->InsertChildAt(1, Workflow);
        CastChecked<UVerticalBoxSlot>(WorkflowHeading->Slot)->SetPadding(FMargin(0, 0, 0, 8));
        CastChecked<UVerticalBoxSlot>(Workflow->Slot)->SetPadding(FMargin(0, 0, 0, 14));
        auto* MaterialGroup = Tree->ConstructWidget<UVerticalBox>(UVerticalBox::StaticClass(), TEXT("RodinMaterialGroup"));
        MaterialHeading->RemoveFromParent();
        Material->RemoveFromParent();
        Add(MaterialGroup, MaterialHeading);
        Add(MaterialGroup, Material, 0);
        Options->InsertChildAt(Options->GetChildIndex(Generation) + 1, MaterialGroup);
        CastChecked<UVerticalBoxSlot>(MaterialGroup->Slot)->SetPadding(FMargin(0, 0, 0, 14));

        SingleLabel->SetText(FText::FromString(TEXT("Single Image")));
        SingleLabel->SetAutoWrapText(true);
        UWidgetTree::ForWidgetAndChildren(Multi, [](UWidget* Widget)
        {
            if (auto* Label = Cast<UTextBlock>(Widget)) Label->SetAutoWrapText(true);
        });
        CastChecked<UHorizontalBoxSlot>(Single->Slot)->SetSize(FSlateChildSize(ESlateSizeRule::Fill));
        CastChecked<UHorizontalBoxSlot>(Multi->Slot)->SetSize(FSlateChildSize(ESlateSizeRule::Fill));
        for (const TCHAR* Name : {TEXT("Button_213"), TEXT("switchImg_BTN"), TEXT("image_BBOX_BTN"), TEXT("text_BBOX_BTN"),
            TEXT("G_None"), TEXT("G_BBox"), TEXT("G_Voxel"), TEXT("G_PointCloud"), TEXT("mat_Shaded_BTN"), TEXT("mat_PBR_BTN")})
        {
            if (UWidget* Choice = Tree->FindWidget(Name))
            {
                UWidgetTree::ForWidgetAndChildren(Choice, [](UWidget* Widget)
                {
                    if (auto* Label = Cast<UTextBlock>(Widget)) Label->SetColorAndOpacity(RodinPanelStyle::ChoiceText);
                });
            }
        }
        bChanged = true;
        return true;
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
        if (!UpdateWorkflowLayout(Panel, bChanged, Error) || !UnifyReferencePreviews(Panel, bChanged, Error)) return false;
        AdjustInputLayout(Panel, bChanged);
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
    if (!FitReferencePreviews(Tree, Error) || !UpdateWorkflowLayout(Panel, bTextureInputsChanged, Error) ||
        !UnifyReferencePreviews(Panel, bTextureInputsChanged, Error)) return false;
    AdjustInputLayout(Panel, bTextureInputsChanged);
    return CompilePanel(Panel, WasDirty, Error);
}
}
