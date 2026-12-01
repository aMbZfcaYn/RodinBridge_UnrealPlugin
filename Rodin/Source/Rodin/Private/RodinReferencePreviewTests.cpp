#include "RodinGenerationPanel.h"
#include "RodinGenerationSettings.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "Misc/AutomationTest.h"
#include "Blueprint/WidgetTree.h"
#include "Components/Button.h"
#include "Components/Image.h"
#include "Components/TextBlock.h"
#include "Components/ScaleBox.h"
#include "Components/ScrollBox.h"
#include "Components/SizeBox.h"
#include "Components/WidgetSwitcher.h"
#include "Editor.h"
#include "Engine/Blueprint.h"
#include "Engine/Texture2D.h"
#include "Engine/TextureRenderTarget2D.h"
#include "HAL/FileManager.h"
#include "ImageUtils.h"
#include "Layout/ArrangedChildren.h"
#include "Misc/CommandLine.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "RenderingThread.h"
#include "Slate/WidgetRenderer.h"
#include "TextureResource.h"
#include "UObject/Package.h"

namespace
{
    void CollectGeometry(const TSharedRef<SWidget>& Widget, const FGeometry& Geometry,
        TMap<const SWidget*, FGeometry>& Out)
    {
        Out.Add(&Widget.Get(), Geometry);
        FArrangedChildren Children(EVisibility::Visible);
        Widget->ArrangeChildren(Geometry, Children);
        for (int32 Index = 0; Index < Children.Num(); ++Index)
            CollectGeometry(Children[Index].Widget, Children[Index].Geometry, Out);
    }

