#include "RodinImport.h"
#include "Editor.h"
#include "Engine/Selection.h"
#include "GameFramework/Actor.h"
#include "Dom/JsonValue.h"
#include "Serialization/JsonSerializer.h"

FString URodinImport::DestinationPath() { return TEXT("/Game/RodinBridge"); }
FString URodinImport::BuildImportCommand(const FString& ModelFile)
{
    // A JSON array containing one string is also a Python expression. This safely quotes
    // spaces, backslashes, apostrophes, Unicode and control characters in filesystem paths.
    TArray<TSharedPtr<FJsonValue>> Paths{MakeShared<FJsonValueString>(ModelFile)};
    FString Quoted;
    FJsonSerializer::Serialize(Paths, TJsonWriterFactory<>::Create(&Quoted));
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
unreal.log('Rodin USD import succeeded: ' + str(len(asset_paths)) + ' assets in ' + DESTINATION_CONTENT_PATH)
)PY");
}
bool URodinImport::HasSelectedActor()
{
    USelection* Selection = GEditor ? GEditor->GetSelectedActors() : nullptr;
    if (!Selection) return false;
    for (FSelectionIterator It(*Selection); It; ++It)
        if (IsValid(Cast<AActor>(*It))) return true;
    return false;
}
