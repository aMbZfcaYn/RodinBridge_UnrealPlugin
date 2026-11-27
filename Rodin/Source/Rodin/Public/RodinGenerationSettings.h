#pragma once
#include "CoreMinimal.h"
#include "Blueprint/UserWidget.h"
#include "EditorUtilityWidget.h"
#include "Components/ComboBoxString.h"
#include "RodinBridgeSubsystem.h"
#include "RodinTextureSettings.h"
#include "RodinGenerationSettings.generated.h"

class UButton;
class UTextBlock;
class USpinBox;
class UCheckBox;
class UVerticalBox;
class USlider;

/** Shared native controls embedded in both persisted task-panel Blueprints. */
UCLASS()
class RODIN_API URodinGenerationSettings : public UUserWidget
{
    GENERATED_BODY()
public:
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category="Rodin") FString Version = TEXT("Gen-2.5");
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category="Rodin") FString LegacyMode = TEXT("Default");
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category="Rodin") FString ThinkingEffort = TEXT("gen-2.5-medium");
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category="Rodin") FString Topology = TEXT("Raw");
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category="Rodin") int32 StandardQuality = 18000;
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category="Rodin") bool bTenMillion = false;
    void AttachPanel(UUserWidget* InPanel);
    void Refresh();
    FString Mode() const;
    int32 Quality() const;
    FString MaterialResolution() const;
    FRodinTextureSettings TextureSettings() const;
    UFUNCTION(BlueprintCallable, Category="Rodin") void SelectVersion(FString NewVersion);
    UFUNCTION(BlueprintCallable, Category="Rodin") void SelectLegacyMode(FString NewMode);
    UFUNCTION(BlueprintCallable, Category="Rodin") void SelectThinkingEffort(FString NewEffort);
    UFUNCTION(BlueprintCallable, Category="Rodin") void SelectTopology(FString NewTopology);
    UFUNCTION(BlueprintCallable, Category="Rodin") void SetHighPoly(bool bEnabled);
    UFUNCTION(BlueprintCallable, Category="Rodin") void SetQuality(int32 Value);
protected:
    virtual TSharedRef<SWidget> RebuildWidget() override;
private:
    UPROPERTY(Transient) TObjectPtr<UUserWidget> Panel;
    UPROPERTY(Transient) TObjectPtr<UComboBoxString> LegacyCombo;
    UPROPERTY(Transient) TObjectPtr<UComboBoxString> EffortCombo;
    UPROPERTY(Transient) TObjectPtr<UComboBoxString> TopologyCombo;
    UPROPERTY(Transient) TObjectPtr<USpinBox> QualityInput;
    UPROPERTY(Transient) TObjectPtr<USlider> QualitySlider;
    UPROPERTY(Transient) TObjectPtr<UCheckBox> HighPoly;
    UPROPERTY(Transient) TObjectPtr<UTextBlock> RangeLabel;
    UPROPERTY(Transient) TObjectPtr<UVerticalBox> LegacyGroup;
    UPROPERTY(Transient) TObjectPtr<UVerticalBox> EffortGroup;
    UPROPERTY(Transient) TObjectPtr<UButton> Gen15Button;
    UPROPERTY(Transient) TObjectPtr<UButton> Gen2Button;
    UPROPERTY(Transient) TObjectPtr<UButton> Gen25Button;
    UPROPERTY(Transient) TObjectPtr<UVerticalBox> TextureGroup;
    UPROPERTY(Transient) TObjectPtr<UComboBoxString> TextureFamilyCombo;
    UPROPERTY(Transient) TObjectPtr<UVerticalBox> TextureEffortGroup;
    UPROPERTY(Transient) TObjectPtr<UComboBoxString> TextureEffortCombo;
    UPROPERTY(Transient) TObjectPtr<UComboBoxString> EnhancementCombo;
    UPROPERTY(Transient) TObjectPtr<UCheckBox> DelightCheck;
    ERodinTextureMode NativeTextureMode = ERodinTextureMode::Medium;
    ERodinTextureEnhancement TextureEnhancement = ERodinTextureEnhancement::Off;
    bool bLegacyTexture = false;
    bool bTextureDelight = false;
    bool bHighResolution = true;
    bool bRefreshing = false;
    UFUNCTION() void Gen15Clicked();
    UFUNCTION() void Gen2Clicked();
    UFUNCTION() void Gen25Clicked();
    UFUNCTION() void LegacyChanged(FString Selection, ESelectInfo::Type Type);
    UFUNCTION() void EffortChanged(FString Selection, ESelectInfo::Type Type);
    UFUNCTION() void TopologyChanged(FString Selection, ESelectInfo::Type Type);
    UFUNCTION() void QualityChanged(float Value);
    UFUNCTION() void SliderChanged(float Value);
    UFUNCTION() void HighPolyChanged(bool bChecked);
    UFUNCTION() void ShadedClicked();
    UFUNCTION() void PBRClicked();
    UFUNCTION() void TextureFamilyChanged(FString Selection, ESelectInfo::Type Type);
    UFUNCTION() void TextureEffortChanged(FString Selection, ESelectInfo::Type Type);
    UFUNCTION() void EnhancementChanged(FString Selection, ESelectInfo::Type Type);
    UFUNCTION() void DelightChanged(bool bChecked);
    UFUNCTION() void WorkflowChanged(FString Selection, ESelectInfo::Type Type);
    UFUNCTION() void ResolutionChanged(FString Selection, ESelectInfo::Type Type);
    void SelectMaterial(bool bPBR);
};

