"""
Makes bones-only mocap FBX (CMU database conversions) importable in Unreal: Unreal's FBX importers refuse
a skeleton without a skinned mesh. For every FBX in <in_dir> this adds a thin box per bone, each box
skinned 100% to its bone (a stick figure, also gives UE's retarget auto-align skinning data to use),
and writes armature + mesh + baked animation to <out_dir>. The source files are not modified.

  blender -b --factory-startup -P Tools/blender/cmu_add_dummy_mesh.py -- <in_dir> <out_dir>

Units: the CMU FBX files store centimetre values but declare metres (a ~160 m person in Blender's
eyes). The script measures the rest-pose height and sets the scene unit scale so the export comes out
in centimetres; pass --unit-scale to override (unit length in metres, e.g. 0.01).
"""
import os
import sys

import bmesh
import bpy
from mathutils import Vector


def log(msg):
    print(f"[cmu_add_dummy_mesh] {msg}", flush=True)


def parse_args():
    argv = sys.argv[sys.argv.index("--") + 1:] if "--" in sys.argv else []
    unit_scale = None
    if "--unit-scale" in argv:
        i = argv.index("--unit-scale")
        unit_scale = float(argv[i + 1])
        del argv[i:i + 2]
    if len(argv) < 2:
        raise SystemExit("usage: blender -b --factory-startup -P cmu_add_dummy_mesh.py -- <in_dir> <out_dir> [--unit-scale m]")
    return argv[0], argv[1], unit_scale


def rest_height(arm):
    zs = [(arm.matrix_world @ b.head_local).z for b in arm.data.bones] + \
         [(arm.matrix_world @ b.tail_local).z for b in arm.data.bones]
    return max(zs) - min(zs)


def is_rest_pose(arm, frame):
    """True when (almost) every bone has no rotation away from the rest pose at this frame."""
    bpy.context.scene.frame_set(frame)
    bones = arm.pose.bones
    still = sum(1 for pb in bones if pb.matrix_basis.to_quaternion().angle < 1e-3)
    return still >= 0.95 * len(bones)


def build_stick_mesh(arm):
    """One box per bone along head->tail, weighted fully to that bone."""
    mesh = bpy.data.meshes.new("StickFigure")
    obj = bpy.data.objects.new("StickFigure", mesh)
    bpy.context.scene.collection.objects.link(obj)
    bm = bmesh.new()
    groups = []
    for bone in arm.data.bones:
        head, tail = bone.head_local, bone.tail_local
        length = (tail - head).length
        if length < 1e-6:
            continue
        axis = (tail - head) / length
        # two directions perpendicular to the bone
        ref = Vector((0, 0, 1)) if abs(axis.z) < 0.9 else Vector((1, 0, 0))
        side = axis.cross(ref).normalized()
        up = axis.cross(side).normalized()
        w = max(min(length * 0.15, 4.0), 0.5)  # source units (cm values)
        verts = []
        for end in (head, tail):
            for sx, sy in ((-1, -1), (1, -1), (1, 1), (-1, 1)):
                verts.append(bm.verts.new(end + side * (sx * w) + up * (sy * w)))
        faces = ((0, 1, 2, 3), (7, 6, 5, 4), (0, 4, 5, 1), (1, 5, 6, 2), (2, 6, 7, 3), (3, 7, 4, 0))
        for f in faces:
            bm.faces.new([verts[i] for i in f])
        groups.append((bone.name, [v for v in verts]))
    bm.verts.index_update()
    index_groups = [(name, [v.index for v in vs]) for name, vs in groups]
    bm.to_mesh(mesh)
    bm.free()
    for name, idx in index_groups:
        vg = obj.vertex_groups.new(name=name)
        vg.add(idx, 1.0, "REPLACE")
    # mesh is built in armature rest space
    obj.matrix_world = arm.matrix_world.copy()
    obj.parent = arm
    obj.matrix_parent_inverse = arm.matrix_world.inverted()
    mod = obj.modifiers.new("Armature", "ARMATURE")
    mod.object = arm
    return obj


def convert(src, dst, unit_scale):
    bpy.ops.wm.read_factory_settings(use_empty=True)
    bpy.ops.import_scene.fbx(filepath=src)
    scene = bpy.context.scene
    arms = [o for o in scene.objects if o.type == "ARMATURE"]
    if len(arms) != 1:
        raise RuntimeError(f"{src}: expected one armature, found {len(arms)}")
    arm = arms[0]
    # Unreal drops a root node called "Armature" instead of turning it into an extra bone
    arm.name = "Armature"
    arm.data.name = "Armature"

    action = arm.animation_data.action if arm.animation_data else None
    if not action:
        raise RuntimeError(f"{src}: no animation")
    start, end = (int(round(v)) for v in action.frame_range)
    # CMU conversions begin with the rest pose (T-pose) as frame 1: it flashes when a clip loops and
    # confuses the contact/release analysis in the game, so leave it out
    skipped = 0
    while start < end and skipped < 3 and is_rest_pose(arm, start):
        start += 1
        skipped += 1
    scene.frame_start, scene.frame_end = start, end

    height = rest_height(arm)
    scale = unit_scale
    if scale is None:
        # a person is 1-2.5 m tall: pick the power of ten that puts the rest pose in that range
        scale = 1.0
        while height * scale > 2.5:
            scale /= 10.0
        while height * scale < 1.0:
            scale *= 10.0
    scene.unit_settings.system = "METRIC"
    scene.unit_settings.scale_length = scale

    stick = build_stick_mesh(arm)

    bpy.ops.object.select_all(action="DESELECT")
    arm.select_set(True)
    stick.select_set(True)
    bpy.context.view_layer.objects.active = arm
    bpy.ops.export_scene.fbx(
        filepath=dst,
        use_selection=True,
        object_types={"ARMATURE", "MESH"},
        apply_unit_scale=True,
        apply_scale_options="FBX_SCALE_UNITS",
        add_leaf_bones=False,
        use_armature_deform_only=False,
        bake_anim=True,
        bake_anim_use_all_bones=True,
        bake_anim_use_nla_strips=False,
        bake_anim_use_all_actions=False,
        bake_anim_force_startend_keying=True,
        bake_anim_simplify_factor=0.0,
        use_mesh_modifiers=False,
        mesh_smooth_type="FACE",
    )
    fps = scene.render.fps / scene.render.fps_base
    log(f"{os.path.basename(src)} -> {dst}: {len(arm.data.bones)} bones, frames {start}-{end} @ {fps:g} fps "
        f"({skipped} rest-pose frame(s) dropped), "
        f"rest height {height:.1f} units x {scale:g} m = {height * scale:.2f} m")


def main():
    in_dir, out_dir, unit_scale = parse_args()
    os.makedirs(out_dir, exist_ok=True)
    files = sorted(f for f in os.listdir(in_dir) if f.lower().endswith(".fbx"))
    failed = []
    for f in files:
        try:
            convert(os.path.join(in_dir, f), os.path.join(out_dir, f), unit_scale)
        except Exception as e:
            failed.append(f)
            log(f"FAILED {f}: {e}")
    log(f"done: {len(files) - len(failed)}/{len(files)} converted" + (f", failed: {failed}" if failed else ""))


main()
