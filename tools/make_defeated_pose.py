"""The stance of the defeated in the menu: head bowed, shoulders slumped, arms hanging (user, 2026-12-28, after the
mercenaries page of Assassin's Creed Odyssey). Made here from Skyrim's skeleton alone, joint by joint; no animation of the
game or of a mod is in it. A slow breath of five seconds, looped. Phantasm plays it through its "file:" idle hint
(liveview.cpp), for men and women alike.

    python tools/make_defeated_pose.py <skeleton.hkx> <folder of PyNifly's hkx modules> [out.hkx]

PyNifly (Bad Dog, GPL-3.0) only writes the file; it is neither shipped nor copied here.
"""
import math
import sys

import numpy as np

FPS, SECONDS = 30, 5.0
UP, SIDE = np.array([0, 0, 1.0]), np.array([1.0, 0, 0])  # Skyrim: x to his right, y ahead, z up


def quat(R):
    w = math.sqrt(max(0.0, 1 + R[0, 0] + R[1, 1] + R[2, 2])) / 2
    x = math.sqrt(max(0.0, 1 + R[0, 0] - R[1, 1] - R[2, 2])) / 2
    y = math.sqrt(max(0.0, 1 - R[0, 0] + R[1, 1] - R[2, 2])) / 2
    z = math.sqrt(max(0.0, 1 - R[0, 0] - R[1, 1] + R[2, 2])) / 2
    q = np.array([math.copysign(x, R[2, 1] - R[1, 2]), math.copysign(y, R[0, 2] - R[2, 0]), math.copysign(z, R[1, 0] - R[0, 1]), w])
    return q / np.linalg.norm(q)


def matrix(q):
    x, y, z, w = np.asarray(q, float) / np.linalg.norm(q)
    return np.array([[1 - 2 * (y * y + z * z), 2 * (x * y - z * w), 2 * (x * z + y * w)],
                     [2 * (x * y + z * w), 1 - 2 * (x * x + z * z), 2 * (y * z - x * w)],
                     [2 * (x * z - y * w), 2 * (y * z + x * w), 1 - 2 * (x * x + y * y)]])


def about(axis, deg):
    a = np.asarray(axis, float) / np.linalg.norm(axis)
    s, c = math.sin(math.radians(deg) / 2), math.cos(math.radians(deg) / 2)
    return matrix([*(a * s), c])


def between(a, b):
    a, b = a / np.linalg.norm(a), b / np.linalg.norm(b)
    ax = np.cross(a, b)
    n = np.linalg.norm(ax)
    return np.eye(3) if n < 1e-9 else about(ax, math.degrees(math.atan2(n, float(a @ b))))


class Body:
    def __init__(self, skel):
        self.names, self.parents = skel.bones, skel.parents
        self.t = [np.array(p.translation, float) for p in skel.reference_pose]
        self.r = [matrix(p.rotation) for p in skel.reference_pose]
        self.at = {n: i for i, n in enumerate(skel.bones)}

    def find(self, what):
        return next(i for i, n in enumerate(self.names) if n.startswith("NPC " + what + " ["))

    def world(self, i):
        R, p = self.r[i], self.t[i]
        while (i := self.parents[i]) >= 0:
            R, p = self.r[i] @ R, self.r[i] @ p + self.t[i]
        return R, p

    def turn(self, i, D):  # D in model space; what hangs from the bone goes with it
        P = self.world(self.parents[i])[0]
        self.r[i] = P.T @ D @ P @ self.r[i]

    def aim(self, i, child, to):
        self.turn(i, between(self.world(child)[1] - self.world(i)[1], np.asarray(to, float)))


