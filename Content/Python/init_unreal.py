"""
Runs automatically when the Unreal Editor starts (Python Editor Script Plugin).
Imports the Blender models from SourceArt/Models into /Game/Models once.
If anything fails the game still runs with primitive fallbacks.
"""
import os

import unreal

MODELS = ["SM_Basketball", "SM_RimNet"]
DEST = "/Game/Models"

_handle = None


def _asset_subsystem():
    return unreal.get_editor_subsystem(unreal.EditorAssetSubsystem)


def _import_missing():
    assets = _asset_subsystem()
    src_dir = os.path.join(unreal.Paths.convert_relative_path_to_full(unreal.Paths.project_dir()), "SourceArt", "Models")
    tasks = []
    for name in MODELS:
        if assets.does_asset_exist(f"{DEST}/{name}"):
            continue
        fbx = os.path.join(src_dir, name + ".fbx")
        if not os.path.isfile(fbx):
            unreal.log_warning(f"[Basketball3K] missing {fbx}")
            continue
        task = unreal.AssetImportTask()
        task.filename = fbx
        task.destination_path = DEST
        task.destination_name = name
        task.automated = True
        task.replace_existing = True
        task.save = True
        tasks.append((name, task))

    if not tasks:
        return
    unreal.AssetToolsHelpers.get_asset_tools().import_asset_tasks([t for _, t in tasks])

    # Interchange may name the mesh after the object instead of the file -> rename to the expected path
    for name, task in tasks:
        target = f"{DEST}/{name}"
        if assets.does_asset_exist(target):
            unreal.log(f"[Basketball3K] imported {target}")
            continue
        for path in task.imported_object_paths:
            obj = unreal.load_asset(path)
            if isinstance(obj, unreal.StaticMesh):
                pkg = path.split(".")[0]
                if assets.rename_asset(pkg, target):
                    assets.save_asset(target)
                    unreal.log(f"[Basketball3K] imported {pkg} -> {target}")
                break
        else:
            unreal.log_warning(f"[Basketball3K] could not import {name}, using primitive fallback")


def _on_tick(_dt):
    global _handle
    unreal.unregister_slate_post_tick_callback(_handle)
    try:
        _import_missing()
    except Exception as e:  # never block the editor
        unreal.log_warning(f"[Basketball3K] model import failed: {e}")


# Also runs in -game, where there is no editor to import with: skip there
if unreal.get_editor_subsystem(unreal.EditorAssetSubsystem) is not None:
    _handle = unreal.register_slate_post_tick_callback(_on_tick)
