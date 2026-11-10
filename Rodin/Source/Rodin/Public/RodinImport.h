#pragma once
#include "CoreMinimal.h"
#include "Kismet/BlueprintFunctionLibrary.h"
#include "RodinImport.generated.h"

/** Import destinations are Unreal package paths, independent of the project's disk location. */
UCLASS()
class RODIN_API URodinImport : public UBlueprintFunctionLibrary
{
    GENERATED_BODY()
public:
    UFUNCTION(BlueprintPure, Category="Rodin|Import") static FString DestinationPath();
    UFUNCTION(BlueprintPure, Category="Rodin|Import") static FString BuildImportCommand(const FString& ModelFile);
    UFUNCTION(BlueprintPure, Category="Rodin|Import") static bool HasSelectedActor();
};
