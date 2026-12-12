"""Offline reference only: audit authored terrain and calculate diagram probes."""
import argparse
import json
import math
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
DIAGRAMS = ROOT / "data/collisions/public-mob-diagrams.json"
ANGLES = (0, 30, 36, 45, 60, 72, 90, 110, 144, 180, 216, 270, 315, 330)


def read_mobs():
    return {r["id"]: r for r in json.loads(DIAGRAMS.read_text())["mobs"]}


def dot(a, b):
    return a[0] * b[0] + a[1] * b[1]


def cross(a, b):
    return a[0] * b[1] - a[1] * b[0]


def ray_reach(parts, angle, petal_ratio):
    """Last intersection with a positive ray, for an approach from far away.

    Expand every primitive by the petal radius and intersect its endpoint
    circles and two side lines. This is a hypothesis in diagram-relative
    coordinates, not a server measurement. Does not smooth, sample or assume
    a star-convex union.
    """
    ray = math.cos(angle), math.sin(angle)
    hits = []
    for ax, ay, bx, by, r in parts:
        radius = r + petal_ratio
        for center in ((ax, ay), (bx, by)):
            q = radius**2 - cross(ray, center)**2
            if q >= 0:
                far = dot(ray, center) + math.sqrt(q)
                if far >= 0:
                    hits.append(far)
        segment = bx - ax, by - ay
        length = math.hypot(*segment)
        determinant = cross(ray, segment)
        if length == 0 or abs(determinant) < 1e-14 * length:
            continue
        for sign in (-1, 1):
            start = (ax - sign * radius * segment[1] / length,
                     ay + sign * radius * segment[0] / length)
            r = cross(start, segment) / determinant
            s = cross(start, ray) / determinant
            if r >= 0 and 0 <= s <= 1:
                hits.append(r)
    return max(hits, default=None)


def collision_changes(old, new):
    """Separate resource art-path edits from the authored tile colliders."""
    a, b = ({row["id"]: row for row in src.get("tiles", [])} for src in (old, new))
    art, nonimage, collision = [], [], []
    for n in sorted(a.keys() | b.keys()):
        x, y = a.get(n), b.get(n)
        if x == y:
            continue
        x_body, y_body = [{k: v for k, v in val.items() if k != "image"}
                          if val is not None else None for val in (x, y)]
        (art if x_body == y_body else nonimage).append(n)
        if (x or {}).get("objectgroup") != (y or {}).get("objectgroup"):
            collision.append(n)
    return {"imageOnlyIds": art, "nonImageChangedIds": nonimage,
            "collisionObjectChangedIds": collision,
            "otherKeys": sorted(k for k in (old.keys() | new.keys()) - {"tiles"}
                                if old.get(k) != new.get(k))}


def terrain_report(old, new):
    roots = [Path(old), Path(new)]
    groups = []
    for root in roots:
        assets = list(root.glob("maps/**/*.tmj")) + list(root.glob("tiles/**/*.tsj"))
        groups.append({str(path.relative_to(root)): path.read_bytes() for path in assets})
    a, b = groups
    if not a or not b:
        raise ValueError("Expected extracted maps/ and tiles/ in both snapshot roots")
    files, changed_layers = [], []
    for path in sorted(a.keys() | b.keys()):
        raw_a, raw_b = a.get(path), b.get(path)
        row = {"path": path, "sameBytes": raw_a == raw_b}
        files.append(row)
        if raw_a is None or raw_b is None:
            row["status"] = "added" if raw_a is None else "removed"
            continue
        x, y = json.loads(raw_a), json.loads(raw_b)
        row["sameJson"] = x == y
        if x != y and path.endswith(".tsj"):
            row["tileDiff"] = collision_changes(x, y)
        if x != y and path.endswith(".tmj"):
            changed_layers.append(path)
    return {"files": files, "changedMapDocuments": changed_layers}


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    subs = parser.add_subparsers(dest="command", required=True)
    rays = subs.add_parser("rays")
    rays.add_argument("ids", type=int, nargs="+")
    rays.add_argument("--petal-ratio", type=float, default=0)
    terrain = subs.add_parser("terrain")
    terrain.add_argument("old_embedded")
    terrain.add_argument("new_embedded")
    args = parser.parse_args()
    if args.command == "terrain":
        out = terrain_report(args.old_embedded, args.new_embedded)
    else:
        if not math.isfinite(args.petal_ratio) or args.petal_ratio < 0:
            parser.error("petal ratio must be finite and nonnegative")
        rows, mobs = [], read_mobs()
        for n in args.ids:
            if n not in mobs:
                parser.error(f"mob ID {n} has no noncircular diagram in the frozen table")
            mob = mobs[n]
            contacts = [ray_reach(mob["parts"], math.radians(deg), args.petal_ratio)
                        for deg in ANGLES]
            rows.append({"id": n, "sid": mob["sid"], "svgSha256": mob["svgSha256"],
                         "outerIntersectionByAngle": dict(zip(ANGLES, contacts))})
        out = {"units": "diagram-normalized candidate radius, not verified world units",
               "staticAssumption": "same pose, angle in SVG x-right/y-down frame",
               "petalRatio": args.petal_ratio, "mobs": rows}
    print(json.dumps(out, indent=2))


if __name__ == "__main__":
    main()
