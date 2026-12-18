"""
Imports the basketball mocap pack (UE5 Manny skeleton FBX) onto SK_Mannequin.

Run from the command line (editor closed):
  UnrealEditor-Cmd.exe "<repo>\\Basketball3K.uproject" -run=pythonscript -script="<repo>\\Tools\\unreal\\import_mocap.py"
Source folder: env MOCAP_DIR, else <repo>/../mocap/Mocap_Pack_09_Basketball/mocap/UE5
Result: /Game/Mocap/Basketball/MC_<ClipName>  (e.g. 01_Stationary_Dribble_ue5.fbx -> MC_Stationary_Dribble)
Third-party assets: Content/Mocap is git-ignored, every developer imports locally.
"""
import os
import re

import unreal

SKELETON = "/Game/Characters/Mannequins/Meshes/SK_Mannequin"
DEST = "/Game/Mocap/Basketball"


def clip_name(fbx):
    base = os.path.splitext(os.path.basename(fbx))[0]
    base = re.sub(r"_ue5$", "", base, flags=re.I)
    base = re.sub(r"^\d+_", "", base)
    return "MC_" + base


def main():
    project = unreal.Paths.convert_relative_path_to_full(unreal.Paths.project_dir())
    src = os.environ.get("MOCAP_DIR") or os.path.normpath(
        os.path.join(project, "..", "mocap", "Mocap_Pack_09_Basketball", "mocap", "UE5"))
    if not os.path.isdir(src):
        unreal.log_error(f"[Basketball3K] mocap folder not found: {src}")
        return

    skeleton = unreal.load_asset(SKELETON)
    if not skeleton:
        unreal.log_error(f"[Basketball3K] skeleton not found: {SKELETON} (copy the Mannequins content first)")
        return

    # Legacy FBX importer: honours FbxImportUI (target skeleton, animation only)
    unreal.SystemLibrary.execute_console_command(None, "Interchange.FeatureFlags.Import.FBX false")

    assets = unreal.get_editor_subsystem(unreal.EditorAssetSubsystem)
    tasks = []
    for f in sorted(os.listdir(src)):
        if not f.lower().endswith(".fbx"):
            continue
        name = clip_name(f)
        if assets.does_asset_exist(f"{DEST}/{name}"):
            continue
        ui = unreal.FbxImportUI()
        ui.import_mesh = False
        ui.automated_import_should_detect_type = False  # otherwise FBX with a skeleton imports as SkeletalMesh
        ui.import_animations = True
        ui.import_materials = False
        ui.import_textures = False
        ui.import_as_skeletal = True
        ui.mesh_type_to_import = unreal.FBXImportType.FBXIT_ANIMATION
        ui.skeleton = skeleton
        ui.anim_sequence_import_data.set_editor_property("import_bone_tracks", True)
        ui.anim_sequence_import_data.set_editor_property("remove_redundant_keys", False)
        ui.anim_sequence_import_data.set_editor_property(
            "animation_length", unreal.FBXAnimationLengthImportType.FBXALIT_EXPORTED_TIME)

        task = unreal.AssetImportTask()
        task.filename = os.path.join(src, f)
        task.destination_path = DEST
        task.destination_name = name
        task.automated = True
        task.replace_existing = True
        task.save = True
        task.options = ui
        tasks.append((name, task))

    if tasks:
        unreal.AssetToolsHelpers.get_asset_tools().import_asset_tasks([t for _, t in tasks])

    for f in sorted(os.listdir(src)):
        if not f.lower().endswith(".fbx"):
            continue
        name = clip_name(f)
        path = f"{DEST}/{name}"
        anim = unreal.load_asset(path)
        if isinstance(anim, unreal.AnimSequence):
            length = unreal.AnimationLibrary.get_sequence_length(anim)
            unreal.log(f"[Basketball3K] mocap {path} length={length:.2f}s")
        else:
            unreal.log_warning(f"[Basketball3K] mocap import failed: {name}")


main()
