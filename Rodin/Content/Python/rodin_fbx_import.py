"""Import one Rodin FBX transfer through Unreal's legacy FBX factory."""

import json
import re
from pathlib import Path

import unreal


ASSETS = unreal.EditorAssetLibrary


def _name(value):
    return re.sub(r"[^\w]+", "_", value).strip("_") or "Model"


def _tag(file):
    name = file["source"].stem.lower()
    if file.get("group") in ("pbr", "shaded"):
        return file["group"]
    return next((tag for tag in ("pbr", "shaded") if tag in name.split("_")), "")


def _read_transfer(source):
    if source.suffix.lower() == ".fbx":
        return [{"source": source, "format": "fbx"}]
    entries = json.loads(source.read_text(encoding="utf-8"))
    folder = source.parent.resolve()
    for entry in entries:
        path = (folder / entry["path"]).resolve()
        if folder not in path.parents or not path.is_file():
            raise RuntimeError(f"Invalid or missing transfer file {entry['path']}")
        entry["source"] = path
    return entries


def _inspect(file):
    path = file["source"]
    metadata = unreal.RodinImport.inspect_fbx(str(path))
    if metadata is None:
        raise RuntimeError(f"Could not read FBX {path.name}.")
    has_mesh, has_skin, takes, wrapped_root, wrapper_scale = metadata
    file.update(mesh=has_mesh, skin=has_skin, takes=list(takes), tag=_tag(file),
                wrapped_root=wrapped_root, wrapper_scale=wrapper_scale)


def _is_companion(file):
    return (not file["mesh"] or file.get("group") == "animations" or
            str(file.get("role", "")).lower() in ("animation", "animations", "motion", "clip"))


def _choose_models(files):
    models = [file for file in files if not _is_companion(file)]
    if not models:
        raise RuntimeError("The FBX transfer does not contain a model mesh for its animations.")
    # Material variants can have separate UVs. Prefer a skinned candidate when any
    # candidate is rigged, and keep the base mesh only when no suitable variant exists.
    skinned = [file for file in models if file["skin"]]
    candidates = skinned or models
    variants = [next((file for file in candidates if file["tag"] == tag), None)
                for tag in ("pbr", "shaded")]
    return [variant for variant in variants if variant] or [min(candidates, key=lambda file: (
        str(file.get("role", "")).lower() not in ("model", "mesh", "rigged", "primary"),
        file["source"].stem.lower() != "base", file["source"].name.casefold()))]


def _import(source, folder, factory, options=None):
    task = unreal.AssetImportTask()
    task.filename = str(source)
    task.destination_path = folder
    task.factory = factory
    task.automated = True
    if options is not None:
        task.options = options
    unreal.AssetToolsHelpers.get_asset_tools().import_asset_tasks([task])
    return list(task.get_objects())


def _assets(folder):
    return {path: ASSETS.load_asset(path) for path in ASSETS.list_assets(folder, True, False)}


def _import_fbx(file, folder, skeleton=None, external_textures=False):
    source = file["source"]
    before = set(ASSETS.list_assets(folder, True, False)) if ASSETS.does_directory_exist(folder) else set()
    ui = unreal.FbxImportUI()
    ui.set_editor_property("automated_import_should_detect_type", False)
    ui.set_editor_property("import_mesh", skeleton is None)
    ui.set_editor_property("import_as_skeletal", file["skin"] or skeleton is not None)
    ui.set_editor_property("import_animations", bool(file["takes"]) or skeleton is not None)
    ui.set_editor_property("import_materials", skeleton is None and not external_textures)
    ui.set_editor_property("import_textures", skeleton is None and not external_textures)
    if skeleton is not None:
        ui.set_editor_property("mesh_type_to_import", unreal.FBXImportType.FBXIT_ANIMATION)
        ui.set_editor_property("skeleton", skeleton)
    elif file["skin"]:
        ui.set_editor_property("mesh_type_to_import", unreal.FBXImportType.FBXIT_SKELETAL_MESH)
    else:
        ui.set_editor_property("mesh_type_to_import", unreal.FBXImportType.FBXIT_STATIC_MESH)
        ui.static_mesh_import_data.set_editor_property("combine_meshes", True)
    ui.set_editor_property("original_import_type", ui.get_editor_property("mesh_type_to_import"))
    # Specifying the factory selects Legacy FBX for just this task in UE 5.5.
    imported = {asset.get_path_name(): asset for asset in _import(source, folder, unreal.FbxFactory(), ui) if asset}
    for path, asset in _assets(folder).items():
        if path not in before:
            imported[path] = asset
    meshes = [asset for asset in imported.values() if isinstance(asset, (unreal.StaticMesh, unreal.SkeletalMesh))]
    clips = [asset for asset in imported.values() if isinstance(asset, unreal.AnimSequence)]
    if skeleton is None and not meshes:
        raise RuntimeError(f"Unreal produced no mesh for {source.name}.")
    if len(clips) < len(file["takes"]):
        raise RuntimeError(f"{source.name}: imported {len(clips)} of {len(file['takes'])} takes ({', '.join(file['takes'])}).")
    if skeleton is not None and not clips:
        raise RuntimeError(f"Unreal could not import {source.name} on the model's skeleton.")
    skeletons = [skeleton] if skeleton is not None else [
        mesh.get_editor_property("skeleton") for mesh in meshes if isinstance(mesh, unreal.SkeletalMesh)]
    for clip in clips:
        if clip.get_editor_property("skeleton") not in skeletons or clip.get_play_length() <= 0:
            raise RuntimeError(f"Invalid animation {clip.get_name()} in {source.name}.")
        unreal.RodinImport.restore_fbx_root_scale(clip, file["wrapped_root"], file["wrapper_scale"])
    return meshes, clips


