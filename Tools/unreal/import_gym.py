"""
Imports the Blender gym (SourceArt/Gym) and, if exported on this PC, the sculpted player (SourceArt/Player):
meshes, textures and simple materials -> /Game/Gym and /Game/Player.

  UnrealEditor-Cmd.exe "<repo>\\Basketball3K.uproject" -run=pythonscript -unattended -nosplash -AllowCommandletRendering
      -script="<repo>\\Tools\\unreal\\import_gym.py"

Sources come from Tools/blender/export_gym.py and export_player.py. The imported assets are git-ignored; without them the
game falls back to the primitive court and the mannequin. Rerunnable: everything is imported and set up again.
"""
import json
import os
import re

import unreal

ROOT = unreal.Paths.convert_relative_path_to_full(unreal.Paths.project_dir())
GYM_SRC = os.path.join(ROOT, "SourceArt", "Gym")
PLAYER_SRC = os.path.join(ROOT, "SourceArt", "Player")
GYM, PLAYER = "/Game/Gym", "/Game/Player"
SKELETON = "/Game/Characters/Mannequins/Meshes/SK_Mannequin"

# Meshes the ball can bump into (the walls and the hoop have simple colliders in the game code)
SOLID = {"SM_Gym_Machine", "SM_Gym_Rack", "SM_Gym_Bench"}

EAL = unreal.EditorAssetLibrary
MEL = unreal.MaterialEditingLibrary
MP = unreal.MaterialProperty
TOOLS = unreal.AssetToolsHelpers.get_asset_tools()


def log(msg):
    unreal.log(f"[Basketball3K] {msg}")


def key(name):
    return re.sub(r"[^a-z0-9]", "", str(name).lower())


def import_file(path, dest, name, options=None):
    task = unreal.AssetImportTask()
    task.filename = path
    task.destination_path = dest
    task.destination_name = name
    task.automated = task.replace_existing = task.save = True
    if options:
        task.options = options
    TOOLS.import_asset_tasks([task])
    asset = unreal.load_asset(f"{dest}/{name}")
    if not asset:
        raise RuntimeError(f"could not import {path}")
    return asset


# ---------- materials ----------

def asset(name, folder, cls, factory):
    path = f"{folder}/{name}"
    return unreal.load_asset(path) if EAL.does_asset_exist(path) else TOOLS.create_asset(name, folder, cls, factory)


class Graph:
    """A small material graph, built from scratch on every run."""

    def __init__(self, name, folder):
        self.m = asset(name, folder, unreal.Material, unreal.MaterialFactoryNew())
        MEL.delete_all_material_expressions(self.m)
        self.y = 0

    def node(self, cls, **props):
        e = MEL.create_material_expression(self.m, cls, -700, self.y)
        self.y += 160
        for k, v in props.items():
            e.set_editor_property(k, v)
        return e

    def scalar(self, name, v):
        return self.node(unreal.MaterialExpressionScalarParameter, parameter_name=name, default_value=v)

    def vector(self, name, *rgb):
        return self.node(unreal.MaterialExpressionVectorParameter, parameter_name=name, default_value=unreal.LinearColor(*rgb))

    def texture(self, name, tex, kind):
        return self.node(unreal.MaterialExpressionTextureSampleParameter2D, parameter_name=name, texture=tex, sampler_type=kind)

    def op(self, cls, **inputs):
        e = self.node(cls)
        for pin, src in inputs.items():
            node, out = src if isinstance(src, tuple) else (src, "")
            if not MEL.connect_material_expressions(node, out, e, pin):
                raise RuntimeError(f"{self.m.get_name()}: no pin {pin}")
        return e

    def out(self, src, prop):
        node, name = src if isinstance(src, tuple) else (src, "")
        MEL.connect_material_property(node, name, prop)

    def done(self):
        MEL.recompile_material(self.m)
        EAL.save_loaded_asset(self.m)
        return self.m


MUL, LERP, DESAT = unreal.MaterialExpressionMultiply, unreal.MaterialExpressionLinearInterpolate, unreal.MaterialExpressionDesaturation


def make_flat(folder):
    g = Graph("M_Flat", folder)
    c = g.vector("Color", .5, .5, .5, 1)
    g.out(c, MP.MP_BASE_COLOR)
    g.out(g.scalar("Roughness", .6), MP.MP_ROUGHNESS)
    g.out(g.scalar("Metallic", 0), MP.MP_METALLIC)
    g.out(g.op(MUL, A=c, B=g.scalar("Glow", 0)), MP.MP_EMISSIVE_COLOR)
    return g.done()


def make_glass(folder):
    g = Graph("M_Glass", folder)
    g.m.set_editor_property("blend_mode", unreal.BlendMode.BLEND_TRANSLUCENT)
    g.m.set_editor_property("translucency_lighting_mode", unreal.TranslucencyLightingMode.TLM_SURFACE_PER_PIXEL_LIGHTING)
    g.out(g.vector("Color", .8, .9, .95, 1), MP.MP_BASE_COLOR)
    g.out(g.scalar("Roughness", .05), MP.MP_ROUGHNESS)
    g.out(g.scalar("Opacity", .16), MP.MP_OPACITY)
    return g.done()