/** Native initialization and pure graph endpoints shared by the legacy transport graphs. */
UCLASS()
class RODIN_API URodinTaskPanel : public UEditorUtilityWidget
{
    GENERATED_BODY()
public:
    UFUNCTION(BlueprintPure, Category="Rodin|Generation") FString GenerationMode() const;
    UFUNCTION(BlueprintPure, Category="Rodin|Generation") FString GenerationTopology() const;
    UFUNCTION(BlueprintPure, Category="Rodin|Generation") int32 GenerationQuality() const;
    UFUNCTION(BlueprintPure, Category="Rodin|Generation") FString GenerationMaterialResolution() const;
    UFUNCTION(BlueprintPure, Category="Rodin|Generation") FRodinTextureSettings GenerationTextureSettings() const;
    UFUNCTION(BlueprintPure, Category="Rodin|Input") bool IsSingleReferenceSelected() const;
    UFUNCTION(BlueprintPure, Category="Rodin|Input") bool HasSelectedReference() const;
    UFUNCTION(BlueprintCallable, Category="Rodin|UI")
    void StyleChoices(UButton* First, UButton* Second, UButton* Third, UButton* Fourth, UButton* Selected);
    UFUNCTION(BlueprintPure, Category="Rodin|Generation") FString NormalizeOutgoingMessage(const FString& Message) const;
    UFUNCTION(BlueprintCallable, Category="Rodin|Transport") void HandleTransportDisconnected(class URodinWS* Socket, int32 CloseCode, const FString& Reason);
    UFUNCTION(BlueprintCallable, Category="Rodin|Transport") void HandleTransportConnected(class URodinWS* Socket);
    UFUNCTION(BlueprintCallable, Category="Rodin|Import") void HandleImportFailure();
    UFUNCTION(BlueprintCallable, Category="Rodin|Transport") void PrepareBridgeSubmission();
    UFUNCTION(BlueprintImplementableEvent, Category="Rodin|Transport")
    void ReceiveBridgeEvent(ERodinBridgeEvent Event, URodinWSServer* RodinWSServer, URodinWS* ClientRodinWS,
        const FString& Message, ERodinWSOpCode OpCode, int32 CloseCode);
    URodinGenerationSettings* Settings() const;
protected:
    virtual void NativeConstruct() override;
    virtual void NativeDestruct() override;
private:
    UFUNCTION() void SelectSingleReference();
    UFUNCTION() void SelectMultiReference();
    void SelectReferenceMode(bool bSingle);
};
