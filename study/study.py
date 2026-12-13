#!/usr/bin/env python3
"""Xsatlink detection-quality study (Monte Carlo, numpy).

Question: with the SAME decision rule (threshold on the best phase hypothesis), how much
detection quality do 2-bit soft decisions (the xsat.qscore input format) buy over hard
decisions (the xor + cpop baseline), and how far are they from unquantized references?

Channel: QPSK, AWGN, unknown carrier phase in {0, 90, 180, 270} deg, CCSDS ASM 0x1ACFFC1D
mapped to 16 QPSK symbols (bit 2j -> I, bit 2j+1 -> Q, MSB first, bit 0 -> +A).
Detectors, all evaluated on the 4 phase hypotheses (S2 = -S0, S3 = -S1):
  hard   : sign decisions only (what xor + cpop computes)
  soft2  : 2-bit soft decisions, levels {+-1, +-3}, strong if |y| >= tau * A  (xsat.qscore)
  float  : unquantized correlation sum c * y
  massey : Massey's optimum frame-sync rule (unquantized, known SNR), Massey 1972
Metrics:
  Pd at Pfa = 1e-4 per tested position (threshold calibrated on 1e6 marker-free windows;
     randomized at the threshold value for the integer statistics so all detectors run at
     exactly the same Pfa)
  acquisition success: sequential search over a 128-symbol window, first crossing must be the
                       true position with the true phase
"""
import json
import sys
from pathlib import Path

import numpy as np

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / "tests"))
from xsatlink_ref import ASM_CCSDS  # noqa: E402

RNG = np.random.default_rng(20261129)
A = 1.0
C = np.array([1 - 2 * ((ASM_CCSDS >> (31 - k)) & 1) for k in range(32)], dtype=np.int8)
CI, CQ = C[0::2].astype(np.float64), C[1::2].astype(np.float64)


def qpsk(bits):                       # bits (..., 2n) -> complex symbols (..., n)
    b = bits.reshape(*bits.shape[:-1], -1, 2)
    return A * ((1 - 2 * b[..., 0]) + 1j * (1 - 2 * b[..., 1]))


def channel(sym, esn0_db, phase=None):
    sigma = A / np.sqrt(10 ** (esn0_db / 10))            # Es/N0 = 2A^2 / (2 sigma^2)
    if phase is None:
        phase = RNG.integers(0, 4, size=sym.shape[:-1])
    rot = (1j) ** phase
    noise = sigma * (RNG.standard_normal(sym.shape) + 1j * RNG.standard_normal(sym.shape))
    return sym * rot[..., None] + noise, phase, sigma


def quant(y, det, tau):
    if det == "hard":
        return np.sign(y) + (y == 0)
    if det == "soft2":
        return np.where(y < 0, -1.0, 1.0) * np.where(np.abs(y) >= tau * A, 3.0, 1.0)
    return y


def scores(r, det, tau, sigma):
    """r: complex (..., 16) received window. Returns stat (max over h) and argmax h."""
    I, Q = quant(r.real, det, tau), quant(r.imag, det, tau)
    S0 = (CI * I + CQ * Q).sum(-1)
    S1 = (CI * Q - CQ * I).sum(-1)
    S = np.stack([S0, S1, -S0, -S1], -1)
    if det == "massey":
        k = A / sigma ** 2
        corr = -(np.logaddexp(k * r.real, -k * r.real) + np.logaddexp(k * r.imag, -k * r.imag)).sum(-1)
        S = k * S + corr[..., None]                      # same correction for all 4 hypotheses
    return S.max(-1), S.argmax(-1)


