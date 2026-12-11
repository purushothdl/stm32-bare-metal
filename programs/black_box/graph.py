#!/usr/bin/env python3
"""Fetch a knock from the black box and draw it.

    python3 programs/black_box/graph.py               ask the board for its recording
    python3 programs/black_box/graph.py knock.csv     draw one saved earlier

Quit `make monitor` first: only one program can use the serial port. Saves
knock-<reading>.csv and .html in build/black_box/ and opens the graph. Needs only
Python's standard library. Saving into build/ means `make clean` deletes them.
"""
import csv
import fcntl
import glob
import json
import os
import re
import select
import subprocess
import sys
import termios
import time
from pathlib import Path

REPO = Path(__file__).resolve().parents[2]
OUT = REPO / "build" / "black_box"
SILENCE_S = 3                       # no bytes for this long: give up

ROW = re.compile(r"(\d+)((?:,-?\d+){3}(?:,-?\d+\.\d){3})$")
END = re.compile(r"end: (\d+) readings, knock at (\d+)$")
HEADER = ["reading", "ms", "ax_mg", "ay_mg", "az_mg", "gx_dps", "gy_dps", "gz_dps"]
ACCEL_LIMIT_MG = 15990              # the sensor's range is +-16 g


# ---------- from the board ----------

def open_port(path):
    try:
        fd = os.open(path, os.O_RDWR | os.O_NOCTTY | os.O_NONBLOCK)
        fcntl.ioctl(fd, termios.TIOCEXCL)       # nobody else may open it now
    except OSError as e:
        sys.exit(f"cannot open {path} ({e.strerror}): quit `make monitor` first")
    attr = termios.tcgetattr(fd)
    attr[0] = attr[1] = attr[3] = 0             # raw: no translation, no echo
    attr[2] = termios.CS8 | termios.CREAD | termios.CLOCAL
    attr[4] = attr[5] = termios.B115200
    termios.tcsetattr(fd, termios.TCSANOW, attr)
    termios.tcflush(fd, termios.TCIFLUSH)
    return fd


def lines(fd):
    """Each line the board prints, until it goes quiet."""
    text = b""
    while select.select([fd], [], [], SILENCE_S)[0]:
        chunk = os.read(fd, 4096)
        if not chunk:
            break
        text += chunk
        while b"\n" in text:
            line, text = text.split(b"\n", 1)
            yield line.decode("ascii", "replace").strip()


def send(fd, text):
    """One character at a time: the board's receive buffer is small."""
    for c in text.encode():
        select.select([], [fd], [], 1)
        os.write(fd, bytes([c]))
        time.sleep(0.005)


def fetch():
    ports = glob.glob("/dev/cu.usbmodem*")
    if not ports:
        sys.exit("no /dev/cu.usbmodem* found: is the Nucleo plugged in?")
    fd = open_port(ports[0])
    try:
        send(fd, "\r")                          # end any half-typed line
        time.sleep(0.2)
        termios.tcflush(fd, termios.TCIFLUSH)
        print("dumping, about 8 seconds...")
        send(fd, "dump\r")

        found = []
        for line in lines(fd):
            row = ROW.match(line)
            end = END.match(line)
            if row:
                v = row[2].split(",")[1:]
                found.append([int(row[1])] + [int(a) for a in v[:3]] + [float(g) for g in v[3:]])
            elif end:
                return check(found, int(end[1]), int(end[2]))
            elif "no saved knock" in line:
                sys.exit("the board has no saved knock: tap the sensor, wait 2 s, try again")
    finally:
        os.close(fd)
    sys.exit(f"the board went quiet after {len(found)} readings")


def check(found, sent, knock):
    """The board says how many lines it sent: did they all get here?"""
    if len(found) != sent:
        print(f"WARNING: the board sent {sent} readings, {len(found)} arrived")
    gaps = sum(b[0] != a[0] + 1 for a, b in zip(found, found[1:]))
    if gaps:
        print(f"WARNING: {gaps} gaps in the reading numbers")
    if len(found) == sent and not gaps:
        print(f"{sent} readings, none missing")
    return [[r[0], r[0] - knock] + r[1:] for r in found], knock     # 1 reading = 1 ms


