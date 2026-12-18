"""
Retargets third-party mocap onto the UE5 mannequin. The skeleton comes from one FBX with a skinned mesh
(--mesh-fbx, default the first file); the clips may be bones-only FBX on the same skeleton.

Run from the command line (editor closed or open, it does not matter):
  UnrealEditor-Cmd.exe "<repo>\\Basketball3K.uproject" -run=pythonscript -unattended -nosplash -nullrhi
      -script="<repo>\\Tools\\unreal\\retarget_mocap.py --src G:/basketball3k27/mocap/cmu_ue --name CMU --prefix CMU_"

Arguments (or env vars MOCAP_SRC / MOCAP_NAME / MOCAP_PREFIX / MOCAP_DEST / MOCAP_MESH_FBX):
  --src       folder with the source FBX files
  --name      name of the source skeleton set (asset folder / IK rig names), e.g. CMU, Mixamo, Rokoko
  --prefix    prefix of the retargeted clips (default <name>_)
  --dest      output folder (default /Game/Mocap/<name>)
  --mesh-fbx  FBX that carries the skinned mesh (default: the first FBX in --src).
              Mixamo: export the character once "With Skin" and pass that file here, clips "Without Skin".

Pipeline:
  1. Legacy FBX import of the mesh -> SkeletalMesh + Skeleton in /Game/Mocap/_Source/<name>/
  2. Every FBX in --src imported as animation onto that skeleton (same folder)
  3. IK Rigs for the source mesh and for SKM_Manny_Simple, IK Retargeter between them
     (IKRetargetBatchOperation.auto_generate_retarget_assets, falls back to IKRigController /
     IKRetargeterController auto setup)
  4. IKRetargetBatchOperation.duplicate_and_retarget -> <dest>/<prefix><clip>
Third-party assets: Content/Mocap is git-ignored, every developer imports locally.
"""
import argparse
import os
import re
import sys

import unreal

TARGET_MESH = "/Game/Characters/Mannequins/Meshes/SKM_Manny_Simple"
SOURCE_ROOT = "/Game/Mocap/_Source"
RETARGET_ROOT = "/Game/Mocap/_Retarget"


# Chain definitions for source skeletons UE's templates only partly recognise. Applied on top of the
# auto-generated IK rig when the source skeleton has all the listed bones.
# chain name (must match the target rig's chain) -> (start bone, end bone, IK goal or None)
KNOWN_CHAIN_FIXES = {
    # CMU mocap database (DAZ/Poser naming). UE picks its "Daz_3d" template, which leaves out the spine and
    # neck and starts the legs at the shin and the arms at the hand.
    "CMU": {
        "Spine": ("abdomen", "chest", None),
        "Neck": ("neck", "neck", None),
        "Head": ("head", "head", None),
        "LeftClavicle": ("lCollar", "lCollar", None),
        "RightClavicle": ("rCollar", "rCollar", None),
        "LeftArm": ("lShldr", "lHand", "LeftHandIK"),
        "RightArm": ("rShldr", "rHand", "RightHandIK"),
        "LeftLeg": ("lThigh", "lFoot", "LeftFootIK"),
        "RightLeg": ("rThigh", "rFoot", "RightFootIK"),
    },
}


def log(msg):
    unreal.log(f"[Basketball3K] {msg}")


def warn(msg):
    unreal.log_warning(f"[Basketball3K] {msg}")


def parse_args():
    p = argparse.ArgumentParser()
    p.add_argument("--src", default=os.environ.get("MOCAP_SRC"))
    p.add_argument("--name", default=os.environ.get("MOCAP_NAME"))
    p.add_argument("--prefix", default=os.environ.get("MOCAP_PREFIX"))
    p.add_argument("--dest", default=os.environ.get("MOCAP_DEST"))
    p.add_argument("--mesh-fbx", default=os.environ.get("MOCAP_MESH_FBX"))
    args, _ = p.parse_known_args(sys.argv[1:])
    if not args.src or not args.name:
        raise SystemExit("retarget_mocap.py needs --src and --name")
    args.prefix = args.prefix if args.prefix is not None else args.name + "_"
    args.dest = args.dest or f"/Game/Mocap/{args.name}"
    return args


