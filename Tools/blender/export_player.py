"""
Exports the sculpted player of the Blender scene as one skeletal mesh on the UE5 mannequin skeleton + baked textures.

  blender -b <copy of the scene>.blend -P Tools/blender/export_player.py -- <repo>/SourceArt/Player

The hands of the figure come from Epic's mannequin: the output is git-ignored, only this script is shared.
Import: Tools/unreal/import_gym.py
"""
import json
import os
import sys

import bpy
from mathutils import Matrix, Vector
from mathutils.bvhtree import BVHTree

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import scene_bake as sb  # noqa: E402

OUT = os.path.abspath(sys.argv[sys.argv.index("--") + 1])
os.makedirs(OUT, exist_ok=True)

MARKER_RATIO = 0.12  # the reflective dots are 1280 triangles each in the scene


def main():
    sb.setup_cycles()
    body = next(o for o in sorted(bpy.data.objects, key=lambda o: o.name) if o.name.endswith("_body") and o.parent)
    arm = body.parent
    body.data = body.data.copy()
    arm.data = arm.data.copy()
    for m in list(body.modifiers):
        body.modifiers.remove(m)
    for b in arm.pose.bones:
        b.matrix_basis = Matrix()

    marker = next(i for i, s in enumerate(body.material_slots) if s.material.name.startswith("Marker"))
    g = body.vertex_groups.new(name="_markers")
    g.add(sorted({v for p in body.data.polygons if p.material_index == marker for v in p.vertices}), 1.0, "REPLACE")
    dec = body.modifiers.new("d", "DECIMATE")
    dec.vertex_group = g.name
    share = sum(p.material_index == marker for p in body.data.polygons) / len(body.data.polygons)
    dec.ratio = 1.0 - share * (1.0 - MARKER_RATIO)
    sb.select_only(body)
    bpy.ops.object.modifier_apply(modifier=dec.name)
    body.vertex_groups.remove(body.vertex_groups["_markers"])

    bpy.ops.object.mode_set(mode="EDIT")
    bpy.ops.mesh.select_all(action="SELECT")
    bpy.ops.uv.smart_project(angle_limit=1.15, island_margin=0.001)
    bpy.ops.object.mode_set(mode="OBJECT")
    # Baked in place: the bump distances of the materials are in the scene's metres
    sb.bake(body, os.path.join(OUT, "T_Player_C.jpg"), 4096, "Base Color")
    sb.bake(body, os.path.join(OUT, "T_Player_R.jpg"), 2048, "Roughness", 90)
    sb.bake(body, os.path.join(OUT, "T_Player_N.jpg"), 4096, "Normal", 92)

    # Eye spots of the mask, relative to the head bone (the game puts the glowing eyes there)
    me = body.data
    bvh = BVHTree.FromPolygons([v.co for v in me.vertices], [tuple(p.vertices) for p in me.polygons])
    head = arm.data.bones["head"].head_local
    hit = bvh.ray_cast(Vector((3.2, -60, 169.3)), Vector((0, 1, 0)))[0]
    # Blender -Y (front) = +Y in the game
    info = {"eye_side": round(hit.x - head.x, 2), "eye_forward": round(head.y - hit.y, 2), "eye_up": round(hit.z - head.z, 2),
            "tris": sum(len(p.vertices) - 2 for p in me.polygons),
            "metallic": {s.material.name: round(sb.principled(s.material).inputs["Metallic"].default_value, 3) for s in body.material_slots}}

    # Data is in centimetres: export it 1:1. The armature object becomes the "root" bone of the mannequin.
    scene = bpy.context.scene
    scene.unit_settings.system = "METRIC"
    scene.unit_settings.scale_length = 0.01
    body.parent = None
    arm.matrix_world = Matrix()
    body.matrix_world = Matrix()
    body.parent = arm
    body.modifiers.new("Armature", "ARMATURE").object = arm
    other = bpy.data.objects.get("root")
    if other and other != arm:
        other.name = "root_other"
    arm.name = "root"
    body.name = me.name = "SKM_Player"
    sb.export_fbx([arm, body], os.path.join(OUT, "SKM_Player.fbx"), armature=True)
    with open(os.path.join(OUT, "player.json"), "w", newline="\n") as f:
        json.dump(info, f, indent=1)
    print("[export] player", info)


main()