    UTexture2D* CalibrationImage(int32 Width, int32 Height)
    {
        UTexture2D* Texture = UTexture2D::CreateTransient(Width, Height, PF_B8G8R8A8);
        FColor* Pixels = static_cast<FColor*>(Texture->GetPlatformData()->Mips[0].BulkData.Lock(LOCK_READ_WRITE));
        const float Radius = FMath::Min(Width, Height) * 0.32f;
        for (int32 Y = 0; Y < Height; ++Y) for (int32 X = 0; X < Width; ++X)
        {
            const float Distance = FVector2D(X - Width * 0.5f, Y - Height * 0.5f).Size();
            const bool Border = X < 4 || Y < 4 || X >= Width - 4 || Y >= Height - 4;
            Pixels[Y * Width + X] = Border ? FColor(245, 180, 60) :
                FMath::Abs(Distance - Radius) < 3.f ? FColor::White :
                X % 32 < 2 || Y % 32 < 2 ? FColor(50, 100, 140) : FColor(15, 35, 55);
        }
        Texture->GetPlatformData()->Mips[0].BulkData.Unlock();
        Texture->UpdateResource();
        return Texture;
    }
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FRodinReferencePreviewTest, "Rodin.Generation.ReferencePreviewAspectRatio",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FRodinReferencePreviewTest::RunTest(const FString& Parameters)
{
    if (!TestNotNull(TEXT("Editor"), GEditor)) return false;
    const bool bRender = FParse::Param(FCommandLine::Get(), TEXT("RodinRenderPanels"));
    const TCHAR* ImageNames[] = {TEXT("previewImg"), TEXT("previewImg_0"), TEXT("previewImg_1"),
        TEXT("previewImg_2"), TEXT("previewImg_3"), TEXT("previewImg_4")};
    const FIntPoint Sizes[] = {{512, 512}, {512, 256}, {256, 512}};
    const TCHAR* Shapes[] = {TEXT("square"), TEXT("landscape"), TEXT("portrait")};
    for (const TCHAR* Name : {TEXT("TaskPanel"), TEXT("TaskPanel_wide")})
    {
        auto* BP = LoadObject<UBlueprint>(nullptr, *FString::Printf(TEXT("/Rodin/%s.%s"), Name, Name));
        if (!TestNotNull(TEXT("Panel blueprint"), BP)) return false;
        FString Error;
        const bool WasDirty = BP->GetOutermost()->IsDirty();
        if (!TestTrue(TEXT("Preview migration"), RodinGenerationPanel::Apply(BP, Error))) { AddError(Error); return false; }
        TestEqual(TEXT("Migration preserves package dirty state"), BP->GetOutermost()->IsDirty(), WasDirty);
        auto* Panel = CreateWidget<URodinTaskPanel>(GEditor->GetEditorWorldContext().World(), TSubclassOf<UUserWidget>(BP->GeneratedClass.Get()));
        if (!TestNotNull(TEXT("Panel instance"), Panel)) return false;
        TSharedRef<SWidget> Slate = Panel->TakeWidget();
        auto* Switcher = Cast<UWidgetSwitcher>(Panel->GetWidgetFromName(TEXT("Switcher_image_1orMore")));
        if (!TestNotNull(TEXT("Reference switcher"), Switcher)) return false;
        auto* Preview = Cast<USizeBox>(Switcher->GetParent());
        if (!TestNotNull(TEXT("Reference container"), Preview)) return false;
        TestTrue(TEXT("Reference area reserves the same height in both modes"), Preview->IsHeightOverride());
        auto* SingleButton = Cast<UButton>(Panel->GetWidgetFromName(TEXT("Button_213")));
        auto* MultiButton = Cast<UButton>(Panel->GetWidgetFromName(TEXT("switchImg_BTN")));
        UWidget* ControlNet = Panel->GetWidgetFromName(TEXT("G_None"));
        UWidget* SingleCard = Panel->GetWidgetFromName(TEXT("RodinSingleReferenceCard"));
        auto* SingleAction = Cast<UButton>(Panel->GetWidgetFromName(TEXT("Button_image")));
        auto* MultiAction = Cast<UButton>(Panel->GetWidgetFromName(TEXT("Button_1_image_0")));
        UWidget* MultiActions = MultiAction ? MultiAction->GetParent() : nullptr;
        UWidget* MultiRemoveGroup = Panel->GetWidgetFromName(TEXT("BTN_imgBox_0"));
        auto* SingleCaption = Cast<UTextBlock>(Panel->GetWidgetFromName(TEXT("imageInfo")));
        auto* MultiCaption = Cast<UTextBlock>(Panel->GetWidgetFromName(TEXT("imageInfoText_0")));
        if (!TestTrue(TEXT("Reference mode controls exist"), SingleButton && MultiButton && ControlNet &&
            SingleCard && SingleAction && MultiAction && MultiActions && MultiRemoveGroup && SingleCaption && MultiCaption)) return false;
        TestEqual(TEXT("Empty Multi-view cards collapse Remove"), MultiRemoveGroup->GetVisibility(), ESlateVisibility::Collapsed);
        TestTrue(TEXT("Both previews show the same empty caption"), SingleCaption->GetText().EqualTo(MultiCaption->GetText()));
        auto* SingleImage = Cast<UImage>(Panel->GetWidgetFromName(TEXT("previewImg")));
        auto* MultiImage = Cast<UImage>(Panel->GetWidgetFromName(TEXT("previewImg_0")));
        if (!TestTrue(TEXT("Primary reference image widgets exist"), SingleImage && MultiImage)) return false;
        TestTrue(TEXT("Both previews show the same placeholder"),
            SingleImage->GetBrush().GetResourceObject() == MultiImage->GetBrush().GetResourceObject());
        auto* MultiPreview = Cast<UScrollBox>(Panel->GetWidgetFromName(TEXT("preview_ScrollBox")));
        if (!TestNotNull(TEXT("Multi image scrolling"), MultiPreview)) return false;
        TestEqual(TEXT("Both panel layouts scroll references horizontally"), MultiPreview->GetOrientation(), Orient_Horizontal);
        MultiButton->OnClicked.Broadcast();
        MultiPreview->SetScrollOffset(192.f);
        MultiButton->OnClicked.Broadcast();
        TestEqual(TEXT("Re-clicking the active Multi-view option keeps the scroll position"), MultiPreview->GetScrollOffset(), 192.f);
        SingleButton->OnClicked.Broadcast();
        MultiButton->OnClicked.Broadcast();
        TestEqual(TEXT("Returning to Multi-view aligns the first card with Single Image"), MultiPreview->GetScrollOffset(), 0.f);
        SingleButton->OnClicked.Broadcast();
        TArray<UWidget*> Before, After;
        Panel->WidgetTree->GetAllWidgets(Before);
        TestTrue(TEXT("Repeated migration"), RodinGenerationPanel::Apply(BP, Error));
        auto* Repeated = CreateWidget<URodinTaskPanel>(GEditor->GetEditorWorldContext().World(), TSubclassOf<UUserWidget>(BP->GeneratedClass.Get()));
        Repeated->WidgetTree->GetAllWidgets(After);
        TestEqual(TEXT("Migration adds no duplicate wrappers"), After.Num(), Before.Num());

        for (int32 Shape = 0; Shape < UE_ARRAY_COUNT(Sizes); ++Shape)
        {
            UTexture2D* Texture = bRender ? CalibrationImage(Sizes[Shape].X, Sizes[Shape].Y) : nullptr;
            for (const TCHAR* ImageName : ImageNames)
            {
                auto* Image = Cast<UImage>(Panel->GetWidgetFromName(ImageName));
                if (!TestNotNull(TEXT("Original image widget retained"), Image)) return false;
                auto* Fit = Cast<UScaleBox>(Image->GetParent());
                if (!TestNotNull(TEXT("Every reference has an aspect fit container"), Fit)) return false;
                TestEqual(TEXT("Full image fits without cropping"), Fit->GetStretch(), EStretch::ScaleToFit);
                if (Texture) Image->SetBrushFromTexture(Texture);
                // Match the Blueprint's large proportional brush, which exposed the old height squeeze.
                FSlateBrush Brush = Image->GetBrush();
                Brush.ImageSize = FVector2D(777.f * Sizes[Shape].X / FMath::Max(Sizes[Shape].X, Sizes[Shape].Y),
                    777.f * Sizes[Shape].Y / FMath::Max(Sizes[Shape].X, Sizes[Shape].Y));
                Image->SetBrush(Brush);
            }
            for (float Width : {320.f, 500.f, 1080.f})
            {
                double SingleImageY = 0.0, SingleActionY = 0.0, SingleCaptionY = 0.0;
                FVector2D SingleControlNetPosition;
                for (int32 Mode = 0; Mode < 2; ++Mode)
                {
                    const FString Context = FString::Printf(TEXT("%s/%s/%.0f/%s"), Name, Shapes[Shape], Width, Mode ? TEXT("multi") : TEXT("single"));
                    (Mode ? MultiButton : SingleButton)->OnClicked.Broadcast();
                    TestEqual(Context + TEXT(" selects the intended preview"), Panel->IsSingleReferenceSelected(), Mode == 0);
                    const FVector2D Size(Width, 1200);
                    if (bRender)
                    {
                        FWidgetRenderer Renderer(false);
                        UTextureRenderTarget2D* Target = Renderer.DrawWidget(Slate, Size);
                        Renderer.DrawWidget(Target, Slate, Size, 0.f); // Settle ScaleBox's cached scale.
                        FlushRenderingCommands();
                        TArray<FColor> Pixels;
                        FReadSurfaceDataFlags ReadFlags; ReadFlags.SetLinearToGamma(false);
                        if (!TestNotNull(TEXT("Rendered panel"), Target) ||
                            !TestTrue(TEXT("Read preview pixels"), Target->GameThread_GetRenderTargetResource()->ReadPixels(Pixels, ReadFlags))) return false;
                        TArray64<uint8> PNG;
                        FImageUtils::PNGCompressImageArray(int32(Size.X), int32(Size.Y), Pixels, PNG);
                        const FString Dir = FPaths::ProjectSavedDir() / TEXT("RodinReferencePreviews");
                        IFileManager::Get().MakeDirectory(*Dir, true);
                        const FString File = FString::Printf(TEXT("%s-%s-%.0f-%s.png"), Name, Shapes[Shape], Width, Mode ? TEXT("multi") : TEXT("single"));
                        TestTrue(TEXT("Save preview screenshot"), FFileHelper::SaveArrayToFile(PNG, *(Dir / File)));
                    }
                    Slate->SlatePrepass(1.f);
                    TMap<const SWidget*, FGeometry> Geometries;
                    CollectGeometry(Slate, FGeometry::MakeRoot(Size, FSlateLayoutTransform()), Geometries);
                    const auto* ControlNetGeometry = Geometries.Find(ControlNet->GetCachedWidget().Get());
                    const auto* ActionGeometry = Geometries.Find((Mode ? MultiAction : SingleAction)->GetCachedWidget().Get());
                    const auto* CaptionGeometry = Geometries.Find((Mode ? MultiCaption : SingleCaption)->GetCachedWidget().Get());
                    if (!TestTrue(Context + TEXT(" preview controls are arranged"), ControlNetGeometry && ActionGeometry && CaptionGeometry)) return false;
                    if (Mode == 0)
                    {
                        SingleControlNetPosition = ControlNetGeometry->GetAbsolutePosition();
                        SingleActionY = ActionGeometry->GetAbsolutePosition().Y;
                        SingleCaptionY = CaptionGeometry->GetAbsolutePosition().Y;
                        const auto* CardGeometry = Geometries.Find(SingleCard->GetCachedWidget().Get());
                        const auto* PreviewGeometry = Geometries.Find(Preview->GetCachedWidget().Get());
                        if (!TestTrue(Context + TEXT(" single card and preview are arranged"), CardGeometry && PreviewGeometry)) return false;
                        const double CardCenter = CardGeometry->GetAbsolutePositionAtCoordinates(FVector2D(0.5, 0.5)).X;
                        const double ActionCenter = ActionGeometry->GetAbsolutePositionAtCoordinates(FVector2D(0.5, 0.5)).X;
                        TestTrue(Context + TEXT(" Select image is centered in its card"), FMath::IsNearlyEqual(ActionCenter, CardCenter, 0.1));
                        if (PreviewGeometry->GetLocalSize().X >= CardGeometry->GetLocalSize().X)
                        {
                            const double PreviewCenter = PreviewGeometry->GetAbsolutePositionAtCoordinates(FVector2D(0.5, 0.5)).X;
                            // Slate snaps slot sizes and positions to pixels independently.
                            TestTrue(FString::Printf(TEXT("%s single card is centered (card %.2f, preview %.2f)"), *Context, CardCenter, PreviewCenter),
                                FMath::IsNearlyEqual(CardCenter, PreviewCenter, 1.0));
                        }
                    }
                    else
                    {
                        TestTrue(Context + TEXT(" ControlNet stays in place"), SingleControlNetPosition.Equals(ControlNetGeometry->GetAbsolutePosition(), 0.1));
                        TestTrue(Context + TEXT(" select button keeps its vertical position"), FMath::IsNearlyEqual(SingleActionY, double(ActionGeometry->GetAbsolutePosition().Y), 0.1));
                        TestTrue(Context + TEXT(" caption keeps its vertical position"), FMath::IsNearlyEqual(SingleCaptionY, double(CaptionGeometry->GetAbsolutePosition().Y), 0.1));
                        const auto* ViewportGeometry = Geometries.Find(MultiImage->GetParent()->GetCachedWidget().Get());
                        if (!TestNotNull(Context + TEXT(" first multi-view card is arranged"), ViewportGeometry)) return false;
                        const double CardCenter = ViewportGeometry->GetAbsolutePositionAtCoordinates(FVector2D(0.5, 0.5)).X;
                        const double ActionCenter = ActionGeometry->GetAbsolutePositionAtCoordinates(FVector2D(0.5, 0.5)).X;
                        TestTrue(Context + TEXT(" Select image is centered in the empty multi-view card"), FMath::IsNearlyEqual(ActionCenter, CardCenter, 1.0));

                        MultiRemoveGroup->SetVisibility(ESlateVisibility::Visible);
                        Slate->SlatePrepass(1.f);
                        TMap<const SWidget*, FGeometry> LoadedGeometries;
                        CollectGeometry(Slate, FGeometry::MakeRoot(Size, FSlateLayoutTransform()), LoadedGeometries);
                        const auto* ActionsGeometry = LoadedGeometries.Find(MultiActions->GetCachedWidget().Get());
                        if (!TestNotNull(Context + TEXT(" loaded multi-view actions are arranged"), ActionsGeometry)) return false;
                        const double ActionsCenter = ActionsGeometry->GetAbsolutePositionAtCoordinates(FVector2D(0.5, 0.5)).X;
                        TestTrue(Context + TEXT(" Select image and Remove are centered together"), FMath::IsNearlyEqual(ActionsCenter, CardCenter, 1.0));
                        MultiRemoveGroup->SetVisibility(ESlateVisibility::Collapsed);
                    }
                    for (int32 Index = Mode ? 1 : 0; Index < (Mode ? UE_ARRAY_COUNT(ImageNames) : 1); ++Index)
                    {
                        auto* Image = CastChecked<UImage>(Panel->GetWidgetFromName(ImageNames[Index]));
                        const FGeometry* ImageGeometry = Geometries.Find(Image->GetCachedWidget().Get());
                        const FGeometry* FitGeometry = Geometries.Find(Image->GetParent()->GetCachedWidget().Get());
                        if (!TestNotNull(Context + TEXT(" image arranged"), ImageGeometry) || !TestNotNull(Context + TEXT(" viewport arranged"), FitGeometry)) return false;
                        const FVector2D ImageSize = ImageGeometry->GetAbsoluteSize();
                        const FVector2D FitSize = FitGeometry->GetAbsoluteSize();
                        const float Aspect = float(Sizes[Shape].X) / Sizes[Shape].Y;
                        TestTrue(Context + TEXT(" preserves image aspect"), ImageSize.Y > 0 && FMath::IsNearlyEqual(float(ImageSize.X / ImageSize.Y), Aspect, 0.001f));
                        TestTrue(Context + TEXT(" complete image inside viewport"), ImageSize.X <= FitSize.X + 1 && ImageSize.Y <= FitSize.Y + 1);
                        TestTrue(Context + TEXT(" thumbnail stays 128px square"), FitSize.Equals(FVector2D(128, 128), 0.1));
                        if (Index == 0) SingleImageY = FitGeometry->GetAbsolutePosition().Y;
                        else if (Index == 1)
                            TestTrue(Context + TEXT(" first thumbnail keeps its vertical position"), FMath::IsNearlyEqual(SingleImageY, double(FitGeometry->GetAbsolutePosition().Y), 0.1));
                    }
                }
            }
        }
        Panel->RemoveFromParent();
    }
    return true;
}
#endif