def make_glow(folder):
    """Unlit: the eyes of the zombies."""
    g = Graph("M_Glow", folder)
    g.m.set_editor_property("shading_model", unreal.MaterialShadingModel.MSM_UNLIT)
    g.out(g.op(MUL, A=g.vector("Color", 1, .1, .05, 1), B=g.scalar("Glow", 6)), MP.MP_EMISSIVE_COLOR)
    return g.done()


def make_picture(folder, tex):
    """Unlit texture: the city behind the windows."""
    g = Graph("M_Picture", folder)
    g.m.set_editor_property("shading_model", unreal.MaterialShadingModel.MSM_UNLIT)
    c = g.texture("Picture", tex, unreal.MaterialSamplerType.SAMPLERTYPE_COLOR)
    g.out(g.op(MUL, A=(c, "RGB"), B=g.scalar("Glow", 1)), MP.MP_EMISSIVE_COLOR)
    return g.done()


def make_textured(name, folder, c, r, n, skeletal=False):
    """Baked colour / roughness / normal. TintAmount 1 = repainted in Tint, keeping light and dark."""
    g = Graph(name, folder)
    col = g.texture("ColorMap", c, unreal.MaterialSamplerType.SAMPLERTYPE_COLOR)
    grey = g.op(DESAT, **{"": (col, "RGB"), "Fraction": g.scalar("Grey", 1)})
    painted = g.op(MUL, A=grey, B=g.vector("Tint", 1, 1, 1, 1))
    g.out(g.op(LERP, A=(col, "RGB"), B=painted, Alpha=g.scalar("TintAmount", 0)), MP.MP_BASE_COLOR)
    rough = g.texture("RoughnessMap", r, unreal.MaterialSamplerType.SAMPLERTYPE_MASKS)
    g.out((rough, "R"), MP.MP_ROUGHNESS)
    g.out(g.scalar("Metallic", 0), MP.MP_METALLIC)
    g.out((g.texture("NormalMap", n, unreal.MaterialSamplerType.SAMPLERTYPE_NORMAL), "RGB"), MP.MP_NORMAL)
    if skeletal:
        MEL.set_base_material_usage(g.m, unreal.MaterialUsage.MATUSAGE_SKELETAL_MESH)
    return g.done()


def instance(name, folder, parent, scalars, vectors=None):
    mi = asset(name, folder, unreal.MaterialInstanceConstant, unreal.MaterialInstanceConstantFactoryNew())
    MEL.set_material_instance_parent(mi, parent)
    for k, v in scalars.items():
        MEL.set_material_instance_scalar_parameter_value(mi, k, v)
    for k, v in (vectors or {}).items():
        MEL.set_material_instance_vector_parameter_value(mi, k, unreal.LinearColor(*v, 1))
    MEL.update_material_instance(mi)
    EAL.save_loaded_asset(mi)
    return mi


def import_texture(folder, dest, name):
    path = os.path.join(folder, name + ".jpg")
    tex = import_file(path, dest, name)
    kind = name[-1]
    tex.set_editor_property("srgb", kind == "C")
    if kind == "N":
        tex.set_editor_property("compression_settings", unreal.TextureCompressionSettings.TC_NORMALMAP)
        tex.set_editor_property("flip_green_channel", True)  # Blender bakes OpenGL normals
    elif kind == "R":
        tex.set_editor_property("compression_settings", unreal.TextureCompressionSettings.TC_MASKS)
    EAL.save_loaded_asset(tex)
    return tex


# ---------- gym ----------

