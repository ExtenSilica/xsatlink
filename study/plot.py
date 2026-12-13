#!/usr/bin/env python3
"""Figure + summary table from study/results.json."""
import json
from pathlib import Path
import numpy as np
import matplotlib
matplotlib.use("Agg")
import matplotlib.pyplot as plt

R = json.loads(Path(__file__).with_name("results.json").read_text())
x = np.array(R["esn0_db"], float)
D = R["detectors"]
style = {"hard": ("hard decisions (xor + cpop)", "#888888", "s"),
         "soft2": ("2-bit soft (xsat.qscore)", "#0B6E4F", "o"),
         "float": ("unquantized correlation", "#C08A00", "^"),
         "massey": ("Massey optimum (unquantized, known SNR)", "#1F3A93", "d")}


def snr_at(det, target):
    y = np.array(D[det]["pd"])
    i = np.argmax(y >= target)
    if y[i] < target or i == 0:
        return float("nan")
    return float(x[i - 1] + (target - y[i - 1]) * (x[i] - x[i - 1]) / (y[i] - y[i - 1]))


fig, ax = plt.subplots(figsize=(6.4, 4.2), dpi=150)
for det in ("hard", "soft2", "float", "massey"):
    lab, col, mk = style[det]
    ax.plot(x, D[det]["pd"], marker=mk, color=col, lw=1.6, ms=4.5, label=lab)
ax.set_xlabel("Es/N0 (dB)")
ax.set_ylabel("Probability of detection (right position and phase)")
ax.set_title("CCSDS ASM, QPSK, unknown phase, Pfa = 1e-4 per position", fontsize=10)
ax.grid(alpha=0.3)
ax.set_ylim(0, 1.02)
ax.legend(fontsize=8, loc="lower right")
fig.tight_layout()
fig.savefig(Path(__file__).with_name("pd_vs_esn0.png"))

lines = ["| Es/N0 (dB) | hard | soft2 (qscore) | float | Massey |", "|---:|---:|---:|---:|---:|"]
for i, e in enumerate(R["esn0_db"]):
    lines.append(f"| {e} | " + " | ".join(f"{D[d]['pd'][i]:.3f}" for d in ("hard", "soft2", "float", "massey")) + " |")
lines.append("")
for t in (0.5, 0.8, 0.9):
    h, s, m = snr_at("hard", t), snr_at("soft2", t), snr_at("massey", t)
    lines.append(f"- Pd = {t}: hard {h:.2f} dB, soft2 {s:.2f} dB (gain {h - s:.2f} dB), Massey {m:.2f} dB (soft2 is {s - m:.2f} dB behind)")
Path(__file__).with_name("summary.md").write_text("\n".join(lines) + "\n")
print("\n".join(lines))
