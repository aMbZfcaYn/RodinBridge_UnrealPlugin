#pragma once
#include "Components/Button.h"
#include "Components/ComboBoxString.h"
#include "Brushes/SlateRoundedBoxBrush.h"
#include "UObject/UnrealType.h"

namespace RodinPanelStyle
{
    inline FButtonStyle Button()
    {
        FButtonStyle S;
        S.SetNormal(FSlateRoundedBoxBrush(FLinearColor::White, 4.f));
        S.SetHovered(FSlateRoundedBoxBrush(FLinearColor(0.8f,0.85f,0.95f), 4.f));
        S.SetPressed(FSlateRoundedBoxBrush(FLinearColor(0.65f,0.7f,0.8f), 4.f));
        S.SetDisabled(FSlateRoundedBoxBrush(FLinearColor(0.12f,0.14f,0.18f), 4.f));
        S.SetNormalForeground(FSlateColor(FLinearColor(0.86f,0.89f,0.94f)));
        S.SetHoveredForeground(FSlateColor(FLinearColor::White));
        S.SetPressedForeground(FSlateColor(FLinearColor::White));
        S.SetDisabledForeground(FSlateColor(FLinearColor(0.35f,0.38f,0.42f)));
        S.SetNormalPadding(FMargin(10,8)); S.SetPressedPadding(FMargin(10,8));
        return S;
    }
    inline const FLinearColor SelectedChoice(0.1f, 0.43f, 0.72f);
    inline const FLinearColor UnselectedChoice(0.11f, 0.13f, 0.17f);
    inline const FLinearColor ChoiceText(0.90f, 0.93f, 0.97f);

    inline void SetChoice(UButton* ButtonWidget, bool bSelected)
    {
        if (!ButtonWidget) return;
        FButtonStyle Style = Button();
        // Keep hover and press distinct without changing padding or fading the label.
        Style.Hovered.TintColor = FSlateColor(FLinearColor(1.18f, 1.18f, 1.18f));
        Style.Pressed.TintColor = FSlateColor(FLinearColor(0.84f, 0.84f, 0.84f));
        ButtonWidget->SetStyle(Style);
        ButtonWidget->SetColorAndOpacity(FLinearColor::White);
        ButtonWidget->SetBackgroundColor(bSelected ? SelectedChoice : UnselectedChoice);
    }

    // Use serializable colors and the engine's persistent default font asset.
    // Editor AppStyle colors/fonts contain shared runtime data that does not survive asset saving.
    inline void Combo(UComboBoxString* C)
    {
        FComboBoxStyle Style = GetDefault<UComboBoxString>()->GetWidgetStyle();
        FButtonStyle B = Button();
        B.Normal.TintColor = FSlateColor(FLinearColor(0.07f,0.085f,0.11f));
        B.Hovered.TintColor = FSlateColor(FLinearColor(0.1f,0.13f,0.18f));
        B.Pressed.TintColor = FSlateColor(FLinearColor(0.05f,0.065f,0.09f));
        Style.ComboButtonStyle.SetButtonStyle(B);
        C->SetWidgetStyle(Style);
        FTableRowStyle Row = GetDefault<UComboBoxString>()->GetItemStyle();
        Row.SetTextColor(FSlateColor(FLinearColor(0.85f,0.88f,0.93f)));
        Row.SetSelectedTextColor(FSlateColor(FLinearColor::White));
        Row.SetEvenRowBackgroundBrush(FSlateRoundedBoxBrush(FLinearColor(0.04f,0.05f,0.07f),0.f));
        Row.SetOddRowBackgroundBrush(FSlateRoundedBoxBrush(FLinearColor(0.04f,0.05f,0.07f),0.f));
        C->SetItemStyle(Row);
        C->SetContentPadding(FMargin(10, 7));
        FSlateFontInfo Font = GetDefault<UComboBoxString>()->GetFont(); Font.Size = 12; Font.TypefaceFontName = TEXT("Regular");
        if (FStructProperty* P = FindFProperty<FStructProperty>(C->GetClass(), TEXT("Font")))
            P->CopyCompleteValue(P->ContainerPtrToValuePtr<void>(C), &Font);
        const FSlateColor Color(FLinearColor(0.85f, 0.88f, 0.93f));
        if (FStructProperty* P = FindFProperty<FStructProperty>(C->GetClass(), TEXT("ForegroundColor")))
            P->CopyCompleteValue(P->ContainerPtrToValuePtr<void>(C), &Color);
    }
}