def import_gym():
    with open(os.path.join(GYM_SRC, "gym_materials.json")) as f:
        values = json.load(f)
    flat, glass = make_flat(GYM), make_glass(GYM)
    make_glow(GYM)
    floor = make_textured("M_GymFloor", GYM, *(import_texture(GYM_SRC, GYM, f"T_GymFloor_{k}") for k in "CRN"))
    city = make_picture(GYM, import_texture(GYM_SRC, GYM, "T_GymCity_C"))

    by_slot = {}
    for name, v in values.items():
        k = key(name)
        if k == "woodfloor":
            by_slot[k] = floor
        elif k == "cityfacade":
            by_slot[k] = city
        else:
            mi = "MI_" + re.sub(r"[^A-Za-z0-9]", "", name.title())
            if v["alpha"] is not None and v["alpha"] < 1:
                by_slot[k] = instance(mi, GYM, glass, {"Roughness": v["roughness"], "Opacity": v["alpha"]}, {"Color": v["color"]})
            else:
                by_slot[k] = instance(mi, GYM, flat, {"Roughness": v["roughness"], "Metallic": v["metallic"],
                                                      "Glow": v["emission_strength"] or 0}, {"Color": v["color"]})

    for file in sorted(os.listdir(GYM_SRC)):
        if not file.endswith(".fbx"):
            continue
        name = file[:-4]
        ui = unreal.FbxImportUI()
        ui.automated_import_should_detect_type = False
        ui.import_mesh, ui.import_as_skeletal, ui.import_materials, ui.import_textures = True, False, False, False
        ui.mesh_type_to_import = unreal.FBXImportType.FBXIT_STATIC_MESH
        data = ui.static_mesh_import_data
        data.set_editor_property("combine_meshes", True)
        data.set_editor_property("import_uniform_scale", 100.0)  # the files are in metres
        data.set_editor_property("auto_generate_collision", False)
        data.set_editor_property("generate_lightmap_u_vs", False)
        if EAL.does_asset_exist(f"{GYM}/{name}"):
            EAL.delete_asset(f"{GYM}/{name}")  # a reimport would keep its old import settings
        mesh = import_file(os.path.join(GYM_SRC, file), GYM, name, ui)
        slots = [str(s.material_slot_name) for s in mesh.static_materials]
        for i, slot in enumerate(slots):
            if key(slot) in by_slot:
                mesh.set_material(i, by_slot[key(slot)])
            else:
                unreal.log_warning(f"[Basketball3K] {name}: no material for slot {slot}")
        if name in SOLID:
            mesh.get_editor_property("body_setup").set_editor_property(
                "collision_trace_flag", unreal.CollisionTraceFlag.CTF_USE_COMPLEX_AS_SIMPLE)
        EAL.save_loaded_asset(mesh)
        b = mesh.get_bounding_box()
        if name == "SM_Gym_Floor" and abs(b.max.x - b.min.x - 3100) > 5:
            raise RuntimeError(f"wrong scale: the floor is {b.max.x - b.min.x} cm long, not 3100")
        log(f"{name}: min {b.min.to_tuple()} max {b.max.to_tuple()} slots {slots}")


# ---------- player ----------

def import_player():
    with open(os.path.join(PLAYER_SRC, "player.json")) as f:
        info = json.load(f)
    base = make_textured("M_Player", PLAYER, *(import_texture(PLAYER_SRC, PLAYER, f"T_Player_{k}") for k in "CRN"), skeletal=True)
    skeleton = unreal.load_asset(SKELETON)
    ui = unreal.FbxImportUI()
    ui.automated_import_should_detect_type = False
    ui.import_mesh, ui.import_as_skeletal, ui.import_materials, ui.import_textures = True, True, False, False
    ui.import_animations, ui.create_physics_asset = False, False
    ui.mesh_type_to_import = unreal.FBXImportType.FBXIT_SKELETAL_MESH
    ui.skeleton = skeleton
    ui.skeletal_mesh_import_data.set_editor_property("import_morph_targets", False)
    ui.skeletal_mesh_import_data.set_editor_property("update_skeleton_reference_pose", False)
    mesh = import_file(os.path.join(PLAYER_SRC, "SKM_Player.fbx"), PLAYER, "SKM_Player", ui)

    metal = {key(k): v for k, v in info["metallic"].items()}
    slots = list(mesh.materials)
    for s in slots:
        k = key(s.material_slot_name)
        s.material_interface = instance("MI_Player_" + re.sub(r"v2$", "", k).title(), PLAYER, base, {"Metallic": metal.get(k, 0)})
    mesh.materials = slots
    EAL.save_loaded_asset(mesh)
    b = mesh.get_bounds()
    log(f"SKM_Player: centre {b.origin.to_tuple()} half size {b.box_extent.to_tuple()} skeleton {mesh.skeleton.get_path_name()} slots {[str(s.material_slot_name) for s in mesh.materials]}")
    compare_reference_poses(mesh)


def compare_reference_poses(mesh):
    """The clips only fit when the bones of the mesh lie like those of the mannequin."""
    manny = unreal.load_asset("/Game/Characters/Mannequins/Meshes/SKM_Manny_Simple")
    comps = []
    for m in (manny, mesh):
        c = unreal.SkeletalMeshComponent()
        c.set_skinned_asset_and_update(m)
        comps.append({str(c.get_bone_name(i)): c.get_ref_pose_transform(i) if hasattr(c, "get_ref_pose_transform") else None
                      for i in range(c.get_num_bones())})
    a, b = comps
    missing = sorted(set(a) - set(b))
    worst = []
    for n in set(a) & set(b):
        if a[n] is None:
            break
        worst.append((max(a[n].rotation.angular_distance(b[n].rotation) * 57.3, (a[n].translation - b[n].translation).length()), n))
    log(f"reference pose against the mannequin: bones missing {missing}, largest differences (deg or cm) "
        f"{[(n, round(v, 2)) for v, n in sorted(worst, reverse=True)[:6]]}")


def main():
    unreal.SystemLibrary.execute_console_command(None, "Interchange.FeatureFlags.Import.FBX 0")
    if os.path.isfile(os.path.join(GYM_SRC, "gym_materials.json")):
        import_gym()
    if os.path.isfile(os.path.join(PLAYER_SRC, "player.json")) and unreal.load_asset(SKELETON):
        import_player()
    log("import_gym done")


main()
