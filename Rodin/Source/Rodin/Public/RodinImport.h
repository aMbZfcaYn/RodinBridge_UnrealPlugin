#pragma once
#include "CoreMinimal.h"
#include "Kismet/BlueprintFunctionLibrary.h"
#include "RodinImport.generated.h"

class UAnimSequence;
class USkeletalMesh;

/** Import destinations are Unreal package paths, independent of the project's disk location. */
UCLASS()
class RODIN_API URodinImport : public UBlueprintFunctionLibrary
{
    GENERATED_BODY()
public:
    UFUNCTION(BlueprintPure, Category="Rodin|Import") static FString DestinationPath();
    UFUNCTION(BlueprintPure, Category="Rodin|Import") static FString BuildImportCommand(const FString& ModelFile);
    UFUNCTION(BlueprintCallable, Category="Rodin|Import")
    static UAnimSequence* CopyAnimationToMesh(UAnimSequence* Source, USkeletalMesh* Mesh);
    UFUNCTION(BlueprintPure, Category="Rodin|Import") static bool HasSelectedActor();
    UFUNCTION(BlueprintCallable, Category="Rodin|Import")
    static bool InspectFbx(const FString& Filename, bool& bHasMesh, bool& bHasSkin, TArray<FString>& Takes,
        FName& WrappedRoot, double& WrapperScale);
    UFUNCTION(BlueprintCallable, Category="Rodin|Import")
    static bool RestoreFbxRootScale(UAnimSequence* Sequence, FName WrappedRoot, double WrapperScale);
    UFUNCTION(BlueprintCallable, Category="Rodin|Import") static void SetTransferError(const FString& Error);
    static FString ConsumeTransferError();
};