def clip_name(fbx):
    # "06_12.fbx" -> "06_12", "Jump Shot.fbx" -> "Jump_Shot"
    return re.sub(r"[^A-Za-z0-9_]", "_", os.path.splitext(os.path.basename(fbx))[0])


def fbx_options(skeleton=None):
    ui = unreal.FbxImportUI()
    # Automated imports detect the type from the file (it has a mesh -> SkeletalMesh) unless told not to
    ui.automated_import_should_detect_type = False
    ui.import_as_skeletal = True
    ui.import_materials = False
    ui.import_textures = False
    if skeleton:
        ui.import_mesh = False
        ui.import_animations = True
        ui.mesh_type_to_import = unreal.FBXImportType.FBXIT_ANIMATION
        ui.skeleton = skeleton
        ui.anim_sequence_import_data.set_editor_property("import_bone_tracks", True)
        ui.anim_sequence_import_data.set_editor_property("remove_redundant_keys", False)
        # Raw mocap often ends between frames (e.g. 3.992 s at 30 fps), which the importer rejects otherwise
        ui.anim_sequence_import_data.set_editor_property("snap_to_closest_frame_boundary", True)
        ui.anim_sequence_import_data.set_editor_property(
            "animation_length", unreal.FBXAnimationLengthImportType.FBXALIT_EXPORTED_TIME)
    else:
        ui.import_mesh = True
        ui.import_animations = False
        ui.mesh_type_to_import = unreal.FBXImportType.FBXIT_SKELETAL_MESH
        ui.skeletal_mesh_import_data.set_editor_property("import_morph_targets", False)
    return ui


def import_fbx(path, dest, name, options):
    task = unreal.AssetImportTask()
    task.filename = path
    task.destination_path = dest
    task.destination_name = name
    task.automated = True
    task.replace_existing = True
    task.save = True
    task.options = options
    unreal.AssetToolsHelpers.get_asset_tools().import_asset_tasks([task])
    return [unreal.load_asset(p) for p in task.imported_object_paths]


def delete_generated(paths):
    # Generated assets are rebuilt every run; delete the retargeter before the rigs it references
    for path in paths:
        if unreal.EditorAssetLibrary.does_asset_exist(path) and not unreal.EditorAssetLibrary.delete_asset(path):
            raise RuntimeError(f"could not delete old {path}")
        # In a commandlet the force-delete can leave the .uasset on disk; it is our own generated file
        rel = path[len("/Game/"):] + ".uasset"
        disk = os.path.join(unreal.Paths.convert_relative_path_to_full(unreal.Paths.project_content_dir()), rel)
        if os.path.exists(disk):
            os.remove(disk)
    # Deleted objects stay in memory until GC and block creating a new asset with the same name
    unreal.SystemLibrary.collect_garbage()


def create_asset(name, folder, cls, factory):
    asset = unreal.AssetToolsHelpers.get_asset_tools().create_asset(name, folder, cls, factory)
    if not asset:
        raise RuntimeError(f"could not create {folder}/{name}")
    return asset


def setup_rig(rig, mesh):
    c = unreal.IKRigController.get_controller(rig)
    c.set_skeletal_mesh(mesh)
    c.apply_auto_generated_retarget_definition()
    c.apply_auto_fbik()
    chains = [str(ch.chain_name) for ch in c.get_retarget_chains()]
    log(f"IK rig {rig.get_name()}: root={c.get_retarget_root()} chains={chains}")
    return chains


def setup_retargeter(rtg, src_rig, dst_rig, src_mesh, dst_mesh):
    S, T = unreal.RetargetSourceOrTarget.SOURCE, unreal.RetargetSourceOrTarget.TARGET
    c = unreal.IKRetargeterController.get_controller(rtg)
    c.set_ik_rig(S, src_rig)
    c.set_ik_rig(T, dst_rig)
    c.set_preview_mesh(S, src_mesh)
    c.set_preview_mesh(T, dst_mesh)
    if c.get_num_retarget_ops() == 0:
        c.add_default_ops()
    c.assign_ik_rig_to_all_ops(S, src_rig)
    c.assign_ik_rig_to_all_ops(T, dst_rig)
    c.auto_map_chains(unreal.AutoMapChainType.FUZZY, True)
    # Match Manny's retarget pose to the source's rest pose (T-pose vs A-pose arms etc.)
    c.auto_align_all_bones(T)
    for i in range(c.get_num_retarget_ops()):
        c.run_op_initial_setup(i)
    log(f"retargeter chain map: {dict(c.get_chain_map())}")