def _texture_role(file):
    name = file["source"].stem.lower().replace("-", "_")
    for role, names in (
        ("normal", ("normal",)), ("roughness", ("roughness", "rough")),
        ("metallic", ("metallic", "metalness", "metal")), ("orm", ("orm", "occlusionroughnessmetallic")),
        ("ao", ("ao", "occlusion")), ("color", ("basecolor", "base_color", "albedo", "diffuse", "shaded", "color")),
    ):
        if any(token in name.split("_") or token in name and len(token) > 2 for token in names):
            return role
    return ""


def _textures_for(model, textures):
    tag = model["tag"]
    if not tag:
        tag = "pbr" if any(_texture_role(file) in ("normal", "orm", "roughness", "metallic") for file in textures) else "shaded"
    eligible = [file for file in textures if _tag(file) in ("", tag)]
    eligible.sort(key=lambda file: (_tag(file) != tag, file["source"].name.casefold()))
    result = {}
    for file in eligible:
        role = _texture_role(file)
        if role and (tag == "pbr" or role == "color"):
            result.setdefault(role, file["source"])
    if not result and tag == "shaded" and len(eligible) == 1:
        result["color"] = eligible[0]["source"]
    return result


def _bind_material(meshes, textures, folder):
    if not textures:
        return
    editing = unreal.MaterialEditingLibrary
    material = unreal.AssetToolsHelpers.get_asset_tools().create_asset(
        "M_Rodin", folder, unreal.Material, unreal.MaterialFactoryNew())
    if material is None:
        raise RuntimeError("Could not create the Rodin material.")
    properties = unreal.MaterialProperty
    inputs = {"color": properties.MP_BASE_COLOR, "normal": properties.MP_NORMAL,
              "roughness": properties.MP_ROUGHNESS, "metallic": properties.MP_METALLIC,
              "ao": properties.MP_AMBIENT_OCCLUSION}
    for index, (role, path) in enumerate(textures.items()):
        texture = next((asset for asset in _import(path, folder, unreal.TextureFactory()) if isinstance(asset, unreal.Texture2D)), None)
        if texture is None:
            raise RuntimeError(f"Could not import texture {path.name}.")
        expression = editing.create_material_expression(material, unreal.MaterialExpressionTextureSample, -400, index * 250)
        expression.set_editor_property("texture", texture)
        if role == "normal":
            texture.set_editor_property("compression_settings", unreal.TextureCompressionSettings.TC_NORMALMAP)
            texture.set_editor_property("srgb", False)
            sampler = unreal.MaterialSamplerType.SAMPLERTYPE_NORMAL
        elif role != "color":
            texture.set_editor_property("compression_settings", unreal.TextureCompressionSettings.TC_MASKS)
            texture.set_editor_property("srgb", False)
            sampler = unreal.MaterialSamplerType.SAMPLERTYPE_MASKS
        else:
            sampler = unreal.MaterialSamplerType.SAMPLERTYPE_COLOR
        expression.set_editor_property("sampler_type", sampler)
        if role == "orm":
            for channel, scalar in zip(("R", "G", "B"), ("ao", "roughness", "metallic")):
                if scalar not in textures:
                    editing.connect_material_property(expression, channel, inputs[scalar])
        else:
            editing.connect_material_property(expression, "RGB" if role in ("color", "normal") else "R", inputs[role])
    editing.recompile_material(material)
    for mesh in meshes:
        if isinstance(mesh, unreal.StaticMesh):
            for index in range(len(mesh.get_editor_property("static_materials"))):
                mesh.set_material(index, material)
        else:
            slots = mesh.get_editor_property("materials")
            for slot in slots:
                slot.set_editor_property("material_interface", material)
            mesh.set_editor_property("materials", slots)


