"""Merge the raw benchmark JSON into bench/results.json (+ web/public/bench/results.json, which
the UI's benchmark view reads) and draw bench/plots/*.svg. Standard library only.

usage: python bench/make_results.py raw-main.json raw-nopool.json
Notes (one paragraph per workload / comparison) come from bench/notes.json.
"""
import datetime
import json
import math
import pathlib
import platform
import sys

ROOT = pathlib.Path(__file__).resolve().parent.parent
main, nopool = (json.loads(pathlib.Path(p).read_text()) for p in sys.argv[1:3])
notes = json.loads((ROOT / "bench" / "notes.json").read_text())

by_name = {w["name"]: w for w in main["workloads"]}
no_pool = {w["name"]: w for w in nopool["workloads"]}
workloads = [by_name[n] for n in ("uniform", "cancel_heavy", "bursty", "wide_book")]
for base in ("uniform", "cancel_heavy"):
    pool = dict(next(s for s in by_name[base]["structures"] if s["name"] == "rb_tree"), name="object_pool")
    workloads.append({
        "name": f"pool_{base}",
        "description": f"Object pool vs plain new/delete for orders and price levels, RB-tree book, {base} workload "
                       "(new_delete = separate build with ES_NO_POOL).",
        "structures": [pool, no_pool[base]["structures"][0]],
    })
workloads += [by_name["fok_narrow"], by_name["fok_wide"]]

missing = [w["name"] for w in workloads if w["name"] not in notes]
if missing:
    sys.exit(f"bench/notes.json has no note for: {missing}")

results = {
    "generated": datetime.date.today().isoformat(),
    "machine": f'{main["machine"].split(", ")[0]}, {platform.system()} {platform.release()} '
               f'(build {platform.version()}), {main["machine"].split(", ", 1)[1]}',
    "workloads": workloads,
    "notes": notes,
}
text = json.dumps(results, indent=2) + "\n"
for out in (ROOT / "bench" / "results.json", ROOT / "web" / "public" / "bench" / "results.json"):
    out.parent.mkdir(parents=True, exist_ok=True)
    out.write_text(text, newline=chr(10))

# ---- SVG plots: per workload, latency percentiles (log scale) + throughput -----------------
COLORS = {"p50": "#4e79a7", "p99": "#f28e2b", "p999": "#e15759"}
W, H, PAD = 760, 300, 50


def bars_svg(w):
    names = [s["name"] for s in w["structures"]]
    out = [f'<svg xmlns="http://www.w3.org/2000/svg" width="{W}" height="{H}" font-family="sans-serif" font-size="12">',
           f'<rect width="{W}" height="{H}" fill="white"/>',
           f'<text x="{W/2}" y="18" text-anchor="middle" font-size="14" font-weight="bold">{w["name"]}</text>']
    # left panel: latency, log10 scale
    lx, lw, top, bot = PAD, 400, 40, H - 40
    vals = [s[k] for s in w["structures"] for k in COLORS]
    lo, hi = math.floor(math.log10(min(vals))), math.ceil(math.log10(max(vals)))
    hi = max(hi, lo + 1)
    y = lambda v: bot - (math.log10(v) - lo) / (hi - lo) * (bot - top)
    for e in range(lo, hi + 1):
        out.append(f'<line x1="{lx}" x2="{lx+lw}" y1="{y(10**e):.1f}" y2="{y(10**e):.1f}" stroke="#ddd"/>')
        out.append(f'<text x="{lx-4}" y="{y(10**e)+4:.1f}" text-anchor="end">{10**e:g}</text>')
    out.append(f'<text x="12" y="{(top+bot)/2}" transform="rotate(-90 12 {(top+bot)/2})" text-anchor="middle">latency, ns (log)</text>')
    gw = lw / len(names)
    bw = gw / 4
    for i, s in enumerate(w["structures"]):
        for j, k in enumerate(COLORS):
            x = lx + i * gw + bw * (j + 0.5)
            out.append(f'<rect x="{x:.1f}" y="{y(s[k]):.1f}" width="{bw*0.9:.1f}" height="{bot-y(s[k]):.1f}" fill="{COLORS[k]}">'
                       f'<title>{s["name"]} {k}: {s[k]:.0f} ns</title></rect>')
        out.append(f'<text x="{lx+i*gw+gw/2:.1f}" y="{bot+16}" text-anchor="middle">{s["name"]}</text>')
    for j, k in enumerate(COLORS):
        out.append(f'<rect x="{lx+j*70}" y="{H-14}" width="10" height="10" fill="{COLORS[k]}"/>'
                   f'<text x="{lx+j*70+14}" y="{H-5}">{k.replace("p999", "p99.9")}</text>')
    # right panel: throughput, linear
    rx, rw = lx + lw + 70, W - (lx + lw + 70) - 20
    tmax = max(s["throughput"] for s in w["structures"]) * 1.15
    ty = lambda v: bot - v / tmax * (bot - top)
    out.append(f'<text x="{rx+rw/2}" y="{top-6}" text-anchor="middle">throughput, M msgs/s</text>')
    out.append(f'<line x1="{rx}" x2="{rx+rw}" y1="{bot}" y2="{bot}" stroke="#999"/>')
    tw = rw / len(names)
    for i, s in enumerate(w["structures"]):
        x = rx + i * tw + tw * 0.15
        out.append(f'<rect x="{x:.1f}" y="{ty(s["throughput"]):.1f}" width="{tw*0.7:.1f}" height="{bot-ty(s["throughput"]):.1f}" fill="#59a14f"/>')
        out.append(f'<text x="{x+tw*0.35:.1f}" y="{ty(s["throughput"])-4:.1f}" text-anchor="middle">{s["throughput"]/1e6:.2f}</text>')
        out.append(f'<text x="{x+tw*0.35:.1f}" y="{bot+16}" text-anchor="middle" font-size="11">{s["name"]}</text>')
    out.append("</svg>")
    return "\n".join(out) + "\n"


plots = ROOT / "bench" / "plots"
plots.mkdir(exist_ok=True)
for w in workloads:
    (plots / f'{w["name"]}.svg').write_text(bars_svg(w), newline=chr(10))
print(f"wrote bench/results.json, web/public/bench/results.json and {len(workloads)} plots in bench/plots/")