def skeleton_bones(mesh):
    names = set()
    i = 0
    while True:
        n = mesh.skeleton.get_bone_name(i) if hasattr(mesh.skeleton, "get_bone_name") else None
        if not n or str(n) == "None":
            break
        names.add(str(n))
        i += 1
    if not names:  # fall back to the reference pose of the mesh
        ref = unreal.AnimPoseExtensions.get_reference_pose(mesh.skeleton)
        names = {str(n) for n in unreal.AnimPoseExtensions.get_bone_names(ref)}
    return names


def apply_chain_fixes(src_rig, src_mesh):
    bones = skeleton_bones(src_mesh)
    for label, chains in KNOWN_CHAIN_FIXES.items():
        needed = {b for s, e, _ in chains.values() for b in (s, e)}
        if not needed <= bones:
            continue
        c = unreal.IKRigController.get_controller(src_rig)
        existing = {str(ch.chain_name) for ch in c.get_retarget_chains()}
        for name, (start, end, goal) in chains.items():
            if name in existing:
                c.set_retarget_chain_start_bone(name, start)
                c.set_retarget_chain_end_bone(name, end)
                if goal:
                    c.set_retarget_chain_goal(name, goal)
            else:
                c.add_retarget_chain(name, start, end, goal or "None")
        log(f"applied {label} chain fixes: " + ", ".join(
            f"{ch.chain_name}={c.get_retarget_chain_start_bone(ch.chain_name)}->{c.get_retarget_chain_end_bone(ch.chain_name)}"
            for ch in c.get_retarget_chains()))
        return True
    return False


def remap_retargeter(rtg):
    T = unreal.RetargetSourceOrTarget.TARGET
    c = unreal.IKRetargeterController.get_controller(rtg)
    # Exact names only: fuzzy matching pairs e.g. Manny's foot (ball) chain with a finger chain when the
    # source has no toe bone. Unmatched target chains keep Manny's retarget pose.
    c.auto_map_chains(unreal.AutoMapChainType.EXACT, True)
    c.auto_align_all_bones(T)
    for i in range(c.get_num_retarget_ops()):
        c.run_op_initial_setup(i)
    # auto_map_chains keeps earlier (template / fuzzy) pairs where it finds no exact match, and the ops'
    # initial setup fuzzy-maps again, so clear mismatched pairs last
    for op in c.get_ops_with_chain_maps():
        for tgt, src in c.get_chain_map(op_name=op).items():
            if str(src) not in ("None", str(tgt)):
                c.set_source_chain("None", tgt, op_name=op)


def mesh_height(mesh):
    bounds = mesh.get_bounds()
    return 2.0 * bounds.box_extent.z


