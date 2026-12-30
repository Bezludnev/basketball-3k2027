"""
Exports the gym of the Blender scene (Gym_scene_v2.blend) for the game: FBX meshes + baked textures + material values.

  blender -b <copy of the scene>.blend -P Tools/blender/export_gym.py -- <repo>/SourceArt/Gym [SM_Gym_Rack ...]

With mesh names only those are exported again (the floor texture goes with SM_Gym_Floor).

Work on a copy or on the saved file: the scene is changed in memory, never saved.
Game space: floor top at Z = 0, origin under the rim centre, the court runs along +X (the rim of the scene is at (0, 11.6)).
Left out: figures, their balls and rings, the court lines (ABBCourt draws the ones the rules use), lights, cameras.
Import: Tools/unreal/import_gym.py
"""
import json
import math
import os
import random
import sys

import bmesh
import bpy
from mathutils import Matrix, Vector

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HERE)
import scene_bake as sb  # noqa: E402

ARGS = sys.argv[sys.argv.index("--") + 1:]
OUT, ONLY = os.path.abspath(ARGS[0]), ARGS[1:]
MODELS = os.path.join(HERE, "..", "..", "SourceArt", "Models")
os.makedirs(OUT, exist_ok=True)

RIM_Y = 11.6
TO_GAME = Matrix.Translation((RIM_Y, 0, 0)) @ Matrix.Rotation(math.radians(90), 4, "Z")

# One mesh per wall and system rather than one shell: Lumen needs simple separate meshes
GROUPS = {
    "SM_Gym_Floor": ["Floor"],
    "SM_Gym_WallBack": ["Back wall"],
    "SM_Gym_WallLeft": ["Left wall"],
    "SM_Gym_WallRight": ["Right wall"],
    "SM_Gym_WallRear": ["Rear wall"],
    "SM_Gym_Ceiling": ["Ceiling"],
    "SM_Gym_Trim": ["Wall bands", "Skirting", "Window sills"],
    "SM_Gym_Windows": ["Window bars"],
    "SM_Gym_Slats": ["Acoustic slats"],
    "SM_Gym_Trusses": ["Truss chords", "Truss web"],
    "SM_Gym_Lamps": ["Lamp", "Lamp disc", "Lamp cord"],
    "SM_Gym_Machine": ["Machine body", "Machine belt", "Machine ring", "Machine mouth", "Machine net", "Caster"],
    "SM_Gym_Rack": ["Rack post", "Rack foot", "Rack rail", "Rack ball"],
    "SM_Gym_Bench": ["Bench", "Bench legs"],
    "SM_Gym_City": ["Tower"],
    "SM_Gym_Hoop": ["Hoop base", "Hoop padding", "Hoop arm", "Hoop arm low", "Hoop plate", "Backboard", "Backboard frame",
                    "Backboard square", "Backboard pad", "Rim", "Rim bracket", "Net"],
}

# The game's rim colliders: ring radius 23.86 cm, front of the board 39.86 cm behind the rim centre (BBHoop.h).
# The scene has 22.86 and 39.5 (front of the frame): the visual is moved, the physics is not.
RIM_SCALE = 0.2386 / 0.2286
BOARD_SHIFT = 0.3986 - 0.38

# Planks of the floor texture: 0.92 x 0.062 m, every second row shifted -> repeats after whole bricks and row pairs
TILE = (0.92 * 8, 0.062 * 120)

gym = bpy.data.collections["Gym"].objects


def base_name(o):
    return o.name.rsplit(".", 1)[0] if o.name[-3:].isdigit() and "." in o.name else o.name


def to_mesh(o):
    """Modifiers and curves applied, world space."""
    dg = bpy.context.evaluated_depsgraph_get()
    me = bpy.data.meshes.new_from_object(o.evaluated_get(dg), depsgraph=dg)
    me.transform(o.matrix_world)
    if o.matrix_world.determinant() < 0:
        me.flip_normals()
    new = bpy.data.objects.new(o.name + "_x", me)
    bpy.context.scene.collection.objects.link(new)
    return new


def join(objects, name):
    if len(objects) > 1:
        sb.select_only(*objects)
        bpy.ops.object.join()
    o = objects[0]
    o.name = o.data.name = name
    return o


def box_uv(me, scale=1.0):
    uv = (me.uv_layers.active or me.uv_layers.new(name="UVMap")).data
    for p in me.polygons:
        n = p.normal
        k = max(range(3), key=lambda i: abs(n[i]))
        a, b = [i for i in range(3) if i != k]
        for li in p.loop_indices:
            c = me.vertices[me.loops[li].vertex_index].co
            uv[li].uv = (c[a] * scale, c[b] * scale)


def game_ball():
    """The balls on the rack are the game's own ball."""
    before = set(bpy.data.objects)
    bpy.ops.import_scene.fbx(filepath=os.path.join(MODELS, "SM_Basketball.fbx"))
    ball = next(o for o in bpy.data.objects if o not in before and o.type == "MESH")
    ball.data.transform(ball.matrix_world)
    ball.matrix_world = Matrix()
    r = max(v.co.length for v in ball.data.vertices)
    ball.data.transform(Matrix.Scale(0.12 / r, 4))
    ball.modifiers.new("d", "DECIMATE").ratio = 0.2  # seen from metres away, 18 times
    return to_mesh(ball)


