"""Helpers shared by export_gym.py and export_player.py: baking procedural materials to textures, FBX export."""
import os

import bpy


def out_of(mat):
    return next(n for n in mat.node_tree.nodes if n.type == "OUTPUT_MATERIAL" and n.is_active_output)


def principled(mat):
    return next(n for n in mat.node_tree.nodes if n.type == "BSDF_PRINCIPLED")


def setup_cycles(samples=4):
    scene = bpy.context.scene
    scene.render.engine = "CYCLES"
    scene.cycles.device = "CPU"
    scene.cycles.samples = samples
    scene.cycles.use_denoising = False
    scene.render.bake.margin = 8


def select_only(*objects):
    for o in bpy.context.view_layer.objects:
        o.select_set(False)
    for o in objects:
        o.hide_set(False)
        o.select_set(True)
    bpy.context.view_layer.objects.active = objects[0]


def bake(obj, path, size, what, quality=93):
    """
    Bakes one input of every Principled material of obj into a single image over its active UV map.
    what: "Base Color", "Roughness" (through an emission shader, so light and coat do not matter) or "Normal".
    """
    img = bpy.data.images.new(os.path.basename(path), size, size, alpha=False, float_buffer=False)
    img.colorspace_settings.name = "sRGB" if what == "Base Color" else "Non-Color"
    undo = []
    for slot in obj.material_slots:
        tree = slot.material.node_tree
        target = tree.nodes.new("ShaderNodeTexImage")
        target.image = img
        tree.nodes.active = target
        undo.append((tree, target, None))
        if what == "Normal":
            continue
        bsdf, out = principled(slot.material), out_of(slot.material)
        source = bsdf.inputs[what]
        emit = tree.nodes.new("ShaderNodeEmission")
        if source.is_linked:
            tree.links.new(source.links[0].from_socket, emit.inputs["Color"])
        else:
            v = source.default_value
            emit.inputs["Color"].default_value = v if what == "Base Color" else (v, v, v, 1)
        tree.links.new(emit.outputs[0], out.inputs["Surface"])
        undo.append((tree, emit, (bsdf.outputs[0], out.inputs["Surface"])))
    select_only(obj)
    bpy.ops.object.bake(type="NORMAL" if what == "Normal" else "EMIT", use_clear=True)
    for tree, node, link in undo:
        tree.nodes.remove(node)
        if link:
            tree.links.new(*link)
    scene = bpy.context.scene
    img.filepath_raw = path
    img.file_format = "JPEG"
    img.save(filepath=path, quality=quality)
    print("[export] baked", path, os.path.getsize(path) // 1024, "KB")


def export_fbx(objects, path, armature=False):
    select_only(*objects)
    bpy.ops.export_scene.fbx(filepath=path, use_selection=True, object_types={"MESH", "ARMATURE"} if armature else {"MESH"},
                             apply_scale_options="FBX_SCALE_UNITS" if not armature else "FBX_SCALE_NONE",
                             mesh_smooth_type="FACE", bake_space_transform=not armature, use_tspace=False,
                             add_leaf_bones=False, bake_anim=False, path_mode="STRIP")
    print("[export] wrote", path, os.path.getsize(path) // 1024, "KB")
