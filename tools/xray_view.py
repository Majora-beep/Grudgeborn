"""Debug reader for Grudgeborn's X-ray log.

Reads a saved world (the plugin writes the last one to Grudgeborn_lastworld.json next to the SKSE logs) and
prints its X-ray entries; with --html, also draws each entry's stored skeleton pose from the front and the side
with the shot path, a stand-in for the menu's turnable skeleton.

    python tools/xray_view.py "<My Games>/Skyrim Special Edition/SKSE/Grudgeborn_lastworld.json" [--last 20] [--html xray.html]
"""
import argparse
import html
import json
import sys

REGIONS = ["head", "neck", "chest", "abdomen", "pelvis", "left arm", "right arm", "left leg", "right leg", "tail"]
ORGANS = ["none", "brain", "heart", "spine", "throat", "left lung", "right lung", "liver", "stomach", "bowels"]
SEVERITY = ["graze", "light", "serious", "grievous", "mortal", "fatal"]
HUNT = ["none", "clean", "good", "fair", "poor", "lucky", "wounded"]


def pose_of(entry, names):
    p = entry.get("pose", [])
    return [(names[p[i]] if p[i] < len(names) else "?", p[i + 1], p[i + 2], p[i + 3], p[i + 4]) for i in range(0, len(p) - 4, 5)]


def text(e):
    hp = e.get("hp", [0, 0, 0])
    organs = ", ".join(ORGANS[o] for o in e.get("organs", [])) or "-"
    lines = [
        f"#{e['id']} {e.get('target', '?')} ({e.get('kind', '')}) - {e.get('wound', '')}",
        f"  by {e.get('by', '?')}: {e.get('weaponName', '')}, {e.get('dmg', 0):.0f} damage, health {hp[0]:.0f} -> {hp[1]:.0f} of {hp[2]:.0f}"
        + (", killed" if e.get("killed") else "") + (" (dropped by the X-ray)" if e.get("dropped") else ""),
        f"  {REGIONS[e.get('region', 2)]}, {e.get('where', '')} | organs: {organs} | broken: {', '.join(e.get('broken', [])) or '-'}"
        f" | exit: {'yes' if e.get('through') else 'no'} | point from {e.get('src', '?')}",
        f"  verdict: {e.get('verdict', '')} [{SEVERITY[e.get('sev', 1)]}{', ' + HUNT[e.get('hunt', 0)] if e.get('animal') else ''}]",
    ]
    return "\n".join(lines)


def svg_view(entry, bones, axis, size=220):
    """axis 0: front view (x right, z up); axis 1: side view (y forward, z up)."""
    pts = [(b[2] if axis == 0 else b[3], b[4]) for b in bones]
    ent = entry.get("in", [0, 0, 0])
    ext = entry.get("out", [0, 0, 0]) if entry.get("through") else None
    d = entry.get("dir", [0, 0, 0])
    h = lambda v: (v[0] if axis == 0 else v[1], v[2])
    allp = pts + [h(ent)] + ([h(ext)] if ext else [])
    if not allp:
        return ""
    xs, zs = [p[0] for p in allp], [p[1] for p in allp]
    lo_x, hi_x, lo_z, hi_z = min(xs) - 20, max(xs) + 20, min(zs) - 10, max(zs) + 20
    scale = (size - 10) / max(hi_x - lo_x, hi_z - lo_z, 1)
    tx = lambda p: (5 + (p[0] - lo_x) * scale, size - 5 - (p[1] - lo_z) * scale)
    out = [f'<svg width="{size}" height="{size}" style="background:#111;margin:4px">']
    for i, b in enumerate(bones):
        if 0 <= b[1] < len(bones):
            (x1, y1), (x2, y2) = tx(pts[b[1]]), tx(pts[i])
            out.append(f'<line x1="{x1:.1f}" y1="{y1:.1f}" x2="{x2:.1f}" y2="{y2:.1f}" stroke="#ddd" stroke-width="2"/>')
        x, y = tx(pts[i])
        hit = i == entry.get("bone", -1)
        out.append(f'<circle cx="{x:.1f}" cy="{y:.1f}" r="{4 if hit else 2}" fill="{"#fc0" if hit else "#888"}"><title>{html.escape(b[0])}</title></circle>')
    a = h(ent)
    start = (a[0] - h(d)[0] * 40, a[1] - h(d)[1] * 40)
    end = h(ext) if ext else (a[0] + h(d)[0] * 15, a[1] + h(d)[1] * 15)
    (sx, sy), (ax, ay), (ex, ey) = tx(start), tx(a), tx(end)
    out.append(f'<line x1="{sx:.1f}" y1="{sy:.1f}" x2="{ax:.1f}" y2="{ay:.1f}" stroke="#f44" stroke-width="1.5" stroke-dasharray="4 3"/>')
    out.append(f'<line x1="{ax:.1f}" y1="{ay:.1f}" x2="{ex:.1f}" y2="{ey:.1f}" stroke="#f44" stroke-width="2.5"/>')
    out.append(f'<circle cx="{ax:.1f}" cy="{ay:.1f}" r="4" fill="#f44"><title>entry</title></circle>')
    if ext:
        out.append(f'<circle cx="{ex:.1f}" cy="{ey:.1f}" r="4" fill="none" stroke="#f44"><title>exit</title></circle>')
    out.append("</svg>")
    return "".join(out)


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("world", help="a saved world JSON (Grudgeborn_lastworld.json)")
    ap.add_argument("--last", type=int, default=0, help="only the newest N entries")
    ap.add_argument("--html", help="write the skeleton views to this HTML file")
    args = ap.parse_args()
    with open(args.world, encoding="utf-8") as f:
        world = json.load(f)
    xr = world.get("xray", {})
    names, entries = xr.get("names", []), xr.get("entries", [])
    if args.last:
        entries = entries[-args.last:]
    if not entries:
        print("no X-ray entries in this world")
        return 0
    for e in entries:
        print(text(e) + "\n")
    if args.html:
        parts = ["<html><body style='background:#222;color:#eee;font-family:sans-serif'><h2>Grudgeborn X-ray log</h2>"]
        for e in entries:
            bones = pose_of(e, names)
            parts.append(f"<div style='margin:12px 0'><pre>{html.escape(text(e))}</pre>{svg_view(e, bones, 0)}{svg_view(e, bones, 1)}</div>")
        parts.append("</body></html>")
        with open(args.html, "w", encoding="utf-8") as f:
            f.write("".join(parts))
        print(f"wrote {args.html}")
    return 0


if __name__ == "__main__":
    sys.exit(main())
