#include "RodinImport.h"
#include "Animation/AnimSequence.h"
#include "Animation/Skeleton.h"
#include "Animation/AnimData/IAnimationDataController.h"
#include "Animation/AnimData/IAnimationDataModel.h"
#include "AssetToolsModule.h"
#include "Editor.h"
#include "Engine/Selection.h"
#include "Engine/SkeletalMesh.h"
#include "GameFramework/Actor.h"
#include "Dom/JsonValue.h"
#include "Misc/PackageName.h"
#include "Misc/Paths.h"
#include "Modules/ModuleManager.h"
#include "Serialization/JsonSerializer.h"

namespace { FString TransferError; }

void URodinImport::SetTransferError(const FString& Error) { TransferError = Error; }
FString URodinImport::ConsumeTransferError()
{
    FString Error = MoveTemp(TransferError);
    TransferError.Reset();
    return Error;
}

FString URodinImport::DestinationPath() { return TEXT("/Game/RodinBridge"); }
FString URodinImport::BuildImportCommand(const FString& ModelFile)
{
    // A JSON array containing one string is also a Python expression. This safely quotes
    // spaces, backslashes, apostrophes, Unicode and control characters in filesystem paths.
    TArray<TSharedPtr<FJsonValue>> Paths{MakeShared<FJsonValueString>(ModelFile)};
    FString Quoted;
    FJsonSerializer::Serialize(Paths, TJsonWriterFactory<>::Create(&Quoted));
    const FString Extension = FPaths::GetExtension(ModelFile).ToLower();
    if (Extension == TEXT("fbx") || Extension == TEXT("rodinbundle"))
        return FString::Printf(TEXT("from rodin_fbx_import import import_transfer\nasset_paths = import_transfer(%s[0], '%s')\n"), *Quoted, *DestinationPath());

    return FString::Printf(TEXT("import unreal\nimport os\nROOT_LAYER_FILENAME = %s[0]\nDESTINATION_CONTENT_PATH = '%s'\n"), *Quoted, *DestinationPath()) + TEXT(R"PY(
if not os.path.isfile(ROOT_LAYER_FILENAME):
    raise RuntimeError('Rodin model file does not exist: ' + ROOT_LAYER_FILENAME)
options = unreal.UsdStageImportOptions()
options.import_actors = True
options.import_geometry = True
options.import_skeletal_animations = True
options.import_level_sequences = True
options.import_materials = True
options.prim_path_folder_structure = False
options.prims_to_import = ['/']
task = unreal.AssetImportTask()
task.filename = ROOT_LAYER_FILENAME
task.destination_path = DESTINATION_CONTENT_PATH
task.automated = True
task.options = options
task.replace_existing = True
unreal.AssetToolsHelpers.get_asset_tools().import_asset_tasks([task])
asset_paths = list(task.get_editor_property('imported_object_paths'))
if not asset_paths:
    raise RuntimeError('Rodin USD import produced no assets in ' + DESTINATION_CONTENT_PATH)
try:
    if any(isinstance(asset, unreal.SkeletalMesh) for asset in task.get_objects()):
        from rodin_usd_animations import import_additional_animations
        asset_paths += import_additional_animations(ROOT_LAYER_FILENAME, task.get_objects())
except Exception as error:
    unreal.log_warning('Rodin could not import additional skeletal animations: ' + str(error))
unreal.log('Rodin USD import succeeded: ' + str(len(asset_paths)) + ' assets in ' + DESTINATION_CONTENT_PATH)
)PY");
}
bool URodinImport::RestoreFbxRootScale(UAnimSequence* Sequence, FName WrappedRoot, double WrapperScale)
{
    if (!Sequence || !Sequence->GetSkeleton() || WrappedRoot.IsNone() ||
        !FMath::IsFinite(WrapperScale) || WrapperScale <= UE_SMALL_NUMBER || FMath::IsNearlyEqual(WrapperScale, 1.0)) return false;
    const FReferenceSkeleton& Skeleton = Sequence->GetSkeleton()->GetReferenceSkeleton();
    if (Skeleton.GetRawBoneNum() == 0 || Skeleton.GetBoneName(0) != WrappedRoot) return false;

    const IAnimationDataModel* Model = Sequence->GetDataModel();
    if (!Model || !Model->IsValidBoneTrackName(WrappedRoot)) return false;
    const FVector ReferenceScale = Skeleton.GetRawRefBonePose()[0].GetScale3D();
    TArray<FTransform> Keys;
    Model->GetBoneTrackTransforms(WrappedRoot, Keys);
    if (Keys.IsEmpty()) return false;

    // Match the size of the missing wrapper to the bind pose for every key.
    // This also skips clips that the importer already scaled or we repaired before.
    for (const FTransform& Key : Keys)
        if (!(Key.GetScale3D() * WrapperScale).Equals(ReferenceScale, ReferenceScale.GetAbsMax() * 0.005)) return false;

    TArray<FVector> Positions, Scales;
    TArray<FQuat> Rotations;
    Positions.Reserve(Keys.Num());
    Rotations.Reserve(Keys.Num());
    Scales.Reserve(Keys.Num());
    for (const FTransform& Key : Keys)
    {
        Positions.Add(Key.GetTranslation() * WrapperScale);
        Rotations.Add(Key.GetRotation());
        Scales.Add(Key.GetScale3D() * WrapperScale);
    }
    IAnimationDataController& Controller = Sequence->GetController();
    if (!Controller.SetBoneTrackKeys(WrappedRoot, Positions, Rotations, Scales)) return false;
    Sequence->MarkPackageDirty();
    UE_LOG(LogTemp, Log, TEXT("Rodin restored FBX wrapper scale %g on %s (%s)."),
        WrapperScale, *Sequence->GetName(), *WrappedRoot.ToString());
    return true;
}