# ---------- files ----------

def save_csv(rows, knock):
    path = OUT / f"knock-{knock}.csv"
    with open(path, "w", newline="") as f:
        w = csv.writer(f)
        w.writerow(HEADER)
        w.writerows(rows)
    return path


def load_csv(path):
    with open(path, newline="") as f:
        data = list(csv.reader(f))
    if not data or data[0] != HEADER or len(data) < 2:
        sys.exit(f"{path} is not a recording saved by this script")
    rows = [[int(v) for v in r[:5]] + [float(v) for v in r[5:]] for r in data[1:]]
    return rows, rows[0][0] - rows[0][1]


def page(rows, knock):
    clipped = sum(any(abs(v) >= ACCEL_LIMIT_MG for v in r[2:5]) for r in rows)
    note = f"{len(rows)} readings, 1 ms apart."
    if clipped:
        note += f" {clipped} reached the sensor's 16 g limit, so the real peak was higher."
    data = {"ms": [r[1] for r in rows],
            "accel": [[r[i] / 1000 for r in rows] for i in (2, 3, 4)],
            "gyro": [[r[i] for r in rows] for i in (5, 6, 7)]}
    return (PAGE.replace("@KNOCK@", str(knock)).replace("@NOTE@", note)
                .replace("@DATA@", json.dumps(data, separators=(",", ":"))))


