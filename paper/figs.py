#!/usr/bin/env python3
"""Figures for the Xsatlink preprint, generated from the package's raw results (data/)."""
import json
import re
from pathlib import Path

import numpy as np
import matplotlib
matplotlib.use("Agg")
import matplotlib.pyplot as plt

D = Path(__file__).with_name("data")
plt.rcParams.update({"font.family": "serif", "font.size": 8, "axes.linewidth": 0.6,
                     "xtick.major.width": 0.6, "ytick.major.width": 0.6, "pdf.fonttype": 42})
W = 3.45  # IEEE column width (in)

# ---- Fig. quality ---------------------------------------------------------------------------
R = json.loads((D / "quality_results.json").read_text())
x = np.array(R["esn0_db"], float)
style = [("massey", "Massey optimum (unquantized, known SNR)", "#1F3A93", "d", "-"),
         ("soft2", "2-bit soft, xsat.qscore", "#0B6E4F", "o", "-"),
         ("hard", "hard decisions, xor + cpop", "#555555", "s", "--"),
         ("float", "unquantized plain correlation", "#B07A00", "^", ":")]
fig, ax = plt.subplots(figsize=(W, 2.35))
for k, lab, col, mk, ls in style:
    ax.plot(x, R["detectors"][k]["pd"], ls=ls, marker=mk, ms=3.2, lw=1.1, color=col, label=lab)
ax.set_xlabel(r"$E_s/N_0$ (dB)")
ax.set_ylabel(r"$P_d$ (position and phase)")
ax.set_xlim(-2, 6.2); ax.set_ylim(0.15, 1.01)
ax.grid(alpha=0.25, lw=0.5)
ax.legend(fontsize=6.6, loc="lower right", frameon=False)
fig.tight_layout(pad=0.3)
fig.savefig("fig_quality.pdf")

# ---- Fig. cycles ----------------------------------------------------------------------------
txt = (D / "neorv32_run.txt").read_text()
cyc = {m.group(1): float(m.group(3)) for m in re.finditer(r"BENCH (\w+) (\d+) cycles ([\d.]+) per position", txt)}
order = [("naive", "plain C", "soft"), ("table", "tables (4 KB)", "soft"), ("zbb", "bit-sliced + Zbb", "soft"),
         ("hard", "xor + cpop", "hard"), ("xsat", "xsat.qscore", "soft")]
fig, ax = plt.subplots(figsize=(W, 1.75))
ys = np.arange(len(order))[::-1]
for y, (k, lab, q) in zip(ys, order):
    col = "#0B6E4F" if k == "xsat" else ("#9A9A9A" if q == "hard" else "#C9C9C9")
    ax.barh(y, cyc[k], color=col, edgecolor="#333333", lw=0.4, height=0.62, hatch="///" if q == "hard" else None)
    ax.text(cyc[k] * 1.07, y, f"{cyc[k]:.0f}", va="center", fontsize=7)
ax.set_yticks(ys, [f"{lab}" for _, lab, _ in order])
ax.set_xscale("log"); ax.set_xlim(60, 6000)
ax.set_xlabel("cycles per search position (log scale)")
ax.grid(axis="x", alpha=0.25, lw=0.5, which="both")
for s in ("top", "right"):
    ax.spines[s].set_visible(False)
fig.tight_layout(pad=0.3)
fig.savefig("fig_cycles.pdf")
print({k: cyc[k] for k, *_ in order})