def bake_floor():
    me = bpy.data.meshes.new("tile")
    me.from_pydata([(0, 0, 0), (TILE[0], 0, 0), (TILE[0], TILE[1], 0), (0, TILE[1], 0)], [], [(0, 1, 2, 3)])
    me.uv_layers.new(name="UVMap")
    for li, uv in enumerate(((0, 0), (1, 0), (1, 1), (0, 1))):
        me.uv_layers[0].data[li].uv = uv
    me.materials.append(bpy.data.materials["Wood floor"])
    o = bpy.data.objects.new("tile", me)
    bpy.context.scene.collection.objects.link(o)
    sb.bake(o, os.path.join(OUT, "T_GymFloor_C.jpg"), 4096, "Base Color")
    sb.bake(o, os.path.join(OUT, "T_GymFloor_R.jpg"), 2048, "Roughness", 90)
    sb.bake(o, os.path.join(OUT, "T_GymFloor_N.jpg"), 4096, "Normal", 90)
    bpy.data.objects.remove(o)


def prepare_city(towers):
    """Only the sides seen from the gym, one texture for all of them."""
    rnd = random.Random(11)
    parts = []
    for t in towers:
        o = to_mesh(t)
        bm = bmesh.new()
        bm.from_mesh(o.data)
        eye = Vector((0, 0, 3))
        bmesh.ops.delete(bm, geom=[f for f in bm.faces if f.normal.dot(eye - f.calc_center_median()) <= 0], context="FACES")
        bm.to_mesh(o.data)
        bm.free()
        o.data.attributes.new("tone", "FLOAT", "POINT").data.foreach_set("value", [rnd.random()] * len(o.data.vertices))
        parts.append(o)
    city = join(parts, "SM_Gym_City")
    # The per-object random of the shader does not survive the join
    tree = bpy.data.materials["City facade"].node_tree
    info = next(n for n in tree.nodes if n.type == "OBJECT_INFO")
    tone = tree.nodes.new("ShaderNodeAttribute")
    tone.attribute_name = "tone"
    for link in list(info.outputs["Random"].links):
        tree.links.new(tone.outputs["Fac"], link.to_socket)
    sb.select_only(city)
    bpy.ops.object.mode_set(mode="EDIT")
    bpy.ops.mesh.select_all(action="SELECT")
    bpy.ops.uv.smart_project(island_margin=0.002)
    bpy.ops.object.mode_set(mode="OBJECT")
    sb.bake(city, os.path.join(OUT, "T_GymCity_C.jpg"), 4096, "Base Color", 90)
    return city


def material_values(mat):
    b = sb.principled(mat)

    def value(name):
        s = b.inputs[name]
        if not s.is_linked:
            v = s.default_value
            return [round(x, 4) for x in v[:3]] if hasattr(v, "__len__") else round(v, 4)
        mix = s.links[0].from_node  # painted walls: noise between two close colours -> their average
        if mix.type == "MIX":
            cols = [i.default_value for i in mix.inputs if i.type == "RGBA" and not i.is_linked]
            if cols:
                return [round(sum(c[k] for c in cols) / len(cols), 4) for k in range(3)]
        return None

    return {"color": value("Base Color"), "roughness": value("Roughness"), "metallic": value("Metallic"),
            "emission": value("Emission Color"), "emission_strength": value("Emission Strength"), "alpha": value("Alpha")}


def main():
    sb.setup_cycles()
    if not ONLY or "SM_Gym_Floor" in ONLY:
        bake_floor()
    ball = game_ball()
    table = os.path.join(OUT, "gym_materials.json")
    materials, report = {}, {}
    if ONLY and os.path.isfile(table):
        with open(table) as f:
            materials = json.load(f)
    for name, wanted in GROUPS.items():
        if ONLY and name not in ONLY:
            continue
        src = [o for o in gym if base_name(o) in wanted and o.type in {"MESH", "CURVE"}]
        assert src, name
        if name == "SM_Gym_City":
            mesh = prepare_city(src)
        else:
            parts = []
            for o in src:
                if base_name(o) == "Rack ball":
                    p = ball.copy()
                    p.data = ball.data.copy()
                    p.data.transform(o.matrix_world.normalized())
                    bpy.context.scene.collection.objects.link(p)
                else:
                    p = to_mesh(o)
                if name == "SM_Gym_Hoop":
                    if base_name(o) in ("Rim", "Net"):
                        c = Matrix.Translation((0, RIM_Y, 0))
                        p.data.transform(c @ Matrix.Diagonal((RIM_SCALE, RIM_SCALE, 1, 1)) @ c.inverted())
                    elif base_name(o) != "Rim bracket":
                        p.data.transform(Matrix.Translation((0, BOARD_SHIFT, 0)))
                parts.append(p)
            mesh = join(parts, name)
            if name == "SM_Gym_Floor":
                uv = mesh.data.uv_layers.new(name="UVMap").data
                for li, loop in enumerate(mesh.data.loops):
                    c = mesh.data.vertices[loop.vertex_index].co
                    uv[li].uv = (c.x / TILE[0], c.y / TILE[1])
            else:
                box_uv(mesh.data)
        mesh.data.transform(TO_GAME)
        for slot in mesh.material_slots:
            materials[slot.material.name] = material_values(slot.material)
        sb.export_fbx([mesh], os.path.join(OUT, name + ".fbx"))
        co = [v.co for v in mesh.data.vertices]
        report[name] = {"tris": sum(len(p.vertices) - 2 for p in mesh.data.polygons),
                        "min": [round(min(c[i] for c in co) * 100, 1) for i in range(3)],
                        "max": [round(max(c[i] for c in co) * 100, 1) for i in range(3)]}
        print("[export]", name, report[name])
    with open(table, "w", newline="\n") as f:
        json.dump(materials, f, indent=1, sort_keys=True)
    print("[export] done", len(report), "meshes", sum(r["tris"] for r in report.values()), "tris")


main()