def threshold(det, tau, esn0, pfa, n=1_000_000, chunk=200_000):
    """Returns (th, gamma): decide 'marker' if T > th, or T == th with probability gamma.
    For continuous statistics gamma = 1 (plain threshold); for the integer statistics
    (hard, soft2) the randomized test hits the target Pfa exactly, so every detector is
    compared at the same false-alarm rate."""
    vals = []
    for _ in range(n // chunk):
        bits = RNG.integers(0, 2, size=(chunk, 32))
        r, _, sigma = channel(qpsk(bits), esn0)
        vals.append(scores(r, det, tau, sigma)[0])
    v = np.sort(np.concatenate(vals))
    th = v[int(np.ceil((1 - pfa) * len(v)))]
    if det in ("hard", "soft2"):
        above, at = (v > th).mean(), (v == th).mean()
        gamma = float(np.clip((pfa - above) / at, 0, 1)) if at > 0 else 1.0
        return float(th), gamma
    return float(th), 1.0


def decide(T, th, gamma):
    return (T > th) | ((T == th) & (RNG.random(T.shape) < gamma)) if gamma < 1 else (T >= th)


def pd(det, tau, esn0, th, gamma, n=40_000):
    bits = np.tile(np.array([(ASM_CCSDS >> (31 - k)) & 1 for k in range(32)]), (n, 1))
    r, ph, sigma = channel(qpsk(bits), esn0)
    T, h = scores(r, det, tau, sigma)
    return float((decide(T, th, gamma) & (h == ph)).mean())


def acquisition(det, tau, esn0, th, gamma, n=4000, W=128):
    succ = 0
    asm = np.array([(ASM_CCSDS >> (31 - k)) & 1 for k in range(32)])
    for start in range(0, n, 500):
        m = min(500, n - start)
        bits = RNG.integers(0, 2, size=(m, 2 * W))
        off = RNG.integers(0, W - 16 + 1, size=m)
        for i in range(m):
            bits[i, 2 * off[i]:2 * off[i] + 32] = asm
        r, ph, sigma = channel(qpsk(bits), esn0)
        win = np.lib.stride_tricks.sliding_window_view(r, 16, axis=1)       # (m, W-15, 16)
        T, h = scores(win, det, tau, sigma)
        hit = decide(T, th, gamma)
        first = np.where(hit.any(1), hit.argmax(1), -1)
        ok = (first == off) & (h[np.arange(m), np.maximum(first, 0)] == ph)
        succ += int(ok.sum())
    return succ / n


if __name__ == "__main__":
    out = {"esn0_db": [], "pfa_target": 1e-4, "detectors": {}}
    SNRS = [-2, -1, 0, 1, 2, 3, 4, 5, 6, 7, 8]
    # 1) tau sweep at a mid SNR to fix the soft threshold
    taus = [0.25, 0.5, 0.75, 1.0, 1.25]
    sweep = {}
    for tau in taus:
        th, g = threshold("soft2", tau, 2.0, 1e-4)
        sweep[tau] = pd("soft2", tau, 2.0, th, g)
        print(f"tau={tau:4.2f}  Pd@2dB={sweep[tau]:.4f}", flush=True)
    TAU = max(sweep, key=sweep.get)
    out["tau_sweep_at_2dB"] = {str(k): v for k, v in sweep.items()}
    out["tau"] = TAU
    print("chosen tau =", TAU)
    # 2) Pd and acquisition vs Es/N0
    for det in ("hard", "soft2", "float", "massey"):
        out["detectors"][det] = {"pd": [], "acq": [], "gamma": [], "th": []}
    for esn0 in SNRS:
        out["esn0_db"].append(esn0)
        for det in ("hard", "soft2", "float", "massey"):
            th, g = threshold(det, TAU, esn0, 1e-4)
            d = out["detectors"][det]
            d["th"].append(th); d["gamma"].append(g)
            d["pd"].append(pd(det, TAU, esn0, th, g)); d["acq"].append(acquisition(det, TAU, esn0, th, g))
            print(f"{esn0:3d} dB {det:6s} th={th:8.2f} gamma={g:.2f} Pd={d['pd'][-1]:.4f} acq={d['acq'][-1]:.4f}", flush=True)
    Path(__file__).with_name("results.json").write_text(json.dumps(out, indent=1))
