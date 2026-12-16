"""
Generates the prototype art in Blender (procedurally, no hand modelling):
  SM_RimNet.fbx     - rim (torus) + diamond-pattern net, origin = rim center
  SM_Basketball.fbx - ball with seams, origin = ball center

Run:  blender --background --python Tools/blender/make_models.py -- <output_dir>
  or: python make_models.py <output_dir>   (with the `bpy` pip module)
Units: meters in Blender; UE fits the meshes to real size anyway.
"""
import math
import os
import sys

import bpy  # must be imported before bmesh
import bmesh


def out_dir():
    args = sys.argv[sys.argv.index("--") + 1:] if "--" in sys.argv else sys.argv[1:]
    d = args[0] if args else os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "..", "SourceArt", "Models")
    os.makedirs(d, exist_ok=True)
    return os.path.abspath(d)


def reset():
    bpy.ops.wm.read_factory_settings(use_empty=True)


def material(name, rgb, roughness=0.6):
    m = bpy.data.materials.new(name)
    m.use_nodes = True
    bsdf = m.node_tree.nodes.get("Principled BSDF")
    bsdf.inputs["Base Color"].default_value = (*rgb, 1.0)
    bsdf.inputs["Roughness"].default_value = roughness
    m.diffuse_color = (*rgb, 1.0)
    return m


def tube(points, radius, mat, name, closed=False):
    """Polyline -> beveled curve -> mesh object."""
    cu = bpy.data.curves.new(name, "CURVE")
    cu.dimensions = "3D"
    cu.bevel_depth = radius
    cu.bevel_resolution = 2
    sp = cu.splines.new("POLY")
    sp.points.add(len(points) - 1)
    for p, co in zip(sp.points, points):
        p.co = (*co, 1.0)
    sp.use_cyclic_u = closed
    ob = bpy.data.objects.new(name, cu)
    bpy.context.collection.objects.link(ob)
    ob.data.materials.append(mat)
    bpy.context.view_layer.objects.active = ob
    ob.select_set(True)
    bpy.ops.object.convert(target="MESH")
    ob.select_set(False)
    return ob


def join(objs, name):
    bpy.ops.object.select_all(action="DESELECT")
    for o in objs:
        o.select_set(True)
    bpy.context.view_layer.objects.active = objs[0]
    bpy.ops.object.join()
    ob = bpy.context.view_layer.objects.active
    ob.name = name
    ob.data.name = name
    bpy.ops.object.shade_smooth()
    return ob


def export(ob, path):
    bpy.ops.object.select_all(action="DESELECT")
    ob.select_set(True)
    bpy.context.view_layer.objects.active = ob
    bpy.ops.export_scene.fbx(filepath=path, use_selection=True, object_types={"MESH"},
                             apply_scale_options="FBX_SCALE_UNITS", mesh_smooth_type="FACE",
                             bake_space_transform=True)


def make_rim_net(d):
    reset()
    rim_mat = material("M_Rim", (1.0, 0.25, 0.02), 0.35)
    net_mat = material("M_Net", (0.95, 0.95, 0.95), 0.9)

    R, tube_r = 0.2386, 0.010          # rim ring radius (inner 0.2286 + tube)
    parts = []
    ring = [(R * math.cos(a), R * math.sin(a), 0.0) for a in (2 * math.pi * i / 64 for i in range(64))]
    parts.append(tube(ring, tube_r, rim_mat, "Rim", closed=True))

    # 12 hooks; strands twist both ways and form diamonds, net narrows downwards
    hooks, rows, depth, bottom_r = 12, 6, 0.42, 0.15
    def net_point(angle, row):
        t = row / rows
        r = (R - 0.004) * (1 - t) + bottom_r * t
        return (r * math.cos(angle), r * math.sin(angle), -depth * t - 0.004 * math.sin(t * math.pi))
    step = 2 * math.pi / hooks
    for i in range(hooks):
        for sign in (1, -1):
            pts = [net_point(i * step + sign * row * step * 0.5, row) for row in range(rows + 1)]
            parts.append(tube(pts, 0.0035, net_mat, f"Strand{i}_{sign}"))
    bottom = [net_point(i * step * 0.5, rows) for i in range(hooks * 2)]
    parts.append(tube(bottom, 0.0035, net_mat, "NetBottom", closed=True))

    ob = join(parts, "SM_RimNet")
    export(ob, os.path.join(d, "SM_RimNet.fbx"))
    bpy.ops.wm.save_as_mainfile(filepath=os.path.join(d, "SM_RimNet.blend"))


def make_ball(d):
    reset()
    orange = material("M_BallLeather", (0.85, 0.28, 0.04), 0.75)
    black = material("M_BallSeam", (0.02, 0.02, 0.02), 0.6)
    r = 0.12

    me = bpy.data.meshes.new("Ball")
    bm = bmesh.new()
    bmesh.ops.create_uvsphere(bm, u_segments=48, v_segments=24, radius=r)
    bm.to_mesh(me)
    bm.free()
    ball = bpy.data.objects.new("Ball", me)
    bpy.context.collection.objects.link(ball)
    me.materials.append(orange)

    seams = []
    n = 96
    sr = r * 1.004
    # equator + two meridians
    seams.append(tube([(sr * math.cos(a), sr * math.sin(a), 0) for a in (2 * math.pi * i / n for i in range(n))], 0.0022, black, "S0", True))
    seams.append(tube([(sr * math.cos(a), 0, sr * math.sin(a)) for a in (2 * math.pi * i / n for i in range(n))], 0.0022, black, "S1", True))
    seams.append(tube([(0, sr * math.cos(a), sr * math.sin(a)) for a in (2 * math.pi * i / n for i in range(n))], 0.0022, black, "S2", True))
    # two curved side seams (the classic "basketball" look)
    for side in (1, -1):
        pts = []
        for i in range(n):
            a = 2 * math.pi * i / n
            x = side * 0.62
            v = (x, math.cos(a), math.sin(a))
            l = math.sqrt(sum(c * c for c in v))
            pts.append(tuple(sr * c / l for c in v))
        seams.append(tube(pts, 0.0022, black, f"Side{side}", True))

    ob = join([ball] + seams, "SM_Basketball")
    export(ob, os.path.join(d, "SM_Basketball.fbx"))
    bpy.ops.wm.save_as_mainfile(filepath=os.path.join(d, "SM_Basketball.blend"))


if __name__ == "__main__":
    d = out_dir()
    make_rim_net(d)
    make_ball(d)
    print("Models written to", d)