PAGE = r"""<!DOCTYPE html>
<html lang="en"><head><meta charset="utf-8"><title>Knock @KNOCK@</title>
<style>
:root { color-scheme: light; --bg:#fff; --ink:#191919; --dim:#666; --grid:#e6e6e6;
        --s0:#257de0; --s1:#f47230; --s2:#00b894; }
@media (prefers-color-scheme: dark) {
  :root { color-scheme: dark; --bg:#191919; --ink:#efefef; --dim:#9c9c9c; --grid:#333;
          --s0:#338ced; --s1:#e76624; --s2:#00a888; } }
body { background:var(--bg); color:var(--ink); font:15px system-ui,sans-serif;
       max-width:960px; margin:32px auto; padding:0 16px; }
h1 { font-size:22px; margin:0 0 4px; } h2 { font-size:16px; margin:28px 0 4px; }
p { color:var(--dim); margin:0 0 16px; }
button { font:inherit; color:var(--ink); background:none; border:1px solid var(--grid);
         border-radius:6px; padding:4px 12px; margin-right:6px; cursor:pointer; }
button[aria-pressed=true] { border-color:var(--ink); font-weight:600; }
.key { color:var(--dim); } .key i { display:inline-block; width:16px; height:3px;
       margin:0 6px 4px 0; } .key span { margin-right:16px; }
svg { width:100%; display:block; } svg text { fill:var(--dim); font-size:12px; }
.grid { stroke:var(--grid); } .zero { stroke:var(--dim); stroke-dasharray:4 4; }
.cross { stroke:var(--ink); visibility:hidden; }
.read { color:var(--ink); min-height:1.4em; font-variant-numeric:tabular-nums; }
</style></head><body>
<h1>Knock at reading @KNOCK@</h1><p>@NOTE@</p>
<div id="zoom"></div><div id="charts"></div>
<script>
const D = @DATA@, W = 900, H = 280, L = 60, R = 30, T = 10, B = 40;
const ZOOMS = [["Whole recording", 1000], ["100 ms either side", 100], ["20 ms either side", 20]];
const CHARTS = [["Acceleration (g)", D.accel, 2], ["Rotation (deg/s)", D.gyro, 1]];
const NS = "http://www.w3.org/2000/svg";
let span = 1000;

function add(parent, tag, attrs, text) {
  const e = document.createElementNS(NS, tag);
  for (const k in attrs) e.setAttribute(k, attrs[k]);
  if (text !== undefined) e.textContent = text;
  parent.appendChild(e);
  return e;
}
function ticks(lo, hi, want) {
  const raw = (hi - lo) / want, p = 10 ** Math.floor(Math.log10(raw));
  const step = [1, 2, 5, 10].map(m => m * p).find(s => s >= raw), out = [];
  for (let k = Math.ceil(lo / step); k * step <= hi; k++) out.push(+(k * step).toFixed(6));
  return out;
}
function draw(box, series, digits) {
  const keep = D.ms.map((m, i) => i).filter(i => Math.abs(D.ms[i]) <= span);
  const all = series.flatMap(s => keep.map(i => s[i]));
  let lo = Math.min(0, ...all), hi = Math.max(0, ...all);
  const pad = (hi - lo) * 0.06 || 1; lo -= pad; hi += pad;
  const x = m => L + (m + span) / (2 * span) * (W - L - R);
  const y = v => T + (hi - v) / (hi - lo) * (H - T - B);

  const svg = box.querySelector("svg"), read = box.querySelector(".read");
  svg.replaceChildren();
  for (const v of ticks(lo, hi, 6)) {
    add(svg, "line", {class: "grid", x1: L, x2: W - R, y1: y(v), y2: y(v)});
    add(svg, "text", {x: L - 8, y: y(v) + 4, "text-anchor": "end"}, v);
  }
  for (const m of ticks(-span, span, 10))
    add(svg, "text", {x: x(m), y: H - B + 18, "text-anchor": "middle"}, m);
  add(svg, "text", {x: (L + W - R) / 2, y: H - 4, "text-anchor": "middle"}, "milliseconds from the knock");
  add(svg, "line", {class: "zero", x1: x(0), x2: x(0), y1: T, y2: H - B});
  series.forEach((s, n) => add(svg, "path", {fill: "none", stroke: `var(--s${n})`, "stroke-width": 1.5,
    "stroke-linejoin": "round", d: "M" + keep.map(i => x(D.ms[i]).toFixed(1) + " " + y(s[i]).toFixed(1)).join("L")}));
  const cross = add(svg, "line", {class: "cross", y1: T, y2: H - B});

  svg.onpointermove = e => {
    const r = svg.getBoundingClientRect();
    const m = ((e.clientX - r.left) / r.width * W - L) / (W - L - R) * 2 * span - span;
    const i = keep.reduce((a, b) => Math.abs(D.ms[b] - m) < Math.abs(D.ms[a] - m) ? b : a);
    cross.setAttribute("x1", x(D.ms[i])); cross.setAttribute("x2", x(D.ms[i]));
    cross.style.visibility = "visible";
    read.textContent = `${D.ms[i]} ms:  ` + series.map((s, n) => "XYZ"[n] + " " + s[i].toFixed(digits)).join("   ");
  };
  svg.onpointerleave = () => { cross.style.visibility = "hidden"; read.textContent = "Move the pointer over the graph to read values."; };
  svg.onpointerleave();
}
const boxes = CHARTS.map(([title]) => {
  const box = document.createElement("div");
  box.innerHTML = `<h2>${title}</h2><div class="key">` +
    ["X", "Y", "Z"].map((n, i) => `<span><i style="background:var(--s${i})"></i>${n}</span>`).join("") +
    `</div><svg viewBox="0 0 ${W} ${H}" role="img" aria-label="${title}"></svg><p class="read"></p>`;
  document.getElementById("charts").appendChild(box);
  return box;
});
const buttons = ZOOMS.map(([name, s]) => {
  const b = document.createElement("button");
  b.textContent = name; b.onclick = () => { span = s; redraw(); };
  document.getElementById("zoom").appendChild(b);
  return b;
});
function redraw() {
  buttons.forEach((b, i) => b.setAttribute("aria-pressed", ZOOMS[i][1] === span));
  CHARTS.forEach(([, s, d], i) => draw(boxes[i], s, d));
}
redraw();
</script></body></html>
"""


def main():
    if len(sys.argv) > 2 or sys.argv[1:] in (["-h"], ["--help"]):
        sys.exit(__doc__)
    OUT.mkdir(parents=True, exist_ok=True)
    if len(sys.argv) == 2:
        rows, knock = load_csv(sys.argv[1])
    else:
        rows, knock = fetch()
        print(f"saved {save_csv(rows, knock)}")
    html = OUT / f"knock-{knock}.html"
    html.write_text(page(rows, knock))
    print(f"drew  {html}")
    subprocess.run(["open", str(html)], check=False)


if __name__ == "__main__":
    main()
