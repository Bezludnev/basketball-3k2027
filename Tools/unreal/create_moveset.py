"""
Creates (or updates) a UBBMoveSet data asset: which clips the player uses. Lets you try other mocap
(CMU, Mixamo...) without touching code.

Run from the command line (editor closed or open):
  UnrealEditor-Cmd.exe "<repo>\\Basketball3K.uproject" -run=pythonscript -unattended -nosplash -nullrhi
      -script="<repo>\\Tools\\unreal\\create_moveset.py --name CMU --dribble /Game/Mocap/CMU/CMU_06_02 --shot /Game/Mocap/CMU/CMU_124_05"
Then play with it:
  UnrealEditor.exe "<repo>\\Basketball3K.uproject" -game -MoveSet=/Game/Mocap/MoveSets/DA_MoveSet_CMU

Arguments (anything left out keeps the UBBMoveSet default: mannequin + CMU 06_06 / 124_05):
  --name        asset name suffix -> /Game/Mocap/MoveSets/DA_MoveSet_<name>
  --dribble     looping dribble clip
  --dribble-window S E   part of the dribble clip to loop, seconds (0 0 = whole clip)
  --shot        jump shot clip
  --idle        standing without the ball
  --lead-in     seconds of the shot clip played before the release (default 1.1)
The asset lives next to the third-party clips it points to (Content/Mocap is git-ignored).
"""
import argparse
import sys

import unreal

FOLDER = "/Game/Mocap/MoveSets"


def parse_args():
    p = argparse.ArgumentParser()
    p.add_argument("--name", required=True)
    p.add_argument("--dribble")
    p.add_argument("--dribble-window", type=float, nargs=2)
    p.add_argument("--shot")
    p.add_argument("--idle")
    p.add_argument("--lead-in", type=float)
    args, _ = p.parse_known_args(sys.argv[1:])
    return args


def load_clip(path):
    clip = unreal.load_asset(path)
    if not isinstance(clip, unreal.AnimSequence):
        raise SystemExit(f"[Basketball3K] not an AnimSequence: {path}")
    return clip


def main():
    args = parse_args()
    name = f"DA_MoveSet_{args.name}"
    path = f"{FOLDER}/{name}"
    asset = unreal.load_asset(path)
    if asset is None:
        factory = unreal.DataAssetFactory()
        factory.set_editor_property("data_asset_class", unreal.BBMoveSet)
        asset = unreal.AssetToolsHelpers.get_asset_tools().create_asset(name, FOLDER, unreal.BBMoveSet, factory)
    if not isinstance(asset, unreal.BBMoveSet):
        raise SystemExit(f"[Basketball3K] could not create {path}")

    for prop, clip in (("dribble", args.dribble), ("shot", args.shot), ("idle", args.idle)):
        if clip:
            asset.set_editor_property(prop, load_clip(clip))
    if args.dribble_window is not None:
        asset.set_editor_property("dribble_window", unreal.Vector2D(*args.dribble_window))
    if args.lead_in is not None:
        asset.set_editor_property("shot_lead_in", args.lead_in)

    unreal.EditorAssetLibrary.save_loaded_asset(asset)
    unreal.log(f"[Basketball3K] move set {path}: dribble={asset.get_editor_property('dribble')} "
               f"window={asset.get_editor_property('dribble_window')} shot={asset.get_editor_property('shot')} "
               f"idle={asset.get_editor_property('idle')}")


main()