UAnimSequence* URodinImport::CopyAnimationToMesh(UAnimSequence* Source, USkeletalMesh* Mesh)
{
    USkeleton* SourceSkeleton = Source ? Source->GetSkeleton() : nullptr;
    USkeleton* TargetSkeleton = Mesh ? Mesh->GetSkeleton() : nullptr;
    if (!SourceSkeleton || !TargetSkeleton) return nullptr;

    // A clip from the same USD skin can share the original skeleton only if the
    // bone hierarchy matches. Bone indices are used by the imported tracks.
    const FReferenceSkeleton& SourceBones = SourceSkeleton->GetReferenceSkeleton();
    const FReferenceSkeleton& TargetBones = TargetSkeleton->GetReferenceSkeleton();
    if (SourceBones.GetNum() != TargetBones.GetNum()) return nullptr;
    for (int32 Index = 0; Index < SourceBones.GetNum(); ++Index)
    {
        if (SourceBones.GetBoneName(Index) != TargetBones.GetBoneName(Index) ||
            SourceBones.GetParentIndex(Index) != TargetBones.GetParentIndex(Index)) return nullptr;
    }

    IAssetTools& AssetTools = FModuleManager::LoadModuleChecked<FAssetToolsModule>(TEXT("AssetTools")).Get();
    const FString Folder = FPackageName::GetLongPackagePath(Mesh->GetOutermost()->GetName());
    FString PackageName, UniqueName;
    AssetTools.CreateUniqueAssetName(Folder / Source->GetName(), TEXT(""), PackageName, UniqueName);
    UAnimSequence* Result = Cast<UAnimSequence>(AssetTools.DuplicateAsset(UniqueName, Folder, Source));
    if (Result)
    {
        Result->SetSkeleton(TargetSkeleton);
        Result->SetPreviewMesh(Mesh);
        Result->MarkPackageDirty();
    }
    return Result;
}

bool URodinImport::HasSelectedActor()
{
    USelection* Selection = GEditor ? GEditor->GetSelectedActors() : nullptr;
    if (!Selection) return false;
    for (FSelectionIterator It(*Selection); It; ++It)
        if (IsValid(Cast<AActor>(*It))) return true;
    return false;
}
