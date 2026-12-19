#!/usr/bin/env python3
"""Figures for the Xsatlink preprint, generated from the package's raw results (data/)."""
import json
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
