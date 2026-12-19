"""
Step 1 of video -> mocap: 2D body keypoints (COCO-17) of one person in every frame of a video segment.

  python pose2d.py <video> <out.npz> [--start S] [--end S] [--device cuda|cpu]

Uses rtmlib (RTMDet person detector + RTMPose-x, ONNX; models download on first run). The person kept in each
frame is the one closest to the previous frame's pick, so other people / balls do not steal the track.
Writes keypoints (T, 17, 2) in pixels, scores (T, 17), fps, width, height. A preview video with the skeleton
drawn is written next to it (<out>_preview.mp4) to eyeball the detection.
"""
import argparse

import cv2
import numpy as np
from rtmlib import Body, draw_skeleton


def main():
    p = argparse.ArgumentParser()
    p.add_argument("video")
    p.add_argument("out")
    p.add_argument("--start", type=float, default=0.0)
    p.add_argument("--end", type=float, default=None)
    p.add_argument("--device", default="cuda")
    a = p.parse_args()

    cap = cv2.VideoCapture(a.video)
    fps = cap.get(cv2.CAP_PROP_FPS)
    w, h = int(cap.get(cv2.CAP_PROP_FRAME_WIDTH)), int(cap.get(cv2.CAP_PROP_FRAME_HEIGHT))
    cap.set(cv2.CAP_PROP_POS_MSEC, a.start * 1000.0)
    model = Body(mode="performance", backend="onnxruntime", device=a.device)
    writer = cv2.VideoWriter(a.out.rsplit(".", 1)[0] + "_preview.mp4", cv2.VideoWriter_fourcc(*"mp4v"), fps, (w, h))

    kps, scs = [], []
    prev_center = None
    t = a.start
    while a.end is None or t < a.end:
        ok, frame = cap.read()
        if not ok:
            break
        k, s = model(frame)  # (N, 17, 2), (N, 17)
        if len(k) == 0:
            kps.append(kps[-1] if kps else np.zeros((17, 2)))
            scs.append(np.zeros(17))
        else:
            centers = np.array([kk[s_ > 0.3].mean(0) if (s_ > 0.3).any() else kk.mean(0) for kk, s_ in zip(k, s)])
            if prev_center is None:
                # first frame: the most confident person
                i = int(np.argmax(s.mean(1)))
            else:
                i = int(np.argmin(np.linalg.norm(centers - prev_center, axis=1)))
            prev_center = centers[i]
            kps.append(k[i])
            scs.append(s[i])
            frame = draw_skeleton(frame, k[i:i + 1], s[i:i + 1], kpt_thr=0.3)
        writer.write(frame)
        t += 1.0 / fps
    writer.release()
    kps, scs = np.array(kps, np.float32), np.array(scs, np.float32)
    np.savez(a.out, keypoints=kps, scores=scs, fps=fps, width=w, height=h)
    print(f"{len(kps)} frames @ {fps:g} fps, mean score {scs.mean():.2f}, low-score frames {(scs.mean(1) < 0.4).sum()}")


if __name__ == "__main__":
    main()
