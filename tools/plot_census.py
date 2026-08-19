#!/usr/bin/env python3
"""Render the decision-space figure from committed probe output.

    tools/plot_census.py <probe-A> <label-A> <probe-B> <label-B> <out.svg>

Reads the `issuable_*` histogram and `read_mode_cycles` emitted to stderr by
scheduler/probe2.c and probe3.c, and writes a standalone SVG.

No third-party dependencies: the output must be reproducible from a clean
checkout with nothing but a Python interpreter.
"""
import sys, re

BUCKETS = ["0", "1", "2", "3", "4", "5-7", "8-15", "16-31", "32-63", "64-127", "128+"]

# Categorical slots 1 and 2, light mode. Validated: CVD dE 24.7, normal 33.6,
# both >= 3:1 on the surface.
SERIES = ["#2a78d6", "#eb6834"]
SURFACE, INK, INK2, INK3, GRID = "#fcfcfb", "#0b0b0b", "#52514e", "#7c7a75", "#e6e5e1"
FONT = "ui-sans-serif,-apple-system,'Segoe UI',Roboto,Helvetica,Arial,sans-serif"


def read_probe(path):
    """-> (read_mode_cycles, {bucket: count})"""
    total, hist = None, {}
    with open(path) as f:
        for line in f:
            p = line.split()
            if len(p) < 4 or p[0] != "PROBE":
                continue
            if p[2] == "read_mode_cycles":
                total = int(p[3])
            m = re.match(r"^issuable_(.+)$", p[2])
            if m:
                hist[m.group(1)] = int(p[3])
    if not total:
        sys.exit(f"{path}: no read_mode_cycles line -- is this a probe file?")
    return total, hist


def bar(x0, y, w, h, r):
    """Horizontal bar, square at the baseline, rounded at the data end."""
    r = min(r, max(w, 0.01))
    x1 = x0 + w
    return (f"M{x0:.1f},{y:.1f} H{x1 - r:.1f} Q{x1:.1f},{y:.1f} {x1:.1f},{y + r:.1f} "
            f"V{y + h - r:.1f} Q{x1:.1f},{y + h:.1f} {x1 - r:.1f},{y + h:.1f} H{x0:.1f} Z")


def main():
    if len(sys.argv) != 6:
        sys.exit(__doc__)
    pa, la, pb, lb, out = sys.argv[1:]

    ta, ha = read_probe(pa)
    tb, hb = read_probe(pb)
    pct = lambda h, t: [100.0 * h.get(b, 0) / t for b in BUCKETS]
    A, B = pct(ha, ta), pct(hb, tb)

    # drop buckets with no data in either workload -- an empty row labelled
    # 0.00% reads as a measurement, not as an absent category
    keep = [i for i in range(len(BUCKETS)) if max(A[i], B[i]) > 0]
    labels = [BUCKETS[i] for i in keep]
    A, B = [A[i] for i in keep], [B[i] for i in keep]

    nodec_a, nodec_b = A[0] + A[1], B[0] + B[1]

    W = 880
    L, R, T = 168, 96, 132
    PW = W - L - R
    XMAX = 90.0
    rows = len(labels)
    RH = 30
    BH, GAP = 12, 2
    H = T + rows * RH + 96          # derived, so the footnote can never overflow

    s = [f'<svg xmlns="http://www.w3.org/2000/svg" width="{W}" height="{H}" '
         f'viewBox="0 0 {W} {H}" font-family="{FONT}">',
         f'<rect width="{W}" height="{H}" fill="{SURFACE}"/>']

    s.append(f'<text x="{L}" y="38" font-size="19" font-weight="650" fill="{INK}">'
             f'The scheduler has nothing to decide in {nodec_a:.0f}% of cycles</text>')
    s.append(f'<text x="{L}" y="61" font-size="13" fill="{INK2}">'
             f'Issuable reads per cycle under stock FCFS. Share of read-mode cycles.</text>')

    for i, (lab, col) in enumerate(zip([la, lb], SERIES)):
        x = L + i * 210
        s.append(f'<rect x="{x}" y="{T - 39}" width="11" height="11" rx="2.5" fill="{col}"/>')
        s.append(f'<text x="{x + 17}" y="{T - 29}" font-size="12.5" fill="{INK2}">{lab}</text>')

    for t in range(0, int(XMAX) + 1, 20):
        x = L + PW * t / XMAX
        s.append(f'<line x1="{x:.1f}" y1="{T}" x2="{x:.1f}" y2="{T + rows * RH}" '
                 f'stroke="{GRID}" stroke-width="1"/>')
        s.append(f'<text x="{x:.1f}" y="{T + rows * RH + 20}" font-size="11.5" '
                 f'fill="{INK3}" text-anchor="middle">{t}%</text>')

    for i, b in enumerate(labels):
        y = T + i * RH
        s.append(f'<text x="{L - 14}" y="{y + RH / 2 + 4}" font-size="12.5" fill="{INK2}" '
                 f'text-anchor="end">{b}</text>')
        for j, (vals, col) in enumerate(zip([A, B], SERIES)):
            v = vals[i]
            by = y + (RH - 2 * BH - GAP) / 2 + j * (BH + GAP)
            w = PW * v / XMAX
            if v > 0:
                s.append(f'<path d="{bar(L, by, max(w, 1.2), BH, 4)}" fill="{col}"/>')
            lx = L + max(w, 1.2) + 7
            if v == 0:       txt = "0"
            elif v >= 10:    txt = f"{v:.1f}%"
            elif v >= 0.01:  txt = f"{v:.2f}%"
            else:            txt = "&lt;0.01%"
            s.append(f'<text x="{lx:.1f}" y="{by + BH - 1.5}" font-size="10.5" '
                     f'fill="{INK3}">{txt}</text>')

    s.append(f'<line x1="{L}" y1="{T}" x2="{L}" y2="{T + rows * RH}" '
             f'stroke="{INK3}" stroke-width="1"/>')
    s.append(f'<text x="{L - 14}" y="{T - 12}" font-size="11.5" fill="{INK3}" '
             f'text-anchor="end">issuable</text>')

    fy = T + rows * RH + 48
    s.append(f'<text x="{L}" y="{fy}" font-size="12.5" fill="{INK}">'
             f'<tspan font-weight="650">{nodec_a:.1f}%</tspan> and '
             f'<tspan font-weight="650">{nodec_b:.1f}%</tspan> of read-mode cycles offer '
             f'0 or 1 issuable read — no reordering is possible.</text>')
    s.append(f'<text x="{L}" y="{fy + 19}" font-size="11.5" fill="{INK3}">'
             f'The read queue is not empty: it averages 2.3–2.7 requests and reaches 107 deep. '
             f'DRAM timing, not queue depth, removes the choice.</text>')
    s.append('</svg>')

    with open(out, "w") as f:
        f.write("\n".join(s) + "\n")
    print(f"wrote {out}  ({la}: {nodec_a:.2f}% no-decision, {lb}: {nodec_b:.2f}%)")


if __name__ == "__main__":
    main()
