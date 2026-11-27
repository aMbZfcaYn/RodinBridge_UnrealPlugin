"""Import additional composed USD animation clips for a single skeleton."""

import tempfile
import uuid
from pathlib import Path

import unreal
from pxr import Sdf, Usd, UsdGeom, UsdSkel


def _find_clips(stage):
    skeletons = [prim for prim in stage.Traverse() if prim.IsA(UsdSkel.Skeleton)]
    if len(skeletons) != 1:
        return None, []
    skeleton = UsdSkel.Skeleton(skeletons[0])
    joint_set = set(skeleton.GetJointsAttr().Get() or [])
    query = UsdSkel.Cache().GetSkelQuery(skeleton)
    active = query.GetAnimQuery() if query else None
    active_path = active.GetPrim().GetPath() if active else None
    clips = []
    for prim in stage.Traverse():
        if not prim.IsA(UsdSkel.Animation) or prim.GetPath() == active_path:
            continue
        animation = UsdSkel.Animation(prim)
        joints = set(animation.GetJointsAttr().Get() or [])
        channels = (animation.GetTranslationsAttr(), animation.GetRotationsAttr(), animation.GetScalesAttr())
        if joints and joints <= joint_set and any(channel.GetNumTimeSamples() for channel in channels):
            clips.append(prim.GetPath())
    return skeleton, clips


def _write_overlay(filename, stage, skeleton_path, clip):
    layer = Sdf.Layer.CreateNew(str(filename))
    layer.subLayerPaths = [Path(stage.GetRootLayer().realPath).as_posix()]
    overlay = Usd.Stage.Open(layer)
    # Stage settings must be authored on the root layer.
    overlay.SetTimeCodesPerSecond(stage.GetTimeCodesPerSecond())
    overlay.SetFramesPerSecond(stage.GetFramesPerSecond())
    overlay.SetStartTimeCode(stage.GetStartTimeCode())
    overlay.SetEndTimeCode(stage.GetEndTimeCode())
    UsdGeom.SetStageUpAxis(overlay, UsdGeom.GetStageUpAxis(stage))
    UsdGeom.SetStageMetersPerUnit(overlay, UsdGeom.GetStageMetersPerUnit(stage))
    skeleton = overlay.GetPrimAtPath(skeleton_path)
    UsdSkel.BindingAPI.Apply(skeleton).CreateAnimationSourceRel().SetTargets([clip])
    layer.Save()


def _import_clip(filename, destination, asset_tools):
    # UE requires geometry to produce skeletal animation. Import it into a
    # temporary folder with scene placement and level sequences disabled.
    options = unreal.UsdStageImportOptions()
    options.import_actors = False
    options.import_geometry = True
    options.import_skeletal_animations = True
    options.import_level_sequences = False
    options.import_materials = False
    options.prim_path_folder_structure = False
    options.prims_to_import = ['/']
    task = unreal.AssetImportTask()
    task.filename = str(filename)
    task.destination_path = destination
    task.automated = True
    task.options = options
    asset_tools.import_asset_tasks([task])
    sequences = [asset for asset in task.get_objects() if isinstance(asset, unreal.AnimSequence)]
    if len(sequences) != 1:
        raise RuntimeError('Expected one AnimSequence from the isolated USD import')
    return sequences[0]


def import_additional_animations(filename, imported_objects):
    stage = Usd.Stage.Open(filename)
    skeleton, clips = _find_clips(stage)
    if not clips:
        return []
    meshes = [asset for asset in imported_objects if isinstance(asset, unreal.SkeletalMesh)]
    if len(meshes) != 1:
        raise RuntimeError('Cannot identify a unique SkeletalMesh for the additional animations')

    assets = unreal.get_editor_subsystem(unreal.EditorAssetSubsystem)
    asset_tools = unreal.AssetToolsHelpers.get_asset_tools()
    scratch_root = '/Game/RodinBridgeAnimationTemp/' + uuid.uuid4().hex
    added = []
    try:
        with tempfile.TemporaryDirectory(prefix='rodin-usd-animation-') as temporary:
            for index, clip in enumerate(clips):
                clip_name = 'Clip' + str(index)
                overlay = Path(temporary) / (clip_name + '.usda')
                destination = scratch_root + '/' + clip_name
                try:
                    _write_overlay(overlay, stage, skeleton.GetPath(), clip)
                    sequence = _import_clip(overlay, destination, asset_tools)
                    published = unreal.RodinImport.copy_animation_to_mesh(sequence, meshes[0])
                    if published is None:
                        raise RuntimeError('Could not bind the animation to the original skeleton')
                    added.append(published.get_path_name())
                except Exception as error:
                    unreal.log_warning(f'Rodin could not import animation {clip}: {error}')
    finally:
        if assets.does_directory_exist(scratch_root) and not assets.delete_directory(scratch_root):
            unreal.log_warning(f'Rodin could not remove temporary animation assets: {scratch_root}')
    return added
