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


def to_world(j, pitch=None):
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
    fwd = np.cross(side, up)  # left x up = forward for a right-handed frame with x = right
    fwd -= up * fwd.dot(up)
    fwd /= np.linalg.norm(fwd)
    right = np.cross(fwd, up)
    rot = np.stack([right, fwd, up])  # rows: world x, y, z
    w = (j - j[:, :1]) @ rot.T
    return w


def main():
    p = argparse.ArgumentParser()
    p.add_argument("pose2d")
    p.add_argument("weights")
    p.add_argument("out")
    p.add_argument("--pitch", type=float, default=None, help="degrees the camera looks down at the person")
    p.add_argument("--facing", choices=["away", "towards"], default=None,
                   help="the video shows the person always from the back (away) or the front: fixes depth flips")
    p.add_argument("--smooth", type=float, default=1.5, help="gaussian sigma in frames on the 3D joints, 0 = off")
    a = p.parse_args()

    d = np.load(a.pose2d)
    kp, w, h = clean_2d(d["keypoints"], d["scores"], a.facing), float(d["width"]), float(d["height"])
    # The network is not scale invariant: it was trained on Human3.6M, where the person fills about half of a
    # 1000 px frame. Normalise in a fixed virtual square frame around the person sized like that (fixed for the
    # whole clip, so the person's own motion in the image is kept); the full frame would make a far-away figure tiny.
    height = np.median(kp[:, [15, 16], 1].mean(1) - kp[:, 0, 1]) * 1.1  # nose -> ankles, plus the top of the head
    side = height / 0.5
    center = np.median(kp.reshape(-1, 2), axis=0)
    norm = (kp - center) / side * 2
    print(f"person ~{height:.0f} px tall of a {w:.0f}x{h:.0f} frame, virtual frame {side:.0f} px")

    model = TemporalModel()
    ck = torch.load(a.weights, map_location="cpu", weights_only=False)
    model.load_state_dict(ck["model_pos"])
    model.eval()
    j = predict(model, norm.astype(np.float32))
    world = to_world(j, a.pitch)
    if a.smooth > 0:
        world = gaussian_filter1d(world, a.smooth, axis=0, mode="nearest")
    # put the lowest ankle on the floor (smoothed so the body does not bob with detection noise)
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
