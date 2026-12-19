"""
Optional step between lift3d.py and joints_to_cmu_fbx.py: cuts a piece out of the 3D joints and makes a seamless
loop of it.

  python make_loop.py <joints.npz> <out.npz> --start S --end E [--mirror] [--blend 0.2]
      [--dribble-gain 2 --free-hand-damp 0.4]

--mirror appends the piece mirrored left/right (hands swapped), so a take with a crossover one way becomes a loop
with a crossover both ways: left-hand dribble -> cross -> right-hand dribble -> (mirror) cross -> left again.
For a clean seam cut at the same moment of the dribble: start at a low point of one hand, end at a low point of the
other (after the crossover). The seams are cross-faded over --blend seconds.
"""
import argparse

import numpy as np

H36M_LEFT, H36M_RIGHT = [4, 5, 6, 11, 12, 13], [1, 2, 3, 14, 15, 16]


def mirror(j):
    m = j.copy()
    m[..., 0] *= -1
    m[:, H36M_LEFT + H36M_RIGHT] = m[:, H36M_RIGHT + H36M_LEFT]
    return m


def boost_dribble(j, fps, gain, damp):
    """
    Pose estimation flattens the dribbling hand's up-down stroke (the ball hides the hand, the networks smooth in
    time), and the free hand bobs with the body almost as much. The game finds ball contacts from those strokes, so
    make them clear: the hand that strokes more (measured over ~1 s) gets its fast vertical motion scaled by gain,
    the other one by damp. Changes only the wrists' height.
    """
    from scipy.ndimage import gaussian_filter1d as gf
    lo = 0.2 * fps  # what is slower than ~0.4 s is posture, not the dribble
    out = j.copy()
    hf, energy = {}, {}
    for w in (13, 16):
        z = j[:, w, 2]
        hf[w] = z - gf(z, lo, mode="nearest")
        energy[w] = gf(hf[w] ** 2, 0.5 * fps, mode="nearest")
    share = energy[13] / (energy[13] + energy[16] + 1e-9)  # 1 = the left hand dribbles
    share = gf(np.clip((share - 0.5) * 4 + 0.5, 0, 1), 0.1 * fps, mode="nearest")
    for w, s in ((13, share), (16, 1 - share)):
        out[:, w, 2] += hf[w] * (damp + (gain - damp) * s - 1)
    return out


def crossfade_loop(seq, n):
    """Blends the last n frames into the first n so the sequence loops; the result is n frames shorter."""
    w = (0.5 - 0.5 * np.cos(np.linspace(0, np.pi, n)))[:, None, None]  # 0 -> 1, smooth
    out = seq[:-n].copy()
    out[:n] = seq[-n:] * (1 - w) + seq[:n] * w
    return out


def main():
    p = argparse.ArgumentParser()
    p.add_argument("joints")
    p.add_argument("out")
    p.add_argument("--start", type=float, required=True)
    p.add_argument("--end", type=float, required=True)
    p.add_argument("--mirror", action="store_true")
    p.add_argument("--blend", type=float, default=0.2)
    p.add_argument("--roll", type=float, default=0.0, help="seconds into the loop where the clip starts")
    p.add_argument("--dribble-gain", type=float, default=1.0, help="scale of the dribbling hand's stroke, e.g. 2")
    p.add_argument("--free-hand-damp", type=float, default=1.0, help="scale of the free hand's bobbing, e.g. 0.4")
    a = p.parse_args()
    d = np.load(a.joints)
    j, fps = d["joints"], float(d["fps"])
    n = max(2, int(round(a.blend * fps)))
    # take n extra frames past the end: they are blended into the start of the next part
    if a.dribble_gain != 1 or a.free_hand_damp != 1:
        j = boost_dribble(j, fps, a.dribble_gain, a.free_hand_damp)
    piece = j[int(round(a.start * fps)):int(round(a.end * fps)) + n]
    if a.mirror:
        mp = mirror(piece)
        w = (0.5 - 0.5 * np.cos(np.linspace(0, np.pi, n)))[:, None, None]
        first = piece[:-n].copy()
        second = mp.copy()
        second[:n] = piece[-n:] * (1 - w) + mp[:n] * w  # first part's tail fades into the mirrored part
        seq = np.concatenate([first, second])
    else:
        seq = piece
    loop = crossfade_loop(seq, n)
    # start the loop elsewhere (it is a loop, nothing changes but where frame 0 is): put the start right after a
    # hand's lowest point, so no dribble stroke is cut in two by the clip's end (the game reads strokes per clip)
    loop = np.roll(loop, -int(round(a.roll * fps)), axis=0)
    np.savez(a.out, joints=loop.astype(np.float32), fps=fps)
    print(f"loop of {len(loop)} frames ({len(loop) / fps:.2f} s) from {a.start}-{a.end} s"
          + (" + mirrored" if a.mirror else "") + f", seams blended over {n} frames")


if __name__ == "__main__":
    main()
