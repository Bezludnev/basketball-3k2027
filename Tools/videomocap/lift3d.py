"""
Step 2 of video -> mocap: lifts the 2D keypoints of pose2d.py to 3D joints with VideoPose3D
(Pavllo et al., 243-frame temporal model trained on Human3.6M with COCO-format 2D input).

  python lift3d.py <pose2d.npz> <weights.bin> <out.npz> [--pitch DEG] [--smooth 1.5]

Weights (not in the repo, CC BY-NC 4.0, fine for this learning project, not for a commercial game):
  https://dl.fbaipublicfiles.com/video-pose-3d/pretrained_h36m_detectron_coco.bin

The network is re-implemented here (same layer names so the checkpoint loads). Output joints are in
Human3.6M order, metres, then turned into a Z-up world: up comes from --pitch (how far the camera looks down;
without it, the average "ankles -> hips" direction), the average facing becomes +Y, and the lowest ankle of each
frame stands on the floor. The 2D input is cleaned first (left/right swaps, jumping joints), see clean_2d.
  0 pelvis 1 r_hip 2 r_knee 3 r_ankle 4 l_hip 5 l_knee 6 l_ankle 7 spine 8 thorax 9 neck/nose 10 head
  11 l_shoulder 12 l_elbow 13 l_wrist 14 r_shoulder 15 r_elbow 16 r_wrist
"""
import argparse

import numpy as np
import torch
import torch.nn as nn
from scipy.ndimage import gaussian_filter1d

COCO_LEFT, COCO_RIGHT = [1, 3, 5, 7, 9, 11, 13, 15], [2, 4, 6, 8, 10, 12, 14, 16]
H36M_LEFT, H36M_RIGHT = [4, 5, 6, 11, 12, 13], [1, 2, 3, 14, 15, 16]


