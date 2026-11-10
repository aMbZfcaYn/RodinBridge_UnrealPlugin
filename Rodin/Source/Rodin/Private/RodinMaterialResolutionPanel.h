#pragma once
#include "CoreMinimal.h"
class UBlueprint;

namespace RodinMaterialResolutionPanel
{
    // Adapts both shipped panels in memory, without changing their on-disk UE version.
    bool Apply(UBlueprint* Panel, FString& OutError);
}