def main():
    args = parse_args()
    if not os.path.isdir(args.src):
        unreal.log_error(f"[Basketball3K] source folder not found: {args.src}")
        return
    fbx_files = sorted(os.path.join(args.src, f) for f in os.listdir(args.src) if f.lower().endswith(".fbx"))
    if not fbx_files:
        unreal.log_error(f"[Basketball3K] no FBX in {args.src}")
        return
    mesh_fbx = args.mesh_fbx or fbx_files[0]

    # Legacy FBX importer: honours FbxImportUI (target skeleton, animation only)
    unreal.SystemLibrary.execute_console_command(None, "Interchange.FeatureFlags.Import.FBX false")

    src_folder = f"{SOURCE_ROOT}/{args.name}"

    # 1. Source mesh + skeleton
    src_mesh = next((o for o in import_fbx(mesh_fbx, src_folder, f"SK_{args.name}", fbx_options())
                     if isinstance(o, unreal.SkeletalMesh)), None)
    if not src_mesh:
        unreal.log_error(f"[Basketball3K] {mesh_fbx} gave no skeletal mesh (bones-only FBX? add a mesh first)")
        return
    skeleton = src_mesh.skeleton
    # task.save only saves the imported mesh; the skeleton (and physics asset) packages need saving too
    unreal.EditorAssetLibrary.save_directory(src_folder, only_if_is_dirty=False, recursive=True)
    log(f"source mesh {src_mesh.get_path_name()} height={mesh_height(src_mesh):.0f}cm skeleton={skeleton.get_path_name()}")

    # 2. Clips onto the source skeleton
    anims = []
    for f in fbx_files:
        if args.mesh_fbx and os.path.normcase(f) == os.path.normcase(args.mesh_fbx):
            continue  # the "With Skin" character file is not a clip
        name = clip_name(f)
        got = [o for o in import_fbx(f, src_folder, name, fbx_options(skeleton)) if isinstance(o, unreal.AnimSequence)]
        if got:
            anims.extend(got)
        else:
            warn(f"no animation imported from {f}")
    log(f"imported {len(anims)} source clips")
    if not anims:
        return

    # 3. IK rigs + retargeter
    dst_mesh = unreal.load_asset(TARGET_MESH)
    if not dst_mesh:
        unreal.log_error(f"[Basketball3K] target mesh not found: {TARGET_MESH} (copy the Mannequins content first)")
        return
    rtg_name, src_rig_name, dst_rig_name = f"RTG_{args.name}_To_Manny", f"IK_{args.name}", f"IK_Manny_For_{args.name}"
    delete_generated([f"{RETARGET_ROOT}/{n}" for n in (rtg_name, src_rig_name, dst_rig_name)])
    src_rig = create_asset(src_rig_name, RETARGET_ROOT, unreal.IKRigDefinition, unreal.IKRigDefinitionFactory())
    dst_rig = create_asset(dst_rig_name, RETARGET_ROOT, unreal.IKRigDefinition, unreal.IKRigDefinitionFactory())
    rtg = create_asset(rtg_name, RETARGET_ROOT, unreal.IKRetargeter, unreal.IKRetargetFactory())

    auto_ok = False
    try:
        result = unreal.IKRetargetBatchOperation.auto_generate_retarget_assets(src_mesh, dst_mesh, src_rig, dst_rig, rtg)
        log(f"auto_generate_retarget_assets: {result}")
        auto_ok = len(unreal.IKRigController.get_controller(src_rig).get_retarget_chains()) > 0 \
            and len(unreal.IKRigController.get_controller(dst_rig).get_retarget_chains()) > 0
    except Exception as e:  # API differences between engine versions: fall back to the manual setup
        warn(f"auto_generate_retarget_assets failed ({e}), using manual setup")
    if auto_ok:
        # Template-based setup maps chains and aligns the retarget pose; only patch known template gaps
        if apply_chain_fixes(src_rig, src_mesh):
            remap_retargeter(rtg)
    else:
        setup_rig(src_rig, src_mesh)
        setup_rig(dst_rig, dst_mesh)
        apply_chain_fixes(src_rig, src_mesh)
        setup_retargeter(rtg, src_rig, dst_rig, src_mesh, dst_mesh)
    chain_map = {str(k): str(v) for k, v in unreal.IKRetargeterController.get_controller(rtg).get_chain_map().items()}
    unmapped = sorted(k for k, v in chain_map.items() if v == "None")
    log(f"retargeter chain map: {chain_map}")
    if unmapped:
        warn(f"target chains without a source chain (keep Manny's retarget pose): {unmapped}")
    for a in (src_rig, dst_rig, rtg):
        unreal.EditorAssetLibrary.save_loaded_asset(a)

    # 4. Batch retarget onto Manny
    anim_data = [unreal.EditorAssetLibrary.find_asset_data(a.get_path_name()) for a in anims]
    out = unreal.IKRetargetBatchOperation.duplicate_and_retarget(
        anim_data, src_mesh, dst_mesh, rtg, prefix=args.prefix, target_path=args.dest,
        include_referenced_assets=False, overwrite_existing_files=True)
    for folder in (src_folder, RETARGET_ROOT, args.dest):
        unreal.EditorAssetLibrary.save_directory(folder, only_if_is_dirty=False, recursive=True)

    for a in out:
        anim = a.get_asset()
        if isinstance(anim, unreal.AnimSequence):
            tracks = len(unreal.AnimationLibrary.get_animation_track_names(anim))
            log(f"retargeted {anim.get_path_name()} length={anim.get_play_length():.2f}s "
                f"frames={unreal.AnimationLibrary.get_num_frames(anim)} tracks={tracks} skeleton={anim.get_editor_property('skeleton').get_name()}")
    log(f"done: {len(out)} assets in {args.dest}")


main()
