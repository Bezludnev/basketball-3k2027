"""
Optional step between lift3d.py and joints_to_cmu_fbx.py: cuts a piece out of the 3D joints and makes a seamless
loop of it.

  python make_loop.py <joints.npz> <out.npz> --start S --end E [--mirror] [--blend 0.2]
      [--dribble-gain 2 --free-hand-damp 0.4] [--hands L:0,R:1.55,L:2.8] [--contacts L:0.8-0.95,R:1.73-2.15,...]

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


def hands_schedule(spec, n, fps):
    """"L:0,R:1.55,L:2.8" (clip seconds where that hand takes the ball) -> per frame 1 = left hand dribbles."""
    share = np.zeros(n)
    for item in spec.split(","):
        hand, t = item.split(":")
        share[int(round(float(t) * fps)):] = 1.0 if hand.strip().upper() == "L" else 0.0
    return share


def boost_dribble(j, fps, gain, damp, hands=None):
    """
    Pose estimation flattens the dribbling hand's up-down stroke (the ball hides the hand, the networks smooth in
    time), and the free hand bobs with the body almost as much. The game finds ball contacts from those strokes, so
    make them clear: the hand that strokes more (measured over ~1 s) gets its fast vertical motion scaled by gain,
    the other one by damp. Changes only the wrists' height. When the strokes are too noisy to tell the hands apart
    (crossovers with the body side-on), say who has the ball when with hands, as watched in the video.
    """
    from scipy.ndimage import gaussian_filter1d as gf
    lo = 0.2 * fps  # what is slower than ~0.4 s is posture, not the dribble
    out = j.copy()
    hf, energy = {}, {}
    for w in (13, 16):
        z = j[:, w, 2]
        hf[w] = z - gf(z, lo, mode="nearest")
        energy[w] = gf(hf[w] ** 2, 0.5 * fps, mode="nearest")
    if hands:
        share = gf(hands_schedule(hands, len(j), fps), 0.05 * fps, mode="nearest")
    else:
        share = energy[13] / (energy[13] + energy[16] + 1e-9)  # 1 = the left hand dribbles
        share = gf(np.clip((share - 0.5) * 4 + 0.5, 0, 1), 0.1 * fps, mode="nearest")
    for w, s in ((13, share), (16, 1 - share)):
        z = j[:, w, 2]
        # dribbling hand: fast stroke times gain
        out[:, w, 2] += hf[w] * (gain - 1) * s
        # free hand: pulled towards its usual height while free (slow drifts too, they also read as strokes), a
        # little lower, so that taking the ball over reads as hand up (catch) -> down (push) at the right moment
        free = 1 - s
        if free.sum() > 1:
            rest = np.average(z, weights=free) - 0.1
            out[:, w, 2] -= (z - rest) * (1 - damp) * free
    return out


def stroke_from_contacts(j, fps, spec, amplitude=0.35, rise=0.25, free_damp=0.3):
    """
    Most reliable: the ball contacts watched in the video, "L:0.80-0.95,R:1.73-2.15,..." (clip seconds, hand holds the
    ball from the catch to the push). Each wrist's height becomes its smoothed posture plus a clean stroke: from the
    top at the catch down to the low point at the push, back up just before its next catch; a hand that is not
    dribbling stays at its low point with its posture damped, so it makes no strokes the game would read as contacts.
    """
    from scipy.ndimage import gaussian_filter1d as gf
    t = np.arange(len(j)) / fps
    contacts = {13: [], 16: []}
    for item in spec.split(","):
        hand, span = item.split(":")
        a, b = (float(v) for v in span.split("-"))
        contacts[13 if hand.strip().upper() == "L" else 16].append((a, b))
    out = j.copy()
    half = amplitude / 2
    for w, cs in contacts.items():
        z = j[:, w, 2]
        posture = gf(z, 0.25 * fps, mode="nearest")
        # (time, offset): top at catches, low at pushes, then the hand comes back up a little (the game confirms a
        # low point only once the hand rises 6 cm again) and waits there until "rise" seconds before its next catch
        idle_level = -half + 0.1
        keys = []
        cs = sorted(cs)
        for i, (a, b) in enumerate(cs):
            if not keys or a - rise > keys[-1][0]:
                keys.append((a - rise, idle_level))
            keys += [(a, half), (b, -half)]
            next_catch = cs[i + 1][0] if i + 1 < len(cs) else np.inf
            if b + 0.2 < next_catch - 0.05:  # room to come back up before the next catch
                keys.append((b + 0.2, idle_level))
        if not keys:
            continue
        kt = np.array([k[0] for k in keys])
        kv = np.array([k[1] for k in keys])
        idx = np.clip(np.searchsorted(kt, t) - 1, 0, len(kt) - 2)
        u = np.clip((t - kt[idx]) / np.maximum(kt[idx + 1] - kt[idx], 1e-6), 0, 1)
        u = 0.5 - 0.5 * np.cos(np.pi * u)
        off = kv[idx] + (kv[idx + 1] - kv[idx]) * u
        off[t < kt[0]] = kv[0]
        off[t > kt[-1]] = kv[-1]
        # damp the posture where the hand is idle (at its low point between contacts and the next rise)
        idle = (np.abs(off - idle_level) < 1e-6).astype(float)
        idle = gf(idle, 0.05 * fps, mode="nearest")
        mean = np.average(posture, weights=idle + 1e-6)
        posture = posture - (posture - mean) * (1 - free_damp) * idle
        out[:, w, 2] = posture + off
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
    p.add_argument("--contacts", help='ball contacts watched in the video, clip seconds, e.g. "L:0.8-0.95,R:1.73-2.15"')
    p.add_argument("--hands", help='who dribbles when, clip seconds, e.g. "L:0,R:1.55,L:2.8"')
    p.add_argument("--free-hand-damp", type=float, default=1.0, help="scale of the free hand's bobbing, e.g. 0.4")
    a = p.parse_args()
    d = np.load(a.joints)
    j, fps = d["joints"], float(d["fps"])
    n = max(2, int(round(a.blend * fps)))
    # take n extra frames past the end: they are blended into the start of the next part
    if a.contacts:
        j = stroke_from_contacts(j, fps, a.contacts)
    elif a.dribble_gain != 1 or a.free_hand_damp != 1:
        j = boost_dribble(j, fps, a.dribble_gain, a.free_hand_damp, a.hands)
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