def pose(skel, breath):
    """breath: -1 out .. 1 in"""
    b = Body(skel)
    f = b.find
    feet = {s: b.world(f(s + " Foot")) for s in "LR"}
    # He stands heavily: a little sunk, hips back, against the weight of the head.
    b.t[f("COM")] = b.t[f("COM")] + np.array([0.6, -1.9, -0.7])
    pitch = lambda bone, deg: b.turn(f(bone), about(SIDE, -deg))  # + is forward
    pitch("Pelvis", 1)
    pitch("Spine", 4)
    pitch("Spine1", 8 - 0.7 * breath)
    pitch("Spine2", 10 - 1.1 * breath)
    pitch("Neck", 22 + 0.5 * breath)
    pitch("Head", 25 + 0.7 * breath)
    b.turn(f("Head"), about(UP, -5))
    for s, side in (("L", -1), ("R", 1)):
        clav, arm, fore, hand = (f(f"{s} {x}") for x in ("Clavicle", "UpperArm", "Forearm", "Hand"))
        b.aim(clav, arm, [side * 1.0, 0.16, -0.24 + 0.02 * breath])   # shoulders dropped and rolled forward
        b.aim(arm, fore, [side * 0.13, -0.01, -1.0])                  # the arms simply hang
        b.aim(fore, hand, [side * 0.0, 0.13 if s == "L" else 0.09, -1.0])
        # the foot stays where it stands: the knee takes up what the hips gave
        thigh, calf, foot = (f(f"{s} {x}") for x in ("Thigh", "Calf", "Foot"))
        R0, ankle = feet[s]
        ankle = ankle + np.array([-side * 3.2, 2.5 if s == "R" else -1.5, 0])
        hip = b.world(thigh)[1]
        a, c = np.linalg.norm(b.t[calf]), np.linalg.norm(b.t[foot])
        d = min(np.linalg.norm(ankle - hip), (a + c) * 0.9995)
        u = (ankle - hip) / np.linalg.norm(ankle - hip)
        k = (a * a + d * d - c * c) / (2 * d)
        ahead = np.array([side * 0.12, 1.0, 0]) - u * (u @ np.array([side * 0.12, 1.0, 0]))
        knee = hip + u * k + ahead / np.linalg.norm(ahead) * math.sqrt(max(0.0, a * a - k * k))
        b.aim(thigh, calf, knee - hip)
        b.aim(calf, foot, ankle - b.world(calf)[1])
        b.r[foot] = b.world(calf)[0].T @ R0
    return b


def main():
    skeleton, modules = sys.argv[1:3]
    out = sys.argv[3] if len(sys.argv) > 3 else "ui/meshes/Grudgeborn/defeated.hkx"
    sys.path.insert(0, modules)
    import anim_skyrim as A
    skel = A.load_skyrim_skeleton(skeleton)
    n = int(FPS * SECONDS) + 1
    tracks = [A.TrackData() for _ in skel.bones]
    last = [None] * len(tracks)
    for k in range(n):
        b = pose(skel, math.sin(2 * math.pi * k / (n - 1)))
        for i, tr in enumerate(tracks):
            q = quat(b.r[i])
            if last[i] is not None and q @ last[i] < 0:
                q = -q
            last[i] = q
            tr.translations.append([float(x) for x in b.t[i]])
            tr.rotations.append([float(x) for x in q])
            tr.scales.append([1.0, 1.0, 1.0])
    anim = A.AnimationData(duration=SECONDS, num_frames=n, num_tracks=len(tracks), frame_duration=1 / FPS, tracks=tracks,
                           bone_names=[""] * len(tracks), track_to_bone_indices=list(range(len(tracks))), original_skeleton_name=skel.name)
    A.write_skyrim_animation(out, anim, ptr_size=8)
    back = A.load_skyrim_animation(out)
    worst = max(1 - abs(float(np.dot(back.tracks[i].rotations[k], tracks[i].rotations[k]))) for i in range(len(tracks)) for k in range(0, n, 10))
    moved = max(float(np.abs(np.array(back.tracks[i].translations[k]) - tracks[i].translations[k]).max()) for i in range(len(tracks)) for k in range(0, n, 10))
    print(f"{out}: {back.num_frames} frames, {back.num_tracks} tracks, {back.duration:.2f} s; read back within {math.degrees(2 * math.acos(max(-1, 1 - worst))):.2f} degrees, {moved:.3f} units")


if __name__ == "__main__":
    main()
