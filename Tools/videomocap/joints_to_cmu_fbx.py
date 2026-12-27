"""
Step 3 of video -> mocap: drives the CMU mocap skeleton with the 3D joints of lift3d.py and writes a bones-only
FBX, the same kind of file as the CMU clips. From there the usual pipeline takes over:
Tools/blender/cmu_add_dummy_mesh.py, then Tools/unreal/retarget_mocap.py (the CMU chain fixes apply because the
bone names are the CMU ones).

  blender -b --factory-startup -P Tools/videomocap/joints_to_cmu_fbx.py -- <joints.npz> <template_cmu.fbx> <out.fbx>
      [--start S] [--end S]

How: one empty per joint, keyed every frame; bones point at them with Damped Track (direction only, the bone
lengths stay the CMU ones), the pelvis and chest also get a Locked Track to the left hip / shoulder for their
twist. Then the pose is baked and the constraints removed. The feet have no data in COCO keypoints: they aim at a
point ahead of the ankle on the floor, along the body's facing.
"""
import sys

import bpy
import numpy as np
from mathutils import Vector

J = dict(pelvis=0, r_hip=1, r_knee=2, r_ankle=3, l_hip=4, l_knee=5, l_ankle=6, spine=7, thorax=8, neck=9, head=10,
         l_shoulder=11, l_elbow=12, l_wrist=13, r_shoulder=14, r_elbow=15, r_wrist=16)

# CMU bone -> joint it points at. H36M joint 9 sits at the nose, in front of the neck: aiming the neck there bends
# it forward ~50 degrees (chin on the chest), aiming it at the top of the head tips the face up. The neck aims
# between the two (head_mid, made below).
AIM = {
    "hip": "spine", "abdomen": "thorax", "chest": "thorax", "neck": "head_mid", "head": "head",
    "lCollar": "l_shoulder", "lShldr": "l_elbow", "lForeArm": "l_wrist",
    "rCollar": "r_shoulder", "rShldr": "r_elbow", "rForeArm": "r_wrist",
    "lThigh": "l_knee", "lShin": "l_ankle", "lFoot": "l_toe",
    "rThigh": "r_knee", "rShin": "r_ankle", "rFoot": "r_toe",
}
# bone -> joint towards the body's left, for the twist around the bone
TWIST = {"hip": "l_hip", "chest": "l_shoulder"}


def log(msg):
    print(f"[joints_to_cmu_fbx] {msg}", flush=True)


def parse_args():
    argv = sys.argv[sys.argv.index("--") + 1:]
    opts = {}
    for k in ("--start", "--end"):
        if k in argv:
            i = argv.index(k)
            opts[k[2:]] = float(argv[i + 1])
            del argv[i:i + 2]
    return argv[0], argv[1], argv[2], opts


def axis_towards(bone, direction):
    """Constraint track axis (X/Z, +/-) of the bone's rest frame that points most along direction."""
    m = bone.matrix_local.to_3x3()
    best = None
    for name, col, sign in (("TRACK_X", 0, 1), ("TRACK_NEGATIVE_X", 0, -1), ("TRACK_Z", 2, 1), ("TRACK_NEGATIVE_Z", 2, -1)):
        d = sign * m.col[col].normalized().dot(direction)
        if best is None or d > best[0]:
            best = (d, name)
    return best[1]


