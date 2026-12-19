"""
Exports animation sequences (e.g. clips retargeted onto Manny) to FBX with their skeleton and preview mesh, to look at
or edit them in Blender.

  UnrealEditor-Cmd.exe "<repo>\\Basketball3K.uproject" -run=pythonscript -unattended -nosplash -nullrhi
      -script="<repo>\\Tools\\unreal\\export_anim_fbx.py --out G:/somewhere /Game/Mocap/Video/Video_Cross2Way_Loop ..."
"""
import argparse
import os
import sys

import unreal


def main():
    p = argparse.ArgumentParser()
    p.add_argument("--out", required=True)
    p.add_argument("anims", nargs="+")
    args, _ = p.parse_known_args(sys.argv[1:])
    os.makedirs(args.out, exist_ok=True)
    for path in args.anims:
        anim = unreal.load_asset(path)
        if not isinstance(anim, unreal.AnimSequence):
            unreal.log_error(f"[Basketball3K] not an AnimSequence: {path}")
            continue
        opts = unreal.FbxExportOption()
        opts.set_editor_property("export_preview_mesh", True)  # the mannequin mesh goes along, so Blender shows a body
        opts.set_editor_property("ascii", False)
        task = unreal.AssetExportTask()
        task.object = anim
        task.filename = os.path.join(args.out, anim.get_name() + ".fbx")
        task.automated = True
        task.replace_identical = True
        task.prompt = False
        task.options = opts
        ok = unreal.Exporter.run_asset_export_task(task)
        unreal.log(f"[Basketball3K] export {path} -> {task.filename}: {'ok' if ok else 'FAILED'}")


main()