def _place(mesh):
    editor = unreal.get_editor_subsystem(unreal.UnrealEditorSubsystem)
    if not editor.get_editor_world():
        raise RuntimeError("Open an editor level before importing Rodin assets.")
    actors = unreal.get_editor_subsystem(unreal.EditorActorSubsystem)
    actor = actors.spawn_actor_from_object(mesh, unreal.Vector())
    if actor is None:
        raise RuntimeError(f"Could not place the imported mesh {mesh.get_name()} in the level.")
    actors.set_selected_level_actors([actor])
    return actors, actor


def _import_transfer(source, destination):
    files = _read_transfer(source)
    fbx = [file for file in files if file["format"] == "fbx"]
    for file in fbx:
        _inspect(file)
    models = _choose_models(fbx)
    textures = [file for file in files if file["format"] != "fbx"]
    hint = _name(models[0]["source"].stem)
    folder, _ = unreal.AssetToolsHelpers.get_asset_tools().create_unique_asset_name(f"{destination}/{hint}", "")
    # create_unique_asset_name checks packages, whereas each import occupies a directory.
    candidate = folder
    index = 1
    while ASSETS.does_directory_exist(candidate):
        candidate = f"{folder}_{index:03d}"
        index += 1
    folder = candidate
    actor = None
    try:
        primary_mesh = None
        all_clips = []
        for model in models:
            model_folder = f"{folder}/{model['tag']}" if model["tag"] else folder
            maps = _textures_for(model, textures)
            meshes, clips = _import_fbx(model, model_folder, external_textures=bool(maps))
            _bind_material(meshes, maps, model_folder)
            primary_mesh = primary_mesh or meshes[0]
            all_clips.extend(clips)

        skeleton = primary_mesh.get_editor_property("skeleton") if isinstance(primary_mesh, unreal.SkeletalMesh) else None
        for index, file in enumerate(fbx):
            if file in models:
                continue
            if not _is_companion(file) and (file["tag"] or not file["takes"]):
                continue
            if not skeleton:
                raise RuntimeError(f"No skeletal mesh was available for {file['source'].name}.")
            if not file["takes"]:
                raise RuntimeError(f"No animation takes were found in {file['source'].name}.")
            _, clips = _import_fbx(file, f"{folder}/Animations/{index:02d}_{_name(file['source'].stem)}", skeleton)
            all_clips.extend(clips)

        assets = _assets(folder)
        if not ASSETS.save_loaded_assets(list(assets.values()), True):
            raise RuntimeError(f"Could not save all imported assets in {folder}.")
        actor_system, actor = _place(primary_mesh)
        unreal.log(f"Rodin FBX import succeeded: {len(assets)} assets, {len(all_clips)} animations in {folder}")
        return list(assets)
    except Exception:
        if actor is not None:
            actor_system.destroy_actor(actor)
        if ASSETS.does_directory_exist(folder):
            ASSETS.delete_directory(folder)
        raise


def import_transfer(source, destination):
    unreal.RodinImport.set_transfer_error("")
    try:
        return _import_transfer(Path(source), destination)
    except Exception as error:
        unreal.RodinImport.set_transfer_error(str(error))
        raise


def repair_existing_animations(folder, source_fbx=None):
    """Repair and save affected AnimSequences using their source or an explicit FBX."""
    if source_fbx is not None and not Path(source_fbx).is_file():
        raise RuntimeError(f"Could not find the source FBX {source_fbx}.")
    root_info = {}
    repaired = []
    for asset in _assets(folder).values():
        if not isinstance(asset, unreal.AnimSequence):
            continue
        import_data = asset.get_editor_property("asset_import_data")
        if not isinstance(import_data, unreal.FbxAnimSequenceImportData):
            continue
        source = source_fbx or import_data.get_first_filename()
        if not source or not Path(source).is_file():
            unreal.log_warning(f"Rodin could not find the source FBX for {asset.get_path_name()}.")
            continue
        if source not in root_info:
            metadata = unreal.RodinImport.inspect_fbx(source)
            root_info[source] = metadata[-2:] if metadata else None
        info = root_info[source]
        if info and unreal.RodinImport.restore_fbx_root_scale(asset, *info):
            repaired.append(asset)
    if repaired and not ASSETS.save_loaded_assets(repaired, True):
        raise RuntimeError(f"Could not save all repaired animations in {folder}.")
    unreal.log(f"Rodin repaired {len(repaired)} FBX animations in {folder}.")
    return [asset.get_path_name() for asset in repaired]