def main():
    joints_path, template, out, opts = parse_args()
    d = np.load(joints_path)
    joints, fps = d["joints"].astype(np.float64), float(d["fps"])
    f0 = int(round(opts.get("start", 0.0) * fps))
    f1 = int(round(opts["end"] * fps)) if "end" in opts else len(joints)
    joints = joints[f0:f1]
    n = len(joints)

    bpy.ops.wm.read_factory_settings(use_empty=True)
    bpy.ops.import_scene.fbx(filepath=template)
    scene = bpy.context.scene
    arm = next(o for o in scene.objects if o.type == "ARMATURE")
    for o in list(scene.objects):
        if o is not arm:
            bpy.data.objects.remove(o)
    arm.animation_data_clear()
    for pb in arm.pose.bones:
        pb.matrix_basis.identity()
    bones = arm.data.bones

    # Data: x = right, y = forward, z = up, metres, pelvis at the origin. The CMU rest pose faces -Y with its left
    # hand on +X: turn 180 degrees about Z, scale to the CMU leg length, put the pelvis on the rest hip.
    data = np.stack([-joints[..., 0], -joints[..., 1], joints[..., 2]], -1)
    leg_data = np.mean(np.linalg.norm(data[:, 4] - data[:, 5], axis=1) + np.linalg.norm(data[:, 5] - data[:, 6], axis=1))
    leg_cmu = (bones["lThigh"].tail_local - bones["lThigh"].head_local).length + \
              (bones["lShin"].tail_local - bones["lShin"].head_local).length
    s = leg_cmu / leg_data
    hip_rest = bones["hip"].head_local
    ankle_rest_z = (bones["lShin"].tail_local.z + bones["rShin"].tail_local.z) / 2
    pts = data * s
    pts[..., 0] += hip_rest.x
    pts[..., 1] += hip_rest.y
    pts[..., 2] += ankle_rest_z  # lift3d puts the lowest ankle at 0; the CMU ankle joint sits this high
    log(f"{n} frames @ {fps:g} fps, scale {s:.1f} units/m (leg {leg_data:.2f} m -> {leg_cmu:.1f} units)")

    # toe targets: ahead of each ankle along the facing (perpendicular to the hips, horizontal), on the floor
    hips = pts[:, J["l_hip"]] - pts[:, J["r_hip"]]
    fwd = np.stack([hips[:, 1], -hips[:, 0], np.zeros(n)], -1)  # left x up = forward
    fwd /= np.linalg.norm(fwd, axis=1, keepdims=True)
    foot_len = (bones["lFoot"].tail_local - bones["lFoot"].head_local).length
    targets = {name: pts[:, i] for name, i in J.items()}
    for side in ("l", "r"):
        toe = targets[f"{side}_ankle"] + fwd * foot_len
        toe[:, 2] = np.minimum(toe[:, 2], targets[f"{side}_ankle"][:, 2] - 0.3 * foot_len)
        targets[f"{side}_toe"] = toe
    targets["head_mid"] = (targets["neck"] + targets["head"]) / 2

    scene.frame_start, scene.frame_end = 1, n + 1  # frame 1 = rest pose, see below
    scene.render.fps, scene.render.fps_base = int(round(fps)), 1.0
    empties = {}
    for name, track in targets.items():
        e = bpy.data.objects.new(f"J_{name}", None)
        scene.collection.objects.link(e)
        for f in range(n):
            e.location = arm.matrix_world @ Vector(track[f])
            e.keyframe_insert("location", frame=f + 2)
        empties[name] = e

    bpy.context.view_layer.objects.active = arm
    bpy.ops.object.mode_set(mode="POSE")
    left = Vector((1, 0, 0))
    hip_pb = arm.pose.bones["hip"]
    c = hip_pb.constraints.new("COPY_LOCATION")
    c.target = empties["pelvis"]
    for bone, joint in AIM.items():
        pb = arm.pose.bones[bone]
        c = pb.constraints.new("DAMPED_TRACK")
        c.target, c.track_axis = empties[joint], "TRACK_Y"
        if bone in TWIST:
            c = pb.constraints.new("LOCKED_TRACK")
            c.target, c.lock_axis = empties[TWIST[bone]], "LOCK_Y"
            c.track_axis = axis_towards(bones[bone], left)

    bpy.ops.pose.select_all(action="SELECT")
    bpy.ops.nla.bake(frame_start=2, frame_end=n + 1, only_selected=False, visual_keying=True, clear_constraints=True,
                     use_current_action=False, bake_types={"POSE"})
    # Frame 1 = rest pose, like the CMU files (cmu_add_dummy_mesh drops it again). Needed because a bones-only FBX has
    # no bind pose: the importer takes the bones' transforms at the exported frame as the rest pose.
    for pb in arm.pose.bones:
        pb.matrix_basis.identity()
        for path in ("location", "rotation_quaternion", "rotation_euler", "scale"):
            pb.keyframe_insert(path, frame=1)
    bpy.ops.object.mode_set(mode="OBJECT")
    for e in empties.values():
        bpy.data.objects.remove(e)

    # a few checks in the baked pose
    for f in (1, n // 2, n):
        scene.frame_set(f + 1)
        err = []
        for bone, joint in (("lForeArm", "l_wrist"), ("rForeArm", "r_wrist"), ("lShin", "l_ankle"), ("rShin", "r_ankle")):
            tip = arm.matrix_world @ arm.pose.bones[bone].tail
            err.append(f"{bone} {(tip - Vector(targets[joint][f - 1])).length:.1f}")
        log(f"frame {f}: distance bone tip -> joint (bone lengths differ, a few units is normal): " + ", ".join(err))

    scene.frame_set(1)
    bpy.ops.object.select_all(action="DESELECT")
    arm.select_set(True)
    bpy.ops.export_scene.fbx(filepath=out, use_selection=True, object_types={"ARMATURE"}, add_leaf_bones=False,
                             bake_anim=True, bake_anim_use_all_bones=True, bake_anim_use_nla_strips=False,
                             bake_anim_use_all_actions=False, bake_anim_force_startend_keying=True,
                             bake_anim_simplify_factor=0.0)
    log(f"wrote {out}")


main()