class TemporalModel(nn.Module):
    def __init__(self, joints_in=17, joints_out=17, filter_widths=(3, 3, 3, 3, 3), channels=1024):
        super().__init__()
        self.pad = [filter_widths[0] // 2]
        self.expand_conv = nn.Conv1d(joints_in * 2, channels, filter_widths[0], bias=False)
        self.expand_bn = nn.BatchNorm1d(channels, momentum=0.1)
        conv, bn = [], []
        dilation = filter_widths[0]
        for fw in filter_widths[1:]:
            self.pad.append((fw - 1) * dilation // 2)
            conv.append(nn.Conv1d(channels, channels, fw, dilation=dilation, bias=False))
            bn.append(nn.BatchNorm1d(channels, momentum=0.1))
            conv.append(nn.Conv1d(channels, channels, 1, dilation=1, bias=False))
            bn.append(nn.BatchNorm1d(channels, momentum=0.1))
            dilation *= fw
        self.layers_conv = nn.ModuleList(conv)
        self.layers_bn = nn.ModuleList(bn)
        self.shrink = nn.Conv1d(channels, joints_out * 3, 1)
        self.joints_out = joints_out

    def receptive_field(self):
        return 1 + 2 * sum(self.pad)

    def forward(self, x):  # (B, T, J, 2) -> (B, T - rf + 1, J, 3)
        b, t = x.shape[:2]
        x = x.reshape(b, t, -1).permute(0, 2, 1)
        x = torch.relu(self.expand_bn(self.expand_conv(x)))
        for i in range(len(self.pad) - 1):
            p = self.pad[i + 1]
            res = x[:, :, p:x.shape[2] - p]
            x = torch.relu(self.layers_bn[2 * i](self.layers_conv[2 * i](x)))
            x = res + torch.relu(self.layers_bn[2 * i + 1](self.layers_conv[2 * i + 1](x)))
        x = self.shrink(x).permute(0, 2, 1)
        return x.reshape(b, -1, self.joints_out, 3)


def clean_2d(kp, sc, facing=None):
    """
    Fixes the two usual 2D failures on a small, fast-moving figure: left/right swapped for a few frames (the body
    seen almost side-on during a crossover) and single joints jumping away. Swaps are undone by comparing every frame
    with the previous one as is and mirrored; jumps (far from a 9-frame median, or low score) are interpolated.
    facing "away" / "towards": the video shows the person always from the back / the front (a game camera behind
    the player). Then the side is known in every frame: the body's left is on the image left from the back. This
    replaces the frame-to-frame check, which can lock onto a wrong swap for seconds (the lift then turns the body
    around: the network reads swapped labels as the front view).
    """
    kp, sc = kp.copy(), sc.copy()
    swaps = 0

    def swap(i):
        kp[i][COCO_LEFT + COCO_RIGHT] = kp[i][COCO_RIGHT + COCO_LEFT]
        s = sc[i].copy()
        sc[i][COCO_LEFT + COCO_RIGHT] = s[COCO_RIGHT + COCO_LEFT]

    for i in range(len(kp)):
        if facing:
            # left minus right, shoulders + hips, along the image x
            lr = kp[i, [5, 11], 0].sum() - kp[i, [6, 12], 0].sum()
            if (lr > 0) == (facing == "away"):
                swap(i)
                swaps += 1
            continue
        if i == 0:
            continue
        keep = np.linalg.norm(kp[i] - kp[i - 1], axis=1).sum()
        sw = kp[i].copy()
        sw[COCO_LEFT + COCO_RIGHT] = sw[COCO_RIGHT + COCO_LEFT]
        if np.linalg.norm(sw - kp[i - 1], axis=1).sum() < 0.7 * keep:
            swap(i)
            swaps += 1
    torso = np.median(np.linalg.norm((kp[:, 5] + kp[:, 6]) / 2 - (kp[:, 11] + kp[:, 12]) / 2, axis=1))
    from scipy.ndimage import median_filter
    med = median_filter(kp, size=(9, 1, 1), mode="nearest")
    bad = (np.linalg.norm(kp - med, axis=2) > 0.35 * torso) | (sc < 0.3)
    t = np.arange(len(kp))
    for j in range(kp.shape[1]):
        good = ~bad[:, j]
        if good.sum() >= 2 and bad[:, j].any():
            for c in range(2):
                kp[bad[:, j], j, c] = np.interp(t[bad[:, j]], t[good], kp[good, j, c])
    print(f"2D cleanup: {swaps} left/right swaps fixed, {bad.sum()} joint samples interpolated "
          f"({bad.any(1).sum()} frames), torso {torso:.0f} px")
    return kp


def predict(model, kp):
    """kp: (T, 17, 2) normalised. Edge-padded to the receptive field, with left/right flip test-time augmentation."""
    pad = (model.receptive_field() - 1) // 2
    seq = np.pad(kp, ((pad, pad), (0, 0), (0, 0)), mode="edge")
    flipped = seq.copy()
    flipped[..., 0] *= -1
    flipped[:, COCO_LEFT + COCO_RIGHT] = flipped[:, COCO_RIGHT + COCO_LEFT]
    with torch.no_grad():
        out = model(torch.from_numpy(np.stack([seq, flipped])).float()).numpy()
    out[1, ..., 0] *= -1
    out[1][:, H36M_LEFT + H36M_RIGHT] = out[1][:, H36M_RIGHT + H36M_LEFT]
    return out.mean(0)


# limb bones, parents first: (H36M parent, H36M child, COCO parent, COCO child)
LIMBS = [(11, 12, 5, 7), (12, 13, 7, 9), (14, 15, 6, 8), (15, 16, 8, 10),
         (4, 5, 11, 13), (5, 6, 13, 15), (1, 2, 12, 14), (2, 3, 14, 16)]


def anchor_2d(j, kp):
    """
    The temporal lift damps fast limb motion: measured on a dribble, the hand's sideways swing came out at half of
    what the 2D keypoints show. With a near-level camera the image plane is what we see best, so rebuild the arms
    and legs from the 2D: each bone keeps its lifted length, takes its image-plane offset (x, y) from the 2D
    keypoints, and only its depth (z) from the lift: |z| = sqrt(L^2 - x^2 - y^2), with the lift's sign.
    The scale from pixels to metres is per frame: a bone in the image is never longer than the bone, so
    length / image length is an upper bound of the scale for every bone, and the bone lying flattest in the image
    gives the tightest one. Take the smallest of those per frame and smooth it over time.
    """
    j = j.copy()
    ratios = []
    for hp, hc, cp, cc in LIMBS + [(11, 14, 5, 6), (1, 4, 11, 12)]:
        L = np.median(np.linalg.norm(j[:, hc] - j[:, hp], axis=1))
        ratios.append(L / np.maximum(np.linalg.norm(kp[:, cc] - kp[:, cp], axis=1), 1e-3))
    s = gaussian_filter1d(np.min(ratios, axis=0), 8.0, mode="nearest")
    clipped = 0
    for hp, hc, cp, cc in LIMBS:
        L = np.median(np.linalg.norm(j[:, hc] - j[:, hp], axis=1))
        dz_lift = j[:, hc, 2] - j[:, hp, 2]
        dxy = (kp[:, cc] - kp[:, cp]) * s[:, None]
        n = np.linalg.norm(dxy, axis=1)
        over = n > L
        clipped += int(over.sum())
        dxy[over] *= (L / n[over])[:, None]
        dz = np.sign(dz_lift) * np.sqrt(np.maximum(L * L - (dxy ** 2).sum(1), 0.0))
        j[:, hc, :2] = j[:, hp, :2] + dxy
        j[:, hc, 2] = j[:, hp, 2] + dz
    print(f"limbs anchored to the 2D keypoints ({clipped} bone samples longer than the bone, clipped)")
    return j


def to_world(j, pitch=None, camera_axes=False):
    """
    Camera space (x right, y down, z forward) -> Z-up world facing +Y, floor at z = 0.
    Up: with pitch (degrees the camera looks down at the person) it is the camera's up tilted by that much; without,
    the average ankles -> hips direction, which leans back in a crouch (hips behind the feet) and so tips the torso
    forward. Measure the pitch from a circle on the floor: sin(pitch) = its height / width in the image.
    """
    hips = (j[:, 1] + j[:, 4]) / 2
    ankles = (j[:, 3] + j[:, 6]) / 2
    legs_up = (hips - ankles).mean(0)
    legs_up /= np.linalg.norm(legs_up)
    print(f"legs say the camera looks down {np.degrees(np.arcsin(-legs_up[2])):.0f} deg")
    if pitch is None:
        up = legs_up
    else:
        p = np.radians(pitch)
        up = np.array([0.0, -np.cos(p), -np.sin(p)])
    # facing: perpendicular to the hip and shoulder lines (right -> left x up points forward)
    side = ((j[:, 4] - j[:, 1]) + (j[:, 11] - j[:, 14])).mean(0)  # towards the body's left
    if camera_axes:
        # the person turns around (runs to and from the camera): world forward = away from the camera instead
        side = np.array([-1.0, 0.0, 0.0])
    fwd = np.cross(side, up)  # left x up = forward for a right-handed frame with x = right
    fwd -= up * fwd.dot(up)
    fwd /= np.linalg.norm(fwd)
    right = np.cross(fwd, up)
    rot = np.stack([right, fwd, up])  # rows: world x, y, z
    w = (j - j[:, :1]) @ rot.T
    return w, rot


def root_motion(w, fps):
    """
    The lift gives the body around the pelvis only. Move it over the floor from the feet instead: a foot on the floor
    does not slide, so the body moves by minus that foot's motion relative to the pelvis. Every frame the feet are
    weighted by how close to the floor and how still they are; in the air the last velocity is kept. The game
    camera follows the player, so the image position says nothing about it.
    """
    ank = w[:, [3, 6]]  # right, left ankle, pelvis-relative, z up
    vel = np.diff(ank, axis=0, prepend=ank[:1])  # (T, 2, 3)
    z = ank[..., 2] - ank[..., 2].min(1, keepdims=True)  # height above the lower foot
    speed = np.linalg.norm(vel[..., :2], axis=-1) * fps
    wgt = np.exp(-z / 0.03 - speed / 1.5)
    low = ank[..., 2].min(1)
    floor = np.percentile(low, 10)
    step = np.zeros((len(w), 3))
    for t in range(1, len(w)):
        if low[t] - floor > 0.12:  # both feet up: flight, keep going
            step[t, :2] = step[t - 1, :2]
            continue
        step[t, :2] = -(wgt[t, :, None] * vel[t, :, :2]).sum(0) / max(wgt[t].sum(), 1e-6)
    step[:, :2] = gaussian_filter1d(step[:, :2], 2.0, axis=0, mode="nearest")
    path = np.cumsum(step, axis=0)
    dist = np.linalg.norm(path[-1, :2])
    span = path[:, :2].max(0) - path[:, :2].min(0)
    print(f"root motion: travels {span[0]:.1f} m sideways, {span[1]:.1f} m forward-back, ends {dist:.1f} m from the start")
    return w + path[:, None, :]


def camera_path(kp, w_img, h_img, fov, rot, fps):
    """
    Where the person is relative to a still camera: the distance from the torso's size in the image (shoulders ->
    hips, ~0.5 m, which changes little with the pose), the side from the image x. Pinhole with a vertical field of
    view of fov degrees. Returned in the lift's world frame (z up), z = 0. Good for running towards / away from the
    camera, where the feet say little (the stride is along the view).
    """
    f = (h_img / 2) / np.tan(np.radians(fov) / 2)
    sh = (kp[:, 5] + kp[:, 6]) / 2
    hp = (kp[:, 11] + kp[:, 12]) / 2
    torso = gaussian_filter1d(np.linalg.norm(sh - hp, axis=1), 6.0, mode="nearest")
    hx = gaussian_filter1d(hp[:, 0], 4.0, mode="nearest")
    z = f * 0.5 / torso
    x = (hx - w_img / 2) * z / f
    cam = np.stack([x, np.zeros_like(x), z], -1)
    cam -= cam[0]
    path = cam @ rot.T
    path[:, 2] = 0
    span = path[:, :2].max(0) - path[:, :2].min(0)
    print(f"root motion from the camera: distance {z.min():.1f}-{z.max():.1f} m, travels {span[0]:.1f} m sideways, "
          f"{span[1]:.1f} m forward-back")
    return path


def rotate_about(w, t, joints, center, axis, a):
    k = axis / np.linalg.norm(axis)
    for jn in joints:
        r = w[t, jn] - center
        w[t, jn] = center + r * np.cos(a) + np.cross(k, r) * np.sin(a) + k * k.dot(r) * (1 - np.cos(a))


def limit_lean(w, max_lean):
    """
    Seen from the back with a level camera, the lift bends the torso forward far too much (the shortened torso in
    the image reads as a deep bow): 40-50 degrees while the person stands nearly upright. A dribble stance leans
    the torso some 20-30 degrees. Frames over max_lean get the upper body (spine up, arms and head with it) turned
    back about the pelvis.
    """
    w = w.copy()
    v = w[:, 8] - w[:, 0]
    lean = np.degrees(np.arccos(np.clip(v[:, 2] / np.linalg.norm(v, axis=1), -1, 1)))
    fix = np.radians(np.maximum(lean - max_lean, 0.0))
    for t in np.nonzero(fix > 0)[0]:
        axis = np.cross(v[t], [0.0, 0.0, 1.0])
        if np.linalg.norm(axis) > 1e-6:
            rotate_about(w, t, range(7, 17), w[t, 0].copy(), axis, fix[t])
    print(f"torso lean: {np.count_nonzero(fix)} of {len(w)} frames brought to {max_lean:.0f} deg "
          f"(was mean {lean.mean():.0f}, max {lean.max():.0f})")
    return w


def head_up(w, min_cva):
    """
    The lift hangs the head forward (chin to the chest), most of all when the body leans into a dribble stance.
    People keep the head up: the craniovertebral angle (horizontal vs. the line from the base of the neck to the
    ear) is about 48-50 degrees on average in healthy adults, lower means forward head posture. Here the base of the
    neck is the thorax joint and the ear is taken halfway between the nose and the top of the head. Frames under
    min_cva get the head (nose and top) turned back about the thorax, around the horizontal axis across the line.
    """
    w = w.copy()
    th = w[:, 8]
    ear = (w[:, 9] + w[:, 10]) / 2
    v = ear - th
    horiz = np.linalg.norm(v[:, :2], axis=1)
    cva = np.degrees(np.arctan2(v[:, 2], horiz))
    fix = np.radians(np.maximum(min_cva - cva, 0.0))
    fixed = 0
    for t in np.nonzero(fix > 0)[0]:
        axis = np.cross(v[t], [0.0, 0.0, 1.0])
        n = np.linalg.norm(axis)
        if n < 1e-6:
            continue
        k = axis / n
        a = fix[t]
        for jn in (9, 10):
            r = w[t, jn] - th[t]
            # Rodrigues: rotate r about k by a (towards the vertical)
            w[t, jn] = th[t] + r * np.cos(a) + np.cross(k, r) * np.sin(a) + k * k.dot(r) * (1 - np.cos(a))
        fixed += 1
    print(f"head up: {fixed} of {len(w)} frames lifted to a craniovertebral angle of {min_cva:.0f} deg "
          f"(was mean {cva.mean():.0f}, 10% under {np.percentile(cva, 10):.0f})")
    return w


def main():
    p = argparse.ArgumentParser()
    p.add_argument("pose2d")
    p.add_argument("weights")
    p.add_argument("out")
    p.add_argument("--pitch", type=float, default=None, help="degrees the camera looks down at the person")
    p.add_argument("--facing", choices=["away", "towards"], default=None,
                   help="the video shows the person always from the back (away) or the front: fixes depth flips")
    p.add_argument("--start", type=float, default=0.0, help="seconds into the 2D sequence")
    p.add_argument("--end", type=float, default=None)
    p.add_argument("--track", action="store_true", help="virtual frame follows the person (size changes a lot)")
    p.add_argument("--root-motion", choices=["feet", "camera"], default=None,
                   help="move the body over the floor: from the planted feet (steps), or from the person's size "
                        "and place in the image (running to / from a still camera); default in place")
    p.add_argument("--fov", type=float, default=50.0, help="camera vertical field of view, degrees (--root-motion camera)")
    p.add_argument("--anchor-2d", action=argparse.BooleanOptionalAction, default=True,
                   help="take the arms' and legs' image-plane motion from the 2D keypoints (the lift damps it)")
    p.add_argument("--max-lean", type=float, default=0.0,
                   help="turn the upper body back to at most this forward lean, degrees (0 = off)")
    p.add_argument("--head-up", type=float, default=50.0,
                   help="lift the head to at least this craniovertebral angle, degrees (0 = off)")
    p.add_argument("--smooth", type=float, default=1.5, help="gaussian sigma in frames on the 3D joints, 0 = off")
    a = p.parse_args()

    d = np.load(a.pose2d)
    fps = float(d["fps"])
    i0, i1 = int(round(a.start * fps)), (int(round(a.end * fps)) if a.end else len(d["keypoints"]))
    kp, w, h = clean_2d(d["keypoints"][i0:i1], d["scores"][i0:i1], a.facing), float(d["width"]), float(d["height"])
    # The network is not scale invariant: it was trained on Human3.6M, where the person fills about half of a
    # 1000 px frame. Normalise in a fixed virtual square frame around the person sized like that (fixed for the
    # whole clip, so the person's own motion in the image is kept); the full frame would make a far-away figure tiny.
    height = np.median(kp[:, [15, 16], 1].mean(1) - kp[:, 0, 1]) * 1.1  # nose -> ankles, plus the top of the head
    side = height / 0.5
    center = np.median(kp.reshape(-1, 2), axis=0)
    norm = (kp - center) / side * 2
    if a.track:
        # The person runs towards / away from the camera: the size in the image changes a lot. Follow the person
        # with the virtual frame (centre on the hips, size from the body height, both smoothed); the travel over
        # the floor then comes from the feet (--root-motion), not from the image.
        tall = np.max(kp[:, :, 1], 1) - np.min(kp[:, :, 1], 1)
        tall = gaussian_filter1d(tall, 5.0, mode="nearest") * 1.05
        hip = gaussian_filter1d((kp[:, 11] + kp[:, 12]) / 2, 3.0, axis=0, mode="nearest")
        off = np.median((kp[:, 11] + kp[:, 12]) / 2 - center, axis=0) / side * 2  # where the hips sit in the frame
        norm = (kp - hip[:, None]) / (tall[:, None, None] / 0.5) * 2 + off
        print(f"tracking the person: height {tall.min():.0f}-{tall.max():.0f} px")
    print(f"person ~{height:.0f} px tall of a {w:.0f}x{h:.0f} frame, virtual frame {side:.0f} px")

    model = TemporalModel()
    ck = torch.load(a.weights, map_location="cpu", weights_only=False)
    model.load_state_dict(ck["model_pos"])
    model.eval()
    j = predict(model, norm.astype(np.float32))
    if a.anchor_2d:
        j = anchor_2d(j, kp)
    world, rot = to_world(j, a.pitch, camera_axes=a.root_motion == "camera")
    if a.smooth > 0:
        world = gaussian_filter1d(world, a.smooth, axis=0, mode="nearest")
    # put the lowest ankle on the floor (smoothed so the body does not bob with detection noise)
    if a.max_lean > 0:
        world = limit_lean(world, a.max_lean)
    if a.head_up > 0:
        world = head_up(world, a.head_up)
    if a.root_motion == "feet":
        world = root_motion(world, fps)
    elif a.root_motion == "camera":
        world = world + camera_path(kp, w, h, a.fov, rot, fps)[:, None, :]
    floor = np.minimum(world[:, 3, 2], world[:, 6, 2])
    floor = gaussian_filter1d(floor, 3.0, mode="nearest")
    world[..., 2] -= floor[:, None]
    np.savez(a.out, joints=world.astype(np.float32), fps=d["fps"])
    legs = np.linalg.norm(world[:, 1] - world[:, 2], axis=1) + np.linalg.norm(world[:, 2] - world[:, 3], axis=1)
    print(f"{len(world)} frames, pelvis height {world[:, 0, 2].mean():.2f} m (min {world[:, 0, 2].min():.2f}), "
          f"leg length {legs.mean():.2f} m, wrist z range L {world[:, 13, 2].min():.2f}-{world[:, 13, 2].max():.2f} "
          f"R {world[:, 16, 2].min():.2f}-{world[:, 16, 2].max():.2f}")


if __name__ == "__main__":
    main()
