#include "RodinGenerationPanel.h"
#include "RodinGenerationSettings.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "Misc/AutomationTest.h"
#include "Blueprint/WidgetTree.h"
#include "Components/Image.h"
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
        TestFalse(TEXT("Reference area has no shared fixed height"), Preview->IsHeightOverride());
        auto* MultiPreview = Cast<UScrollBox>(Panel->GetWidgetFromName(TEXT("preview_ScrollBox")));
        if (!TestNotNull(TEXT("Multi image scrolling"), MultiPreview)) return false;
        TestEqual(TEXT("Both panel layouts scroll references horizontally"), MultiPreview->GetOrientation(), Orient_Horizontal);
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
                Image->GetParent()->GetParent()->GetParent()->SetVisibility(ESlateVisibility::Visible);
                if (Texture) Image->SetBrushFromTexture(Texture);
                // Match the Blueprint's large proportional brush, which exposed the old height squeeze.
                FSlateBrush Brush = Image->GetBrush();
                Brush.ImageSize = FVector2D(777.f * Sizes[Shape].X / FMath::Max(Sizes[Shape].X, Sizes[Shape].Y),
                    777.f * Sizes[Shape].Y / FMath::Max(Sizes[Shape].X, Sizes[Shape].Y));
                Image->SetBrush(Brush);
            }
            for (float Width : {320.f, 500.f, 1080.f}) for (int32 Mode = 0; Mode < 2; ++Mode)
            {
                const FString Context = FString::Printf(TEXT("%s/%s/%.0f/%s"), Name, Shapes[Shape], Width, Mode ? TEXT("multi") : TEXT("single"));
                Switcher->SetActiveWidgetIndex(Mode);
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
                    if (Index != 0) TestTrue(Context + TEXT(" thumbnail stays 128px square"), FMath::IsNearlyEqual(float(FitSize.X), 128.f, 1.f) && FMath::IsNearlyEqual(float(FitSize.Y), 128.f, 1.f));
                    if (Index == 0 && Width >= 500) TestTrue(Context + TEXT(" useful single image height"), FitSize.Y >= 279);
                }
            }
        }
        Panel->RemoveFromParent();
    }
    return true;
}
#endif
