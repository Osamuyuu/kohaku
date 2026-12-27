"""Measurements of the built Kohaku plug-in, hosted by KohakuHost (synthetic signals only).

usage: python tests/check_kohaku.py <KohakuHost executable> <Kohaku.vst3 | Kohaku.component> <work dir>
exit code 0 = every check passes

Every signal is rendered through the real plug-in in KohakuHost batches, then measured here:
  C  the compressor and the limiter: static curve, knee, ratios, limiter, attack and recovery times, automatic
     recovery, stereo link, make-up gain, switching without clicks, robustness, sample rates
  S  the saturation: frequency response, class A and transformer harmonics against level, frequency and Drive,
     aliasing, sample rates, SAT and Drive switching, infrasonic content, denormals, intermodulation
  K  the plug-in as a whole: latency, bypass, Mix, state, 64-bit, mono, tail, parameter texts, editor, speed
Levels are sine peaks in dBFS (a full-scale sine = +22 dBu). The tests and their limits are those of the design.
"""
import math
import os
import subprocess
import sys

import numpy as np
import soundfile as sf
from scipy.signal import butter, hilbert, sosfilt, sosfiltfilt

HOST, PLUGIN, WORK = (os.path.abspath(a) for a in sys.argv[1:4])
os.makedirs(WORK, exist_ok=True)
sys.stdout.reconfigure(errors="backslashreplace")      # (K8 names texts that a system's code page may not have)

# An Audio Unit differs from the VST3 in ways that are the format's, not the plug-in's: JUCE's Audio Unit hosting
# has no 64-bit processing (those renders use 32-bit there, the VST3 run covers 64-bit) and an Audio Unit lists its
# parameters in another order (they are set by name here).
IS_AU = PLUGIN.rstrip("/\\").lower().endswith(".component")
fails = 0


def check(what, ok, detail=""):
    global fails
    fails += 0 if ok else 1
    print(f"[{'OK  ' if ok else 'FAIL'}] {what}" + (f"  ({detail})" if detail else ""), flush=True)


def db(v):
    return 20.0 * math.log10(max(float(v), 1e-300))


# ------------------------------------------------------------------ parameters (normalised: the same in every format)
THRESH = [-42.0 + 2.0 * i for i in range(16)]
RATIOS = [1.5, 2.0, 3.0, 4.0, 6.0]
LEVELS = [-18.0 + 0.5 * i for i in range(23)]
COMP_REC_MS = [100.0, 400.0, 800.0, 1500.0]
LIM_REC_MS = [50.0, 100.0, 200.0, 800.0]
A1, A2 = 4, 5
FAST, SLOW = 0, 1

NAMES = dict(compIn="Comp In", thresh="Comp Threshold", ratio="Comp Ratio", cattack="Comp Attack", crec="Comp Recovery",
             gain="Comp Gain", limIn="Limit In", level="Limit Level", lattack="Limit Attack", lrec="Limit Recovery",
             link="Link", drive="Drive", sat="Saturation", mix="Mix", output="Output", bypass="Bypass")
STEPS = dict(thresh=16, ratio=5, cattack=2, crec=6, gain=11, level=23, lattack=2, lrec=6)
DEFAULTS = dict(compIn=1, thresh=12, ratio=1, cattack=SLOW, crec=A1, gain=0, limIn=0, level=22, lattack=FAST, lrec=A1,
                link=1, drive=0.0, sat=1, mix=100.0, output=0.0, bypass=0)


def norm(key, v):
    if key in STEPS:
        return v / (STEPS[key] - 1)
    if key == "drive":
        return (v + 12.0) / 30.0
    if key == "mix":
        return v / 100.0
    if key == "output":
        return (v + 12.0) / 24.0
    return 1.0 if v else 0.0


def par(**kw):
    """Every parameter, as normalised values: the defaults of the design unless given."""
    v = dict(DEFAULTS)
    for k, x in kw.items():
        assert k in v, k
        v[k] = x
    return [f"{NAMES[k]}=@{norm(k, x):.9f}" for k, x in v.items()]


def comp_only(**kw):
    """The compressor alone, the saturation off (bridge linear): the C tests."""
    base = dict(sat=0, limIn=0, cattack=FAST)
    base.update(kw)
    return par(**base)


def sat_only(**kw):
    """The saturation alone (compressor and limiter off): the S tests."""
    base = dict(compIn=0, limIn=0)
    base.update(kw)
    return par(**base)


def change(t, key, v):
    return ["--change", f"{t}", f"{NAMES[key]}=@{norm(key, v):.9f}"]


# ------------------------------------------------------------------ the batch
jobs, results, texts, secms = [], {}, {}, {}


def render(tag, x, fs, p, extra=()):
    tag = f"{len(jobs):04d}_{tag}"
    x = np.asarray(x, dtype=np.float32)
    sf.write(os.path.join(WORK, tag + "_in.wav"), x, fs, subtype="FLOAT")
    jobs.append((tag, [os.path.join(WORK, tag + "_in.wav"), os.path.join(WORK, tag + "_out.wav"), *p, *map(str, extra)]))
    return len(jobs) - 1


def out(k):
    y, _ = sf.read(os.path.join(WORK, jobs[k][0] + "_out.wav"), dtype="float64", always_2d=True)
    return y


def inp(k):
    x, _ = sf.read(os.path.join(WORK, jobs[k][0] + "_in.wav"), dtype="float64", always_2d=True)
    return x


def result(k):
    return results.get(k, {})


def run_batch(first=0, label="host rendered"):
    path = os.path.join(WORK, f"jobs_{first}.txt")
    with open(path, "w", encoding="utf-8") as f:
        for _, args in jobs[first:]:
            f.write("\t".join(args) + "\n")
    r = subprocess.run([HOST, PLUGIN, "--batch", path], capture_output=True, text=True, timeout=7200,
                       encoding="utf-8", errors="replace")
    k = -1
    for line in r.stdout.splitlines():
        if line.startswith("format:"):
            print(line, flush=True)
        if line.startswith("JOB "):
            k = first + int(line.split(":")[0][4:])
        elif line.startswith("RESULT ") and k >= 0:
            results[k] = dict(kv.split("=", 1) for kv in line.split()[1:] if "=" in kv)
        elif line.startswith("TEXT ") and k >= 0:
            name, given, got = line[5:].split("|", 2)
            texts[(k, name, given)] = got
        elif line.startswith("SECMS ") and k >= 0:
            secms[k] = [float(v) for v in line[6:].split(",") if v]
        elif "NO SUCH PARAMETER" in line or "FAILED" in line or "mismatch" in line or "editor:" in line:
            print("host:", line, flush=True)
    done = sum(1 for k in range(first, len(jobs)) if "latency" in results.get(k, {}))
    n = len(jobs) - first
    check(f"{label} all {n} jobs", r.returncode == 0 and done == n,
          f"{done} done, exit code {r.returncode}" + ("" if r.returncode == 0 else " | " + r.stdout[-600:] + r.stderr[-400:]))
    return done == n


# ------------------------------------------------------------------ signals and measurements
def sine(fs, f, seconds, level_db):
    t = np.arange(int(round(fs * seconds))) / fs
    return 10.0 ** (level_db / 20.0) * np.sin(2 * np.pi * f * t)


def harm(y, fs, f, nh=10, seconds=1.0):
    """Coherent DFT over the last `seconds` (whole cycles), mean removed: (H1, [H2..Hnh] in dBc, THD)."""
    n = int(round(fs * seconds))
    seg = np.asarray(y[-n:], dtype=np.float64)
    seg = seg - seg.mean()
    t = np.arange(n) / fs
    a = [2.0 * abs(np.dot(seg, np.exp(-2j * np.pi * k * f * t))) / n for k in range(1, nh + 1)]
    rel = [db(v / a[0]) for v in a[1:]]
    thd = math.sqrt(sum(v * v for v in a[1:])) / a[0]
    return a[0], rel, thd


def level(y, fs, f, seconds=1.0, end=None):
    """Level (dBFS, sine peak) of the component at f over `seconds` ending at sample `end` (default: the end)."""
    y = np.asarray(y, dtype=np.float64)
    if end is not None:
        y = y[:end]
    n = int(round(fs * seconds))
    seg = y[-n:]
    t = np.arange(n) / fs
    return db(2.0 * abs(np.dot(seg, np.exp(-2j * np.pi * f * t))) / n)


def envelope_db(y):
    return 20.0 * np.log10(np.maximum(np.abs(hilbert(np.asarray(y, dtype=np.float64))), 1e-12))


def static_gr(excess, ratio, knee=5.0):
    c = 1.0 - 1.0 / ratio
    if excess <= 0:
        return 0.0
    if excess < knee:
        return c * excess * excess / (2.0 * knee)
    return c * (excess - knee / 2.0)


def step_max(y, a, b):
    return float(np.max(np.abs(np.diff(np.asarray(y[a:b], dtype=np.float64)))))


FS = 48000

# ======================================================================================= A. compressor and limiter
# C1 static curve (Fast attack, the limiter off, no make-up, bridge linear)
c1 = []
for rec in (3, 1, 0):
    for ti in (0, 6, 12, 15):
        for r in range(5):
            for ex in (2.0, 5.0, 10.0, 20.0):
                lv = THRESH[ti] + ex
                if lv > -4.0:
                    continue
                c1.append((rec, ti, r, ex, lv, render(f"c1_{rec}_{ti}_{r}_{int(ex)}", sine(FS, 1000, 3.0, lv), FS,
                                                      comp_only(thresh=ti, ratio=r, crec=rec))))
# C2 below the threshold
c2 = render("c2", sine(FS, 1000, 3.0, -32.0), FS, comp_only(thresh=6, ratio=3, crec=3))
# C3 knee: 4:1, T -30, 1500 ms
c3 = {lv: render(f"c3_{lv}", sine(FS, 1000, 3.0, lv), FS, comp_only(thresh=6, ratio=3, crec=3)) for lv in (-40.0, -32.0, -24.0, -22.0, -27.5)}


# C4 ratios: 100 ms recovery, T -42, 1 kHz -22 then -12 dBFS (2 s each)
def c4_signal(fs):
    return np.concatenate([sine(fs, 1000, 2.0, -22.0), sine(fs, 1000, 2.0, -12.0)])


c4 = {r: render(f"c4_{r}", c4_signal(FS), FS, comp_only(thresh=0, ratio=r, crec=0)) for r in range(5)}


# C5 limiter (compressor off, Fast)
def lim_only(**kw):
    base = dict(sat=0, compIn=0, limIn=1, lattack=FAST, lrec=0)
    base.update(kw)
    return par(**base)


c5a = render("c5a", sine(FS, 1000, 3.0, -2.0), FS, lim_only(level=8))
c5b = render("c5b", sine(FS, 1000, 3.0, -12.0), FS, lim_only(level=8))
c5c = render("c5c", sine(FS, 1000, 3.0, -6.0), FS, lim_only(level=0))
c5d = render("c5d", sine(FS, 1000, 3.0, 5.0), FS, lim_only(level=22))


# C6 attack (the hardware's definition: a 10 dB step at 1 kHz, the time until the output is within 1 dB of its final value)
def step_signal(fs, before, after, t_step=1.0, total=1.6):
    t = np.arange(int(round(fs * total))) / fs
    a = np.where(t < t_step, 10.0 ** (before / 20.0), 10.0 ** (after / 20.0))
    return a * np.sin(2 * np.pi * 1000 * t)


c6_lim = {(att, rec): render(f"c6l_{att}_{rec}", step_signal(FS, -12.0, -2.0), FS, lim_only(level=12, lattack=att, lrec=rec))
          for att in (FAST, SLOW) for rec in (0, 2, 3)}
c6_comp = {(att, rec, r): render(f"c6c_{att}_{rec}_{r}", step_signal(FS, -22.0, -12.0), FS,
                                 comp_only(thresh=5, ratio=r, cattack=att, crec=rec))
           for att in (FAST, SLOW) for rec in (1, 0, 3) for r in range(5)}


def attack_ms(k, fs, t_step=1.0):
    y = out(k)[:, 0]
    lat = int(result(k).get("latency", 0))
    e = envelope_db(y)
    s = int(round(t_step * fs)) + lat
    final = float(np.median(e[s + int(0.2 * fs):s + int(0.4 * fs)]))
    seg = e[s:s + int(0.2 * fs)]
    above = np.where(seg > final + 1.0)[0]
    if len(above) == 0:
        return 0.0
    return (above[-1] + 1) / fs * 1000.0


# C7 the Slow attack's 100 Hz high-pass in the side chain
c7 = {(f, att): render(f"c7_{f}_{att}", sine(FS, f, 4.0 if f < 200 else 3.0, -22.0), FS, comp_only(thresh=0, ratio=3, crec=3, cattack=att))
      for f in (40, 1000) for att in (FAST, SLOW)}

# C8 fixed recovery times; C9 automatic recovery: a 5 kHz pilot under the threshold shows the gain reduction
PILOT_DB = -52.0


def burst_signal(fs, burst_db, burst_s, after_s, pre_s=0.5):
    n = int(round(fs * (pre_s + burst_s + after_s)))
    t = np.arange(n) / fs
    pilot = 10.0 ** (PILOT_DB / 20.0) * np.sin(2 * np.pi * 5000 * t)
    gate = ((t >= pre_s) & (t < pre_s + burst_s)).astype(np.float64)
    ramp = int(0.002 * fs)                     # 2 ms raised-cosine ends: no click into the pilot's band
    i0, i1 = int(round(pre_s * fs)), int(round((pre_s + burst_s) * fs))
    w = 0.5 - 0.5 * np.cos(np.pi * np.arange(ramp) / ramp)
    gate[i0:i0 + ramp] = w
    gate[i1 - ramp:i1] = w[::-1]
    burst = 10.0 ** (burst_db / 20.0) * np.sin(2 * np.pi * 1000 * t) * gate
    return pilot + burst


def gr_curve(k, fs, pre_s=0.5):
    """Gain reduction (dB) over time, read from the 5 kHz pilot, aligned to the input (latency removed)."""
    y = out(k)[:, 0]
    lat = int(result(k).get("latency", 0))
    y = y[lat:]
    sos = butter(4, [4200, 5800], "bandpass", fs=fs, output="sos")
    p = sosfiltfilt(sos, y)
    e = envelope_db(p)
    ref = float(np.median(e[int(0.15 * fs):int((pre_s - 0.05) * fs)]))
    return ref - e


def recovery_times(k, fs, burst_s, pre_s=0.5):
    g = gr_curve(k, fs, pre_s)
    t0 = int(round((pre_s + burst_s + 0.005) * fs))
    g0 = float(np.mean(g[t0 - 24:t0 + 24]))
    below = np.where(g[t0:] <= 0.37 * g0)[0]
    t37 = below[0] / fs if len(below) else float("inf")
    return g, t0, g0, t37


c8_comp = {rec: render(f"c8c_{rec}", burst_signal(FS, -12.0, 1.0, 2.5 * COMP_REC_MS[rec] / 1000 + 0.6), FS,
                       comp_only(thresh=5, ratio=3, crec=rec)) for rec in range(4)}
c8_lim = {rec: render(f"c8l_{rec}", burst_signal(FS, -6.0, 1.0, 2.5 * LIM_REC_MS[rec] / 1000 + 0.6), FS,
                      lim_only(level=0, lrec=rec)) for rec in range(4)}
c9 = {}
for sec in ("comp", "lim"):
    for rec in (A1, A2):
        for burst in (0.02, 3.0):
            p = comp_only(thresh=5, ratio=3, crec=rec) if sec == "comp" else lim_only(level=0, lrec=rec)
            c9[(sec, rec, burst)] = render(f"c9_{sec}_{rec}_{int(burst * 1000)}",
                                           burst_signal(FS, -12.0 if sec == "comp" else -6.0, burst, 7.0), FS, p)

# C10 stereo link: L -12, R -40 dBFS (T -32, 4:1)
c10 = {ln: render(f"c10_{ln}", np.stack([sine(FS, 1000, 3.0, -12.0), sine(FS, 1000, 3.0, -40.0)], 1), FS,
                  comp_only(thresh=5, ratio=3, crec=3, link=ln)) for ln in (1, 0)}

# C11 make-up gain
c11 = {g: render(f"c11_{g}", sine(FS, 1000, 3.0, -40.0), FS, comp_only(thresh=15, gain=g)) for g in range(11)}
c11_off = render("c11_off", sine(FS, 1000, 3.0, -40.0), FS, comp_only(compIn=0, thresh=15, gain=10))
c11_lim = {g: render(f"c11l_{g}", sine(FS, 1000, 3.0, -16.0), FS, comp_only(thresh=15, gain=g, limIn=1, level=0, lrec=0))
           for g in (0, 2)}

# C12 switching without clicks: 100 Hz -12 dBFS (L) / -18 dBFS (R), T -30, 2:1; one control switched at t = 2 s.
# (The compressor brings L to about -18 dBFS, where the limiter at LEVEL -18 changes nothing: its reduction stays
#  under the compressor's. The limiter cases add GAIN +6 so that it is at work, and each must change the output,
#  or it would test nothing.)
base12 = dict(thresh=6, ratio=1, crec=A1)
c12_sig = np.stack([sine(FS, 100, 3.0, -12.0), sine(FS, 100, 3.0, -18.0)], 1)
c12_cases = [
    ("Comp In on -> off", dict(), "compIn", 0),
    ("Comp In on -> off, GAIN +6", dict(gain=3), "compIn", 0),
    ("Comp In off -> on, GAIN +6", dict(gain=3, compIn=0), "compIn", 1),
    ("Limit In on -> off while limiting (LEVEL -18, GAIN +6)", dict(limIn=1, level=0, gain=3), "limIn", 0),
    ("Link on -> off", dict(), "link", 0),
    ("Comp Attack Slow -> Fast", dict(cattack=SLOW), "cattack", FAST),
    ("Recovery 100 ms -> Auto 2", dict(crec=0), "crec", A2),
    ("Recovery Auto 2 -> 100 ms", dict(crec=A2), "crec", 0),
    ("Ratio 1.5:1 -> 6:1", dict(ratio=0), "ratio", 4),
    ("Ratio 6:1 -> 1.5:1", dict(ratio=4), "ratio", 0),
    ("Threshold -42 -> -12", dict(thresh=0), "thresh", 15),
    ("Threshold -12 -> -42", dict(thresh=15), "thresh", 0),
    ("Gain 0 -> +20 dB", dict(gain=0), "gain", 10),
    ("Gain +20 -> 0 dB", dict(gain=10), "gain", 0),
    ("Level -18 -> -7 while limiting (GAIN +6)", dict(limIn=1, level=0, gain=3), "level", 22),
    ("Mix 100 -> 0 %", dict(), "mix", 0.0),
    ("Output -12 -> +12 dB", dict(output=-12.0), "output", 12.0),
    ("Bypass off -> on", dict(), "bypass", 1),
    ("Bypass on -> off", dict(bypass=1), "bypass", 0),
]
c12 = []   # (name, unswitched render, switched render, switch time (s), limit (dBFS))


def c12_case(name, sig, kw, switches, t_sw=2.0, limit=-70.0):
    extra = []
    for key, to in switches:
        extra += change(t_sw, key, to)
    c12.append((name, render("c12_ref", sig, FS, par(**kw)), render("c12_sw", sig, FS, par(**kw), extra), t_sw, limit))


for name, extra_kw, key, to in c12_cases:
    c12_case(name, c12_sig, dict(base12, **extra_kw), [(key, to)])
# The limiter set to start limiting at the switch catches the 100 Hz wave with its own attack (about 2 ms), as it
# catches any sound that gets loud: -70.1 dBFS here when the switch comes before a peak, -66.2 dBFS when it comes on
# one. An engage without that attack (the reduction stepping in at the switch) makes -48 dBFS or more (-30 dBFS on a
# peak). So these are judged at -60 dBFS, switched on a zero crossing and a quarter cycle later.
for t_sw in (2.0, 2.0025):
    c12_case(f"Limit In off -> on while 4 dB over LEVEL -18 (GAIN +6), at {t_sw:g} s", c12_sig,
             dict(base12, level=0, gain=3), [("limIn", 1)], t_sw, -60.0)
    c12_case(f"Level -7 -> -18 while the signal is 4 dB over it (GAIN +6), at {t_sw:g} s", c12_sig,
             dict(base12, limIn=1, level=22, gain=3), [("level", 0)], t_sw, -60.0)
# COMPRESS IN with more GAIN than the reduction: what the make-up has over the reduction moves like a GAIN change.
# 1 kHz -20 dBFS under the threshold (no reduction), and 1 kHz -10 dBFS with about 10 dB of reduction; GAIN +20.
c12_quiet = np.stack([sine(FS, 1000, 3.0, -20.0)] * 2, 1)
c12_loud = sine(FS, 1000, 3.0, -10.0)
for frm in (1, 0):
    way = "on -> off" if frm else "off -> on"
    c12_case(f"Comp In {way}, GAIN +20 with no reduction (1 kHz -20 dBFS)", c12_quiet, dict(gain=10, compIn=frm),
             [("compIn", 1 - frm)])
    c12_case(f"Comp In {way}, GAIN +20 over about 10 dB of reduction (1 kHz -10 dBFS, T -26, 4:1)", c12_loud,
             dict(thresh=8, ratio=3, gain=10, compIn=frm), [("compIn", 1 - frm)])

# C12 COMPRESS IN switched with GAIN: the level has to go from the one setting's steady level to the other's
# without passing either by more than 0.5 dB (the make-up moves with the compressor's share of the reduction, and
# what it has over that share like a GAIN change). Switched at 1.5 s; the stereo cases have R at -30 dBFS (under
# the threshold).
ci_mono = sine(FS, 1000, 3.0, -10.0)
ci_stereo = np.stack([sine(FS, 1000, 3.0, -10.0), sine(FS, 1000, 3.0, -30.0)], 1)
ci_quiet = np.stack([sine(FS, 1000, 3.0, -20.0)] * 2, 1)
ci_low = np.stack([sine(FS, 100, 3.0, -20.0)] * 2, 1)
c12_ci = []


def ci_case(name, sig, kw, switches):
    extra = []
    for key, to in switches:
        extra += change(1.5, key, to)
    c12_ci.append((name, render("c12_ci", sig, FS, par(**kw), extra)))


for name, sig, kw in (("T -42, 4:1, GAIN +20", ci_mono, dict(thresh=0, ratio=3, gain=10)),
                      ("T -26, 4:1, GAIN +10", ci_mono, dict(thresh=8, ratio=3, gain=5)),
                      ("T -30, 2:1, GAIN +8", ci_mono, dict(thresh=6, ratio=1, gain=4)),
                      ("T -26, 4:1, GAIN +10, FAST, 100 ms, SAT off", ci_mono, dict(thresh=8, ratio=3, gain=5, cattack=FAST, crec=0, sat=0)),
                      ("stereo, LINK on, T -26, 4:1, GAIN +10", ci_stereo, dict(thresh=8, ratio=3, gain=5)),
                      ("stereo, LINK off, T -26, 4:1, GAIN +10", ci_stereo, dict(thresh=8, ratio=3, gain=5, link=0)),
                      ("T -26, 4:1, GAIN +10, FAST, A2", ci_mono, dict(thresh=8, ratio=3, gain=5, cattack=FAST, crec=A2)),
                      ("T -42, 1.5:1, GAIN +10", ci_mono, dict(thresh=0, ratio=0, gain=5)),
                      ("T -26, 4:1, GAIN +20 (more than the reduction)", ci_mono, dict(thresh=8, ratio=3, gain=10)),
                      ("GAIN +20 with no reduction, 1 kHz -20 dBFS", ci_quiet, dict(gain=10)),
                      ("GAIN +20 with no reduction, 100 Hz -20 dBFS", ci_low, dict(gain=10)),
                      ("T -26, 4:1, GAIN +10, LIMIT IN at LEVEL -7 (not reached)", ci_mono, dict(thresh=8, ratio=3, gain=5, limIn=1))):
    for frm in (1, 0):
        ci_case(f"{name}, COMPRESS IN {'on -> off' if frm else 'off -> on'}", sig, dict(kw, compIn=frm), [("compIn", 1 - frm)])
# ... switched together with LIMIT IN (an A / B switch can): the limiter's reduction goes as well, or comes in
ci_case("T -26, 4:1, GAIN +20, the limiter holding at LEVEL -18: COMPRESS IN and LIMIT IN on -> off together", ci_mono,
        dict(thresh=8, ratio=3, gain=10, limIn=1, level=0), [("compIn", 0), ("limIn", 0)])
ci_case("T -26, 4:1, GAIN +10, LEVEL -18: COMPRESS IN on -> off and LIMIT IN off -> on together", ci_mono,
        dict(thresh=8, ratio=3, gain=5, level=0), [("compIn", 0), ("limIn", 1)])

# C12 COMPRESS IN on -> off on low notes, GAIN +20, no reduction. On a low note a 20 ms change of level shows past
# the new level for a moment in this measure (the high-passes after the make-up leave the wave lopsided for a few
# cycles, and an envelope reads a fast change of a low note loosely); it must show no more than GAIN turned from +20
# to 0 does (within 0.2 dB).
c12_low = []
for f, lv in ((50, -22.0), (30, -10.0)):
    sig = sine(FS, f, 3.0, lv)
    c12_low.append((f"{f} Hz {lv:g} dBFS", render("c12_low_out", sig, FS, par(gain=10), change(1.5, "compIn", 0)),
                    render("c12_low_gain", sig, FS, par(gain=10), change(1.5, "gain", 0))))

# C12 COMPRESS IN while the limiter holds the level down: the limiter starts from the reduction it needs with the
# make-up there or gone, so the level stays between the two settings' (a turn of GAIN, which the limiter follows with its
# attack and recovery, goes over and under them).
c12_lim = []
for name, sig, kw, g in (("T -26, 4:1, LEVEL -18, GAIN +10, 1 kHz -10 dBFS", sine(FS, 1000, 3.0, -10.0), dict(thresh=8, ratio=3, limIn=1, level=0), 5),
                         ("T -26, 4:1, LEVEL -18, GAIN +20, 1 kHz -10 dBFS", sine(FS, 1000, 3.0, -10.0), dict(thresh=8, ratio=3, limIn=1, level=0), 10),
                         ("defaults, LEVEL -7, GAIN +6, 1 kHz -6 dBFS", sine(FS, 1000, 3.0, -6.0), dict(limIn=1), 3)):
    c12_lim.append((name, g,
                    render("c12_lim_in", sig, FS, par(compIn=0, gain=g, **kw), change(1.5, "compIn", 1)),
                    render("c12_lim_out", sig, FS, par(gain=g, **kw), change(1.5, "compIn", 0))))

# C13 robustness
c13_silence = render("c13_silence", np.zeros((2 * FS, 2)), FS, par())
c13_bad = {}
for what, v in (("NaN", np.nan), ("Inf", np.inf), ("1e30", 1e30)):
    x = sine(FS, 1000, 2.0, -12.0)
    x[FS // 2] = v
    c13_bad[what] = render(f"c13_{what}", x, FS, par(compIn=0))
c13_ref = render("c13_ref", sine(FS, 1000, 2.0, -12.0), FS, par(compIn=0))
rng = np.random.default_rng(7)
noise_sig = np.stack([rng.standard_normal(3 * FS) * 0.1, rng.standard_normal(3 * FS) * 0.1], 1) \
    + np.stack([sine(FS, 60, 3.0, -10.0)] * 2, 1)
blocks_extra = [] if IS_AU else ["--double"]
c13_fixed = render("c13_fixed", noise_sig, FS, par(limIn=1, link=0, drive=6.0), blocks_extra)
c13_random = render("c13_random", noise_sig, FS, par(limIn=1, link=0, drive=6.0), ["--random", "--block", "2048"] + blocks_extra)
c13_fresh = render("c13_fresh", noise_sig, FS, par(limIn=1, drive=6.0, mix=70.0))
c13_reset = render("c13_reset", noise_sig, FS, par(limIn=1, drive=6.0, mix=70.0), ["--reset"])

# C14 sample rates: C4 and C6 at 44.1 / 48 / 96 / 192 kHz
RATES14 = (44100, 48000, 96000, 192000)
c14_c4 = {(fs, r): render(f"c14r_{fs}_{r}", c4_signal(fs), fs, comp_only(thresh=0, ratio=r, crec=0)) for fs in RATES14 for r in range(5)}
c14_c6 = {}
for fs in RATES14:
    for att in (FAST, SLOW):
        c14_c6[(fs, "lim", att, 0)] = render(f"c14l_{fs}_{att}", step_signal(fs, -12.0, -2.0), fs, lim_only(level=12, lattack=att, lrec=0))
        for r in range(5):
            c14_c6[(fs, "comp", att, r)] = render(f"c14c_{fs}_{att}_{r}", step_signal(fs, -22.0, -12.0), fs,
                                                  comp_only(thresh=5, ratio=r, cattack=att, crec=1))
# C14 host rates under 22.05 kHz, where 8x oversampling leaves the internal rate under 176.4 kHz (under 100 kHz
# below 12.5 kHz): a 440 Hz -20 dBFS sine with the defaults, and the same bypassed
RATES14_LOW = (8000, 11025, 12000, 16000, 22050)
c14_low = {fs: render(f"c14low_{fs}", np.stack([sine(fs, 440, 2.0, -20.0)] * 2, 1), fs, par()) for fs in RATES14_LOW}
c14_low_byp = {fs: render(f"c14lowb_{fs}", np.stack([sine(fs, 440, 2.0, -20.0)] * 2, 1), fs, par(bypass=1)) for fs in RATES14_LOW}
# ... and the limiter there (C5's first case: LEVEL -14, 50 ms, input -2 dBFS)
c14_low_lim = {fs: render(f"c14lowl_{fs}", sine(fs, 1000, 3.0, -2.0), fs, lim_only(level=8)) for fs in (8000, 11025)}

# ======================================================================================= B. saturation
s1 = {}
for fs in (44100, 48000, 96000):
    for f in (10, 20, 50, 1000, 20000):
        if f == 20000 and fs == 96000:
            continue
        s1[(fs, f)] = render(f"s1_{fs}_{f}", sine(fs, f, 5.0 if f < 100 else 2.0, -40.0), fs, sat_only())
s2 = {lv: render(f"s2_{lv}", sine(FS, 1000, 3.0, lv), FS, sat_only()) for lv in (-30.0, -18.0, -6.0, 0.0, 4.0)}
s3 = {(f, lv): render(f"s3_{f}_{lv}", sine(FS, f, 4.0, lv), FS, sat_only())
      for f, lv in ((20, -30.0), (20, -6.0), (20, 0.0), (50, -6.0), (50, 0.0), (100, 0.0))}
s4 = {(f, lv, d): render(f"s4_{f}_{lv}_{d}", sine(FS, f, 4.0 if f < 100 else 3.0, lv), FS, sat_only(drive=d))
      for f in (1000, 50) for lv, d in ((-18.0, 12.0), (-6.0, 0.0))}
s5 = {d: render(f"s5_{d}", sine(FS, 1000, 2.0, -40.0), FS, sat_only(drive=d)) for d in (-12.0, 0.0, 12.0, 18.0)}
s6 = {(f, d): render(f"s6_{f}_{d}", sine(FS, f, 1.5, 0.0), FS, sat_only(drive=d)) for f in (5003, 10007, 15013) for d in (0.0, 12.0, 18.0)}
RATES7 = (44100, 48000, 88200, 96000, 176400, 192000)
s7 = {(fs, f, lv): render(f"s7_{fs}_{f}", sine(fs, f, 4.0 if f < 100 else 3.0, lv), fs, sat_only(drive=6.0))
      for fs in RATES7 for f, lv in ((50, -6.0), (1000, 0.0))}
s8_off = render("s8_off", sine(FS, 1000, 3.0, 0.0), FS, sat_only(drive=12.0, sat=0))
s8_sig = sine(FS, 1000, 3.0, -6.0) + sine(FS, 40, 3.0, -6.0)
s8_sw = {to: render(f"s8_sw_{to}", s8_sig, FS, sat_only(drive=12.0, sat=1 - to), change(1.5, "sat", to)) for to in (0, 1)}
s9_sig = sine(FS, 50, 3.0, 0.0) + sine(FS, 3000, 3.0, -12.0)
s9 = render("s9", s9_sig, FS, sat_only(drive=-12.0), change(1.5, "drive", 18.0))


def bursts(fs, lv, seconds=6.0):
    t = np.arange(int(round(fs * seconds))) / fs
    return 10.0 ** (lv / 20.0) * np.sin(2 * np.pi * 1000 * t) * ((t % 0.5) < 0.25)


s10 = {(d, lv): render(f"s10_{d}_{lv}", bursts(FS, lv), FS, sat_only(drive=d)) for d, lv in ((18.0, -2.0), (0.0, 0.0))}
t11 = np.arange(3 * FS) / FS
s11 = {
    "DC step 0.5": render("s11_dc", np.where(t11 > 0.5, 0.5, 0.0), FS, par(drive=18.0)),
    "10 Hz +12 dBFS": render("s11_10hz", sine(FS, 10, 3.0, 12.0), FS, par(drive=18.0, limIn=1)),
    "white noise sigma 2": render("s11_noise", np.random.default_rng(3).standard_normal(3 * FS) * 2.0, FS, par(drive=18.0, limIn=1)),
    "30 Hz square 0 dBFS": render("s11_square", np.sign(np.sin(2 * np.pi * 30 * t11)), FS, par(drive=18.0)),
}


def smpte(fs, peak_db, seconds=3.0):
    t = np.arange(int(round(fs * seconds))) / fs
    a = 10.0 ** (peak_db / 20.0)
    return a * (0.8 * np.sin(2 * np.pi * 60 * t) + 0.2 * np.sin(2 * np.pi * 7000 * t))


s13 = {pk: render(f"s13_{pk}", smpte(FS, pk), FS, sat_only()) for pk in (-12.0, -6.0, 0.0)}

# ======================================================================================= C. the plug-in as a whole
k1 = {fs: render(f"k1_{fs}", sine(fs, 1000, 2.0, -20.0), fs, par(compIn=0, sat=0))
      for fs in (8000, 11025, 12000, 16000, 22050, 32000, 44100, 48000, 88200, 96000, 176400, 192000)}
k1_imp = {}
for fs in (44100, 48000, 88200, 96000):
    x = np.zeros(fs)
    x[fs // 2] = 0.5
    k1_imp[fs] = render(f"k1i_{fs}", x, fs, par(compIn=0, sat=0))
k2_exact = render("k2_exact", noise_sig, FS, par(limIn=1, drive=6.0), change(1.0, "bypass", 1))
k2_dip = render("k2_dip", sine(FS, 1000, 3.0, -6.0), FS, par(), change(1.5, "bypass", 1))
k2_dip_off = render("k2_dip_off", sine(FS, 1000, 3.0, -6.0), FS, par(compIn=0), change(1.5, "bypass", 1))
k3_mix0 = render("k3_mix0", noise_sig, FS, par(mix=0.0, thresh=0, ratio=3, limIn=1, level=0))
k3_off = render("k3_off", noise_sig, FS, par(compIn=0, limIn=0))
k3_lin = {m: render(f"k3_mix{int(m)}", sine(FS, 1000, 3.0, -12.0), FS, par(sat=0, thresh=3, ratio=1, crec=3, mix=m)) for m in (0.0, 50.0, 100.0)}
k3_jump = render("k3_jump", sine(FS, 1000, 3.0, -12.0) + sine(FS, 70, 3.0, -12.0), FS, par(thresh=3), change(1.5, "mix", 0.0))
k4_values = dict(compIn=0, thresh=3, ratio=4, cattack=FAST, crec=5, gain=7, limIn=1, level=5, lattack=SLOW, lrec=2, link=0,
                 drive=7.5, sat=0, mix=37.5, output=-3.25, bypass=1)
k4 = render("k4_state", sine(FS, 1000, 0.5, -20.0), FS, par(**k4_values), ["--state"])
k5_f = render("k5_float", noise_sig, FS, par(limIn=1, drive=9.0, link=0, mix=80.0))
k5_d = None if IS_AU else render("k5_double", noise_sig, FS, par(limIn=1, drive=9.0, link=0, mix=80.0), ["--double"])
mono_sig = rng.standard_normal(2 * FS) * 0.15 + sine(FS, 80, 2.0, -9.0)
k6_mono = {ln: render(f"k6_mono_{ln}", mono_sig, FS, par(link=ln, limIn=1, drive=6.0)) for ln in (0, 1)}
k6_stereo = {ln: render(f"k6_st_{ln}", np.stack([mono_sig, mono_sig], 1), FS, par(link=ln, limIn=1, drive=6.0)) for ln in (0, 1)}
tail_sig = np.concatenate([rng.standard_normal(FS) * 10 ** (-6 / 20) + sine(FS, 30, 1.0, -6.0), np.zeros(4 * FS)])
k7 = render("k7_tail", tail_sig, FS, par(limIn=1, drive=12.0))
k8 = render("k8_texts", sine(FS, 1000, 0.2, -20.0), FS, par(), ["--choices",
            "--text", "Comp Recovery=a1", "--text", "Comp Recovery=A1", "--text", "Comp Recovery=auto1", "--text", "Comp Recovery=auto 1",
            "--text", "Comp Recovery=a2", "--text", "Limit Recovery=Auto 2", "--text", "Comp Attack=fast", "--text", "Limit Attack=SLOW",
            "--text", "Limit Level=-17.4", "--text", "Comp Ratio=1,5", "--text", "Comp Ratio=4", "--text", "Comp Threshold=-17.4",
            "--text", "Comp Gain=+6 dB", "--text", "Comp Recovery=1500", "--text", "Drive=+1.5", "--text", "Drive=-0",
            "--text", "Comp Threshold=24", "--text", "Limit Level=10", "--text", "Comp Recovery=1.5 s", "--text", "Limit Recovery=0.2 sec",
            "--text", "Comp Recovery=0,4초", "--text", "Comp Recovery=1500 ms", "--text", "Comp Recovery=100 밀리초", "--text", "Comp Gain=6",
            "--text", "Mix=37.5", "--text", "Mix=150", "--text", "Output=" + "−3,5", "--text", "Mix=abc",
            # a comma or a space before three digits, the A key with the Korean input on, only the first number, full width, dashes
            "--text", "Comp Recovery=1,500", "--text", "Comp Recovery=1,500 ms", "--text", "Comp Recovery=1 500", "--text", "Comp Recovery=0,400 s",
            "--text", "Limit Recovery=1,000", "--text", "Mix=1,000", "--text", "Drive=0,500", "--text", "Output=1,200.5",
            "--text", "Comp Recovery=ㅁ1", "--text", "Comp Recovery=ㅁ2", "--text", "Limit Recovery=며새 2",
            "--text", "Comp Ratio=4;1", "--text", "Comp Ratio=4：1", "--text", "Comp Ratio=4 : 1", "--text", "Mix=1/3",
            "--text", "Comp Threshold=－２４", "--text", "Drive=＋１．５", "--text", "Mix=５０％", "--text", "Output=—3", "--text", "Output=- 3"])
k9 = render("k9_editor", sine(FS, 1000, 1.0, -12.0), FS, par(), ["--editor"])

# C15 several controls switched at once (an A / B switch or Undo does that): the level has to go from the one setting's to
# the other's without passing either. LIMIT IN out together with a lower GAIN or OUTPUT:
c15 = []
for name, sig, kw, switches in (
        ("defaults, LEVEL -10, 1 kHz -6 dBFS: GAIN +6 -> 0", sine(FS, 1000, 3.0, -6.0), dict(gain=3, level=16), [("gain", 0)]),
        ("T -26, 4:1, LEVEL -18, 1 kHz -10 dBFS: GAIN +20 -> 0", sine(FS, 1000, 3.0, -10.0), dict(thresh=8, ratio=3, gain=10, level=0), [("gain", 0)]),
        ("T -26, 4:1, LEVEL -18, 1 kHz -10 dBFS: GAIN +10 -> 0", sine(FS, 1000, 3.0, -10.0), dict(thresh=8, ratio=3, gain=5, level=0), [("gain", 0)]),
        ("defaults, LEVEL -12, 1 kHz -6 dBFS: GAIN +8 -> +2", sine(FS, 1000, 3.0, -6.0), dict(gain=4, level=12), [("gain", 1)]),
        ("T -26, 4:1, GAIN +10, LEVEL -18, 1 kHz -10 dBFS: OUTPUT +6 -> -6", sine(FS, 1000, 3.0, -10.0),
         dict(thresh=8, ratio=3, gain=5, level=0, output=6.0), [("output", -6.0)]),
        ("T -26, 4:1, GAIN +10, LEVEL -18, 1 kHz -10 dBFS: GAIN -> 0 and OUTPUT +6 -> 0", sine(FS, 1000, 3.0, -10.0),
         dict(thresh=8, ratio=3, gain=5, level=0, output=6.0), [("gain", 0), ("output", 0.0)])):
    kw = dict(kw, limIn=1)
    both = change(1.5, "limIn", 0)
    for key, to in switches:
        both += change(1.5, key, to)
    c15.append((name, FS, render("c15_both", sig, FS, par(**kw), both)))
# ... COMPRESS IN out (with LIMIT IN out, or alone) together with a lower OUTPUT: a level-matched A / B against "everything
# off"
for name, sig, kw, switches in (
        ("both sections out, GAIN 0, LEVEL -18, 1 kHz 0 dBFS: OUTPUT +12 -> -6", sine(FS, 1000, 3.0, 0.0),
         dict(gain=0, level=0, limIn=1, output=12.0), [("compIn", 0), ("limIn", 0), ("output", -6.0)]),
        ("both out, T -26, 4:1, GAIN +20, LEVEL -18, 1 kHz -10 dBFS: OUTPUT +6 -> -6", sine(FS, 1000, 3.0, -10.0),
         dict(thresh=8, ratio=3, gain=10, level=0, limIn=1, output=6.0), [("compIn", 0), ("limIn", 0), ("output", -6.0)]),
        ("both out, T -26, 4:1, GAIN +6, LEVEL -10, 1 kHz -6 dBFS: OUTPUT +8 -> 0", sine(FS, 1000, 3.0, -6.0),
         dict(thresh=8, ratio=3, gain=3, level=16, limIn=1, output=8.0), [("compIn", 0), ("limIn", 0), ("output", 0.0)]),
        ("COMPRESS IN out, T -26, 4:1, GAIN 0, 1 kHz -6 dBFS: OUTPUT +14 -> 0", sine(FS, 1000, 3.0, -6.0),
         dict(thresh=8, ratio=3, gain=0, output=14.0), [("compIn", 0), ("output", 0.0)]),
        ("COMPRESS IN out, T -26, 4:1, GAIN +6, 1 kHz -6 dBFS: OUTPUT +8 -> 0", sine(FS, 1000, 3.0, -6.0),
         dict(thresh=8, ratio=3, gain=3, output=8.0), [("compIn", 0), ("output", 0.0)]),
        ("COMPRESS IN out, T -26, 4:1, GAIN +20, 1 kHz -20 dBFS: OUTPUT 0 -> -6", sine(FS, 1000, 3.0, -20.0),
         dict(thresh=8, ratio=3, gain=10, output=0.0), [("compIn", 0), ("output", -6.0)])):
    both = []
    for key, to in switches:
        both += change(1.5, key, to)
    c15.append((name, FS, render("c15_off", sig, FS, par(**kw), both)))
# ... MIX and OUTPUT with the levers, GAIN against OUTPUT, THRESHOLD and LEVEL with a gain; also at 96 and 192 kHz, where
# the filters' delay between the bridge and OUTPUT is another one (OUTPUT has to wait for the audio)
for fs, name, lv, kw, switches in (
        (48000, "both out, MIX 100 -> 0, OUTPUT +12 -> -12", 0.0, dict(gain=0, level=0, limIn=1, output=12.0),
         [("compIn", 0), ("limIn", 0), ("mix", 0.0), ("output", -12.0)]),
        (48000, "LIMIT IN in, GAIN 0 -> +20", -10.0, dict(level=0), [("limIn", 1), ("gain", 10)]),
        (48000, "THRESHOLD -42 -> -12, GAIN +20 -> 0", -6.0, dict(thresh=0, ratio=4, gain=10), [("thresh", 15), ("gain", 0)]),
        (48000, "THRESHOLD -12 -> -42, GAIN 0 -> +20", -6.0, dict(thresh=15, ratio=4, gain=0), [("thresh", 0), ("gain", 10)]),
        (48000, "LEVEL -18 -> -7, OUTPUT +11 -> 0", 0.0, dict(gain=0, level=0, limIn=1, output=11.0), [("level", 22), ("output", 0.0)]),
        (48000, "MIX 0 -> 100, OUTPUT 0 -> +12", -6.0, dict(thresh=0, ratio=4, mix=0.0), [("mix", 100.0), ("output", 12.0)]),
        *[(fs, "both out, OUTPUT +12 -> -6", 0.0, dict(gain=0, level=0, limIn=1, output=12.0), [("compIn", 0), ("limIn", 0), ("output", -6.0)])
          for fs in (44100, 96000, 192000)],
        *[(fs, "GAIN 0 -> +20, OUTPUT +12 -> -8 (the same level)", -30.0, dict(gain=0, output=12.0), [("gain", 10), ("output", -8.0)])
          for fs in (44100, 48000, 96000, 192000)]):
    several = []
    for key, to in switches:
        several += change(1.5, key, to)
    c15.append((f"{fs / 1000:g} kHz: {name}", fs, render("c15_more", sine(fs, 1000, 3.0, lv), fs, par(**kw), several)))
# ... OUTPUT alone and GAIN alone, 6 dB up at the same moment: both reach the audio at the same sample
c15_step = [(fs, *[render("c15_step", sine(fs, 1000, 2.0, -30.0), fs, par(gain=0, sat=0, output=0.0), change(1.0, key, to))
                   for key, to in (("gain", 3), ("output", 6.0))]) for fs in (44100, 48000, 96000, 192000)]
# ... COMPRESS IN out and LIMIT IN out one block of 64 samples apart
c15_split = render("c15_split", sine(FS, 1000, 3.0, -10.0), FS, par(thresh=8, ratio=3, gain=10, level=0, limIn=1),
                   ["--block", "64"] + change(1.5, "compIn", 0) + change(1.5 + 64.0 / FS, "limIn", 0))
# ... while a host automates OUTPUT downwards without a pause: the limiter is out after 20 ms all the same (a switch is a
# cross-fade, and one that comes during another waits for its end: it must not wait for the end of the automation)
c15_ride = []
for lim in (1, 0):
    ride = change(1.0, "limIn", 0) + change(1.0, "gain", 0)
    for j in range(170):
        ride += change(1.0 + 512.0 * j / FS, "output", 6.0 - 12.0 * j / 170)
    c15_ride.append(render("c15_ride", sine(FS, 1000, 3.0, -6.0), FS, par(gain=3, level=0, limIn=lim, crec=0, lrec=3, output=6.0), ride))
# ... MIX to 0 with a loud wet path, and GAIN down and up again 5 ms later
c15_mix = render("c15_mix", sine(FS, 1000, 3.0, -10.0), FS, par(gain=10, level=22, limIn=1), change(1.5, "limIn", 0) + change(1.5, "mix", 0.0))
c15_updown = render("c15_updown", sine(FS, 1000, 3.0, -6.0), FS, par(gain=3, level=16, limIn=1),
                    ["--block", "240"] + change(1.5, "limIn", 0) + change(1.5, "gain", 0) + change(1.505, "gain", 3))

# K8 again: text without a number in it, with no parameter at its default (the last of this batch: the jobs before it keep their numbers)
k8_none = render("k8_no_number", sine(FS, 1000, 0.2, -20.0), FS, par(**dict(k4_values, output=-3.4)),
                 [a for n in ("Comp Threshold", "Comp Ratio", "Comp Attack", "Comp Recovery", "Comp Gain", "Limit Level", "Limit Attack",
                              "Limit Recovery", "Drive", "Mix", "Output") for g in ("dB", "-", "x") for a in ("--text", f"{n}={g}")])

print(f"rendering {len(jobs)} jobs ...", flush=True)
ok = run_batch()

# ------------------------------------------------------------------ separate batches: timing (nothing else running in the host)
first_timing = len(jobs)
speed_sig = np.random.default_rng(11).standard_normal((20 * FS, 2)) * 0.05
k10 = [render("k10_speed", speed_sig, FS, par(thresh=6, ratio=3, limIn=1, level=22, crec=A1, drive=12.0, sat=1)) for _ in range(3)]
den_sig = np.concatenate([np.random.default_rng(5).standard_normal((2 * FS, 2)) * 0.5, np.zeros((120 * FS, 2))])
s12 = render("s12_denormal", den_sig, FS, par(limIn=1, drive=6.0), ["--timing"])
ok = run_batch(first_timing, "host rendered the timing batch:") and ok
if not ok:
    print("some renders failed: the checks below may be incomplete", flush=True)

# ======================================================================================= checks
print("--- A. compressor and limiter", flush=True)
# (the deviation is the gain reduction measured minus the curve's: between the peaks of a sine a fast recovery lets
#  go a little, so the reduction falls short of the curve, the more the faster the recovery)
for rec, lo, hi in ((3, -0.25, 0.10), (1, -0.40, 0.10), (0, -0.75, 0.10)):
    devs = []
    for (rr, ti, r, ex, lv, k) in c1:
        if rr != rec:
            continue
        o = level(out(k)[:, 0], FS, 1000)
        devs.append(((lv - o) - static_gr(ex, RATIOS[r]), ti, r, ex))
    worst_lo = min(devs)
    worst_hi = max(devs)
    check(f"C1 static curve, recovery {COMP_REC_MS[rec]:.0f} ms: gain reduction - curve within [{lo}, {hi}] dB ({len(devs)} points)",
          worst_lo[0] >= lo and worst_hi[0] <= hi,
          f"{worst_lo[0]:+.3f} (T {THRESH[worst_lo[1]]:.0f}, {RATIOS[worst_lo[2]]}:1, +{worst_lo[3]:.0f}) .. "
          f"{worst_hi[0]:+.3f} (T {THRESH[worst_hi[1]]:.0f}, {RATIOS[worst_hi[2]]}:1, +{worst_hi[3]:.0f})")

o2 = level(out(c2)[:, 0], FS, 1000)
check("C2 2 dB under the threshold: output = input within 0.01 dB", abs(o2 + 32.0) <= 0.01, f"{o2 + 32.0:+.4f} dB")

o3 = {lv: level(out(k)[:, 0], FS, 1000) for lv, k in c3.items()}
sl_lo = (o3[-32.0] - o3[-40.0]) / 8.0
sl_hi = (o3[-22.0] - o3[-24.0]) / 2.0
gr25 = -27.5 - o3[-27.5]
check("C3 4:1 slope from T-10 to T-2 dB = 1.00 +- 0.01", abs(sl_lo - 1.0) <= 0.01, f"{sl_lo:.4f}")
check("C3 4:1 slope from T+6 to T+8 dB = 0.25 +- 0.02", abs(sl_hi - 0.25) <= 0.02, f"{sl_hi:.4f}")
check("C3 gain reduction 2.5 dB over the threshold = 0.47 +- 0.05 dB (curve 0.469)", abs(gr25 - 0.47) <= 0.05, f"{gr25:.3f} dB")

C4_HW = [(6.5, 1.0), (5.0, 1.0), (3.5, 1.0), (2.5, 0.5), (1.5, 0.5)]
C4_MODEL = [6.81, 5.15, 3.50, 2.67, 1.84]
c4_values = {}
for r, k in c4.items():
    y = out(k)[:, 0]
    lat = int(result(k).get("latency", 0))
    d = level(y, FS, 1000, 0.5, end=4 * FS + lat) - level(y, FS, 1000, 0.5, end=2 * FS + lat)
    c4_values[r] = d
    hw, tol = C4_HW[r]
    check(f"C4 {RATIOS[r]}:1, input -22 -> -12 dBFS: output rises {hw} +- {tol} dB (hardware table)", abs(d - hw) <= tol, f"{d:.3f} dB")
    check(f"C4 {RATIOS[r]}:1: ... and {C4_MODEL[r]} +- 0.15 dB (design model)", abs(d - C4_MODEL[r]) <= 0.15, f"{d:.3f} dB")

o5a = level(out(c5a)[:, 0], FS, 1000)
o5b = level(out(c5b)[:, 0], FS, 1000)
o5c = level(out(c5c)[:, 0], FS, 1000)
o5d = level(out(c5d)[:, 0], FS, 1000)
check("C5 limiter LEVEL -14, 50 ms, input -2 dBFS: output -14.0 +- 0.2 dBFS", abs(o5a + 14.0) <= 0.2, f"{o5a:.3f} dBFS")
check("C5 input -12 -> -2 dBFS: output changes <= 0.2 dB", abs(o5a - o5b) <= 0.2, f"{o5a - o5b:+.3f} dB")
check("C5 LEVEL -18, input -6 dBFS: output -18 +- 0.35 dBFS", abs(o5c + 18.0) <= 0.35, f"{o5c:.3f} dBFS")
check("C5 LEVEL -7, input +5 dBFS: output -7 +- 0.35 dBFS", abs(o5d + 7.0) <= 0.35, f"{o5d:.3f} dBFS")

for att, want, tol in ((FAST, 2.0, 0.5), (SLOW, 4.0, 0.6)):
    times = {rec: attack_ms(c6_lim[(att, rec)], FS) for rec in (0, 2, 3)}
    check(f"C6 limiter attack {'Fast' if att == FAST else 'Slow'}: {want} +- {tol} ms (recovery 50 / 200 / 800 ms)",
          all(abs(t - want) <= tol for t in times.values()), " / ".join(f"{t:.2f}" for t in times.values()) + " ms")
for att, want, tol_main, tol_other in ((FAST, 3.0, 0.6, 1.0), (SLOW, 6.0, 0.7, 1.3)):
    for rec in (1, 0, 3):
        times = [attack_ms(c6_comp[(att, rec, r)], FS) for r in range(5)]
        tol = tol_main if rec == 1 else tol_other
        check(f"C6 compressor attack {'Fast' if att == FAST else 'Slow'}, recovery {COMP_REC_MS[rec]:.0f} ms: {want} +- {tol} ms (5 ratios)",
              all(abs(t - want) <= tol for t in times), " / ".join(f"{t:.2f}" for t in times) + " ms")

gr7 = {key: -22.0 - level(out(k)[:, 0], FS, key[0]) for key, k in c7.items()}
check("C7 40 Hz: Slow reduces at least 5 dB less than Fast", gr7[(40, SLOW)] <= gr7[(40, FAST)] - 5.0,
      f"Fast {gr7[(40, FAST)]:.2f} dB, Slow {gr7[(40, SLOW)]:.2f} dB")
check("C7 1 kHz: Fast and Slow within 0.3 dB", abs(gr7[(1000, SLOW)] - gr7[(1000, FAST)]) <= 0.3,
      f"Fast {gr7[(1000, FAST)]:.2f} dB, Slow {gr7[(1000, SLOW)]:.2f} dB")

for rec, k in c8_comp.items():
    _, _, g0, t37 = recovery_times(k, FS, 1.0)
    want = COMP_REC_MS[rec] / 1000.0
    check(f"C8 compressor recovery {COMP_REC_MS[rec]:.0f} ms: 37 % after {want * 1000:.0f} ms +- 10 % + 5 ms",
          abs(t37 - want) <= 0.1 * want + 0.005, f"{t37 * 1000:.1f} ms from {g0:.1f} dB")
for rec, k in c8_lim.items():
    _, _, g0, t37 = recovery_times(k, FS, 1.0)
    want = LIM_REC_MS[rec] / 1000.0
    check(f"C8 limiter recovery {LIM_REC_MS[rec]:.0f} ms: 37 % after {want * 1000:.0f} ms +- 10 % + 5 ms",
          abs(t37 - want) <= 0.1 * want + 0.005, f"{t37 * 1000:.1f} ms from {g0:.1f} dB")

C9_LIMITS = {A1: dict(short=(0.10, 0.18), long=(1.2, 1.8), held=0.50, tau=2.0),
             A2: dict(short=(0.05, 0.10), long=(4.0, 5.5), held=0.75, tau=5.0)}
for sec in ("comp", "lim"):
    for rec in (A1, A2):
        lim9 = C9_LIMITS[rec]
        _, _, _, t_short = recovery_times(c9[(sec, rec, 0.02)], FS, 0.02)
        g, t0, g0, t_long = recovery_times(c9[(sec, rec, 3.0)], FS, 3.0)
        held = float(np.mean(g[t0 + int(0.5 * FS) - 24:t0 + int(0.5 * FS) + 24])) / g0
        a, b = t0 + 2 * FS, t0 + 4 * FS
        tt = np.arange(a, b) / FS
        slope = np.polyfit(tt, np.log(np.maximum(g[a:b], 1e-6)), 1)[0]
        tau = -1.0 / slope
        name = f"C9 {'compressor' if sec == 'comp' else 'limiter'} {'A1' if rec == A1 else 'A2'}"
        check(f"{name}: after a 20 ms burst 37 % in {lim9['short'][0]}-{lim9['short'][1]} s", lim9["short"][0] <= t_short <= lim9["short"][1],
              f"{t_short:.3f} s")
        check(f"{name}: after a 3 s burst 37 % in {lim9['long'][0]}-{lim9['long'][1]} s", lim9["long"][0] <= t_long <= lim9["long"][1],
              f"{t_long:.3f} s from {g0:.1f} dB")
        check(f"{name}: 0.5 s after a 3 s burst at least {lim9['held'] * 100:.0f} % of it left", held >= lim9["held"], f"{held * 100:.1f} %")
        check(f"{name}: time constant 2-4 s after it {lim9['tau']} s +- 10 %", abs(tau / lim9["tau"] - 1.0) <= 0.10, f"{tau:.3f} s")
        check(f"{name}: 37 % time after 3 s / after 20 ms >= 5", t_long / max(t_short, 1e-9) >= 5.0, f"{t_long / max(t_short, 1e-9):.1f}")

gl = {ln: (-12.0 - level(out(k)[:, 0], FS, 1000), -40.0 - level(out(k)[:, 1], FS, 1000)) for ln, k in c10.items()}
check("C10 Link on: the quiet channel is reduced as much as the loud one (+- 0.1 dB)", abs(gl[1][1] - gl[1][0]) <= 0.1,
      f"L {gl[1][0]:.2f} dB, R {gl[1][1]:.2f} dB")
check("C10 Link off: the quiet channel is not reduced (< 0.02 dB)", gl[0][1] < 0.02, f"L {gl[0][0]:.2f} dB, R {gl[0][1]:.4f} dB")

worst = max(abs(level(out(k)[:, 0], FS, 1000) - (-40.0 + 2.0 * g)) for g, k in c11.items())
check("C11 GAIN 0 .. +20 dB (11 positions) under the threshold: output = input + GAIN +- 0.05 dB", worst <= 0.05, f"worst {worst:.4f} dB")
o11 = level(out(c11_off)[:, 0], FS, 1000)
check("C11 COMPRESS off: GAIN +20 has no effect (+- 0.01 dB)", abs(o11 + 40.0) <= 0.01, f"{o11 + 40.0:+.4f} dB")
lgr = {g: (-16.0 + 2.0 * g) - level(out(k)[:, 0], FS, 1000) for g, k in c11_lim.items()}
check("C11 the limiter hears the make-up: GAIN +4 adds 4 +- 0.3 dB of limiting", abs(lgr[2] - lgr[0] - 4.0) <= 0.3,
      f"{lgr[0]:.2f} -> {lgr[2]:.2f} dB")

hp12 = butter(8, 12000, "highpass", fs=FS, output="sos")
for name, a, b, t_sw, limit in c12:
    d = out(b) - out(a)
    lat = int(result(b).get("latency", 0))
    i0 = int(round(t_sw * FS)) + lat
    hf = sosfilt(hp12, d, axis=0)
    peak = db(np.max(np.abs(hf[i0 - FS // 20:i0 + FS // 20])))
    check(f"C12 switching {name}: no click (difference above 12 kHz < {limit:g} dBFS)", peak < limit, f"{peak:.1f} dBFS")
    if "Limit" in name or "Level" in name:
        moved = float(np.max(np.abs(d[i0:])))
        check(f"C12 ... {name}: the limiter is at work (the switch changes the output)", moved > 1e-3, f"largest change {moved:.2e}")

for name, k in c12_ci:
    y = out(k)
    lat = int(result(k).get("latency", 0))
    s0 = int(1.5 * FS) + lat
    for ch in range(y.shape[1]):
        e = envelope_db(y[:, ch])
        before = float(np.median(e[s0 - FS // 4:s0 - FS // 20]))
        after = float(np.median(e[s0 + FS // 4:s0 + FS // 2]))
        seg = e[s0 - 100:s0 + FS // 10]
        over = float(np.max(seg)) - max(before, after)
        under = min(before, after) - float(np.min(seg))
        side = "" if y.shape[1] == 1 else (" L" if ch == 0 else " R")
        check(f"C12 {name}{side}: the level goes from {before:.2f} to {after:.2f} dBFS without passing either by more than 0.5 dB",
              over <= 0.5 and under <= 0.5, f"above {over:+.2f} dB, below {under:+.2f} dB")


def past_new_level(k):
    """How far (dB) the level goes under the new level within 0.1 s of a switch at 1.5 s (the level falling)."""
    e = envelope_db(out(k)[:, 0])
    s0 = int(1.5 * FS) + int(result(k).get("latency", 0))
    return float(np.median(e[s0 + FS // 4:s0 + FS // 2])) - float(np.min(e[s0 - 100:s0 + FS // 10]))


for name, k_out, k_gain in c12_low:
    p_out, p_gain = past_new_level(k_out), past_new_level(k_gain)
    check(f"C12 {name}, GAIN +20, no reduction: COMPRESS IN on -> off goes no further under the new level than GAIN +20 -> 0 "
          f"(within 0.2 dB)", p_out <= p_gain + 0.2, f"{p_out:.2f} against {p_gain:.2f} dB")


def switch_path(k, fs=FS):
    """The steady levels before and after a switch at 1.5 s and the highest and lowest level in the 0.1 s after it."""
    e = envelope_db(out(k)[:, 0])
    s0 = int(1.5 * fs) + int(result(k).get("latency", 0))
    seg = e[s0 - 100:s0 + fs // 10]
    return float(np.median(e[s0 - fs // 4:s0 - fs // 20])), float(np.median(e[s0 + fs // 4:s0 + fs // 2])), float(np.max(seg)), float(np.min(seg))


for name, k in [("LIMIT IN out with MIX 100 -> 0 %, GAIN +20, LEVEL -7", c15_mix),
                ("LIMIT IN out with GAIN +6 -> 0 and back 5 ms later", c15_updown)]:
    c15.append((name, FS, k))
for name, g, k_in, k_out in c12_lim:
    c15.append((f"{name}, the limiter holding: COMPRESS IN in", FS, k_in))
    c15.append((f"{name}, the limiter holding: COMPRESS IN out", FS, k_out))
for name, fs, k in c15:
    before, after, hi, lo = switch_path(k, fs)
    over, under = hi - max(before, after), min(before, after) - lo
    check(f"C15 {name}: from {before:.2f} to {after:.2f} dBFS without passing either by more than 0.3 dB", over <= 0.3 and under <= 0.3,
          f"above {over:+.2f} dB, below {under:+.2f} dB")
for fs, k_gain, k_output in c15_step:
    half = [int(np.argmax(envelope_db(out(k)[:, 0])[int(0.9 * fs):int(1.2 * fs)] > -27.0)) for k in (k_gain, k_output)]
    check(f"C15 {fs / 1000:g} kHz: OUTPUT and GAIN, 6 dB up at the same moment, are half way (+3 dB) at the same time (within 2 samples)",
          abs(half[0] - half[1]) <= 2, f"{half[1] - half[0]:+d} samples")
before, after, hi, lo = switch_path(c15_split)
check("C15 COMPRESS IN out, LIMIT IN out 64 samples later (GAIN +20): no more than 0.5 dB over either level", hi - max(before, after) <= 0.5,
      f"above {hi - max(before, after):+.2f} dB, below {min(before, after) - lo:+.2f} dB")
ride = [envelope_db(out(k)[:, 0]) for k in c15_ride]
ra, rb = int(1.1 * FS) + int(result(c15_ride[0]).get("latency", 0)), int(2.6 * FS)
gap = float(np.max(np.abs(ride[0][ra:rb] - ride[1][ra:rb])))
check("C15 LIMIT IN and GAIN +6 out while OUTPUT is automated downwards for 1.8 s: from 0.1 s on the level is that without the limiter "
      "(within 0.2 dB)", gap <= 0.2, f"largest difference {gap:.3f} dB")

ys = out(c13_silence)
check("C13 a new instance given silence gives silence (exactly 0)", float(np.max(np.abs(ys))) == 0.0, f"peak {np.max(np.abs(ys)):.3e}")
yr = out(c13_ref)
for what, k in c13_bad.items():
    y = out(k)
    nf = int(result(k).get("nonfinite", -1))
    lat = int(result(k).get("latency", 0))
    tail = slice(FS + lat, 2 * FS)
    rel = db(np.sqrt(np.mean((y[tail] - yr[tail]) ** 2)) / np.sqrt(np.mean(yr[tail] ** 2)))
    check(f"C13 one {what} sample: no NaN or Inf out, 0.5 s later within -60 dB of the clean render", nf == 0 and rel <= -60.0,
          f"non-finite {nf}, difference {rel:.1f} dB")
d13 = out(c13_random) - out(c13_fixed)
rel13 = db(np.max(np.abs(d13)) / np.max(np.abs(out(c13_fixed)))) if np.max(np.abs(d13)) > 0 else -400.0
check(f"C13 random blocks 1..2048 = blocks of 512 ({'32' if IS_AU else '64'}-bit): difference <= -180 dB", rel13 <= -180.0, f"{rel13:.1f} dB")
d13r = out(c13_reset) - out(c13_fresh)
rel13r = db(np.max(np.abs(d13r)) / np.max(np.abs(out(c13_fresh)))) if np.max(np.abs(d13r)) > 0 else -400.0
check("C13 after a host reset the same audio gives the render of a new instance", rel13r <= -180.0, f"{rel13r:.1f} dB")

c14_c4_vals = {}
for (fs, r), k in c14_c4.items():
    y = out(k)[:, 0]
    lat = int(result(k).get("latency", 0))
    c14_c4_vals[(fs, r)] = level(y, fs, 1000, 0.5, end=4 * fs + lat) - level(y, fs, 1000, 0.5, end=2 * fs + lat)
spread4 = max(max(c14_c4_vals[(fs, r)] for fs in RATES14) - min(c14_c4_vals[(fs, r)] for fs in RATES14) for r in range(5))
check("C14 C4 at 44.1 / 48 / 96 / 192 kHz: the same within 0.05 dB", spread4 <= 0.05, f"largest spread {spread4:.4f} dB")
spread6 = 0.0
for key in set(k[1:] for k in c14_c6):
    ts = [attack_ms(c14_c6[(fs,) + key], fs) for fs in RATES14]
    spread6 = max(spread6, max(ts) - min(ts))
check("C14 C6 at 44.1 / 48 / 96 / 192 kHz: attack times the same within 0.2 ms", spread6 <= 0.2, f"largest spread {spread6:.3f} ms")
for fs in RATES14_LOW:
    k = c14_low[fs]
    nf = int(result(k).get("nonfinite", -1))
    gs = [level(out(k)[:, ch], fs, 440) + 20.0 for ch in (0, 1)]
    check(f"C14 {fs / 1000:g} kHz: every sample finite, a 440 Hz -20 dBFS sine comes out at its level in both channels (+- 0.05 dB)",
          nf == 0 and all(abs(g) <= 0.05 for g in gs), f"non-finite {nf}, level L {gs[0]:+.3f} / R {gs[1]:+.3f} dB")
    kb = c14_low_byp[fs]
    y, x = out(kb), inp(kb)
    lat = int(result(kb).get("latency", 0))
    delayed = np.zeros_like(x)
    delayed[lat:] = x[:len(x) - lat]
    dd = np.abs(y - delayed)
    worst = float(np.max(dd)) if np.all(np.isfinite(dd)) else float("inf")
    check(f"C14 {fs / 1000:g} kHz bypassed: the output is the input delayed by the latency, sample for sample", worst == 0.0,
          f"largest difference {worst:.3e}")
for fs, k in c14_low_lim.items():
    o = level(out(k)[:, 0], fs, 1000)
    check(f"C14 {fs / 1000:g} kHz: limiter LEVEL -14, 50 ms, input -2 dBFS: output -14.0 +- 0.2 dBFS (C5)", abs(o + 14.0) <= 0.2, f"{o:.3f} dBFS")

print("--- B. saturation", flush=True)
S1_WANT = {10: (-1.30, 0.15), 20: (-0.35, 0.10), 50: (-0.06, 0.04), 1000: (0.0, 0.02)}
for (fs, f), k in s1.items():
    g = level(out(k)[:, 0], fs, f) + 40.0
    if f == 20000:
        lo, hi = (-0.20, 0.02) if fs == 48000 else (-0.30, 0.0)
        check(f"S1 {fs / 1000:g} kHz: 20 kHz response in [{lo}, {hi}] dB", lo <= g <= hi, f"{g:+.3f} dB")
    else:
        want, tol = S1_WANT[f]
        check(f"S1 {fs / 1000:g} kHz: {f} Hz response {want:+.2f} +- {tol} dB", abs(g - want) <= tol, f"{g:+.3f} dB")

S2_H2 = {-30.0: -100.1, -18.0: -88.1, -6.0: -75.7, 0.0: -61.9, 4.0: -42.3}
S2_H3 = {0.0: -68.6, 4.0: -45.5}
for lv, k in s2.items():
    _, rel, thd = harm(out(k)[:, 0], FS, 1000)
    check(f"S2 1 kHz {lv:+.0f} dBFS: H2 {S2_H2[lv]} +- 1.5 dBc", abs(rel[0] - S2_H2[lv]) <= 1.5, f"{rel[0]:.1f} dBc")
    if lv in S2_H3:
        check(f"S2 1 kHz {lv:+.0f} dBFS: H3 {S2_H3[lv]} +- 1.5 dBc", abs(rel[1] - S2_H3[lv]) <= 1.5, f"{rel[1]:.1f} dBc")
    if lv == 4.0:
        check("S2 1 kHz +4 dBFS: THD 0.85 .. 1.15 %", 0.85 <= thd * 100 <= 1.15, f"{thd * 100:.3f} %")
    else:
        check(f"S2 1 kHz {lv:+.0f} dBFS: H2 at least 5 dB over H3", rel[0] - rel[1] >= 5.0, f"H2 {rel[0]:.1f}, H3 {rel[1]:.1f} dBc")

S3_WANT = {(20, -30.0): (0.039, None, None), (20, -6.0): (0.617, None, -45.3), (20, 0.0): (3.34, None, -29.8),
           (50, -6.0): (0.068, None, None), (50, 0.0): (0.225, -55.7, -56.3), (100, 0.0): (0.111, None, None)}
for key, k in s3.items():
    f, lv = key
    _, rel, thd = harm(out(k)[:, 0], FS, f)
    want_thd, want2, want3 = S3_WANT[key]
    check(f"S3 {f} Hz {lv:+.0f} dBFS: THD {want_thd} % +- 15 %", abs(thd * 100 / want_thd - 1.0) <= 0.15, f"{thd * 100:.4f} %")
    if want2 is not None:
        check(f"S3 {f} Hz {lv:+.0f} dBFS: H2 {want2} +- 1 dBc", abs(rel[0] - want2) <= 1.0, f"{rel[0]:.1f} dBc")
    if want3 is not None:
        check(f"S3 {f} Hz {lv:+.0f} dBFS: H3 {want3} +- 1 dBc", abs(rel[1] - want3) <= 1.0, f"{rel[1]:.1f} dBc")

for f in (1000, 50):
    _, a, _ = harm(out(s4[(f, -18.0, 12.0)])[:, 0], FS, f)
    _, b, _ = harm(out(s4[(f, -6.0, 0.0)])[:, 0], FS, f)
    dd = max(abs(a[0] - b[0]), abs(a[1] - b[1]))
    check(f"S4 {f} Hz: -18 dBFS with DRIVE +12 = -6 dBFS with DRIVE 0 (H2, H3 within 0.1 dB)", dd <= 0.1,
          f"H2 {a[0]:.2f} / {b[0]:.2f}, H3 {a[1]:.2f} / {b[1]:.2f} dBc")

g5 = {d: level(out(k)[:, 0], FS, 1000) for d, k in s5.items()}
worst5 = max(abs(g5[d] - g5[0.0]) for d in g5)
check("S5 small signal: the level does not depend on DRIVE (-12 / +12 / +18 against 0, +- 0.01 dB)", worst5 <= 0.01, f"worst {worst5:.4f} dB")


def alias_db(y, fs, f):
    n = fs
    seg = np.asarray(y[-n:], dtype=np.float64)
    P = np.abs(np.fft.rfft(seg * np.blackman(n))) ** 2
    fr = np.fft.rfftfreq(n, 1.0 / fs)
    fund = P[int(round(f)) - 4:int(round(f)) + 5].sum()
    band = (fr >= 20) & (fr <= 20000)
    harmonic = np.zeros_like(band)
    k = 1
    while k * f < fs / 2:
        harmonic |= np.abs(fr - k * f) <= 5
        k += 1
    idx = np.where(band & ~harmonic)[0]
    return 10.0 * math.log10(max(P[idx].sum(), 1e-300) / fund)


S6_LIMIT = {(5003, 0.0): -110, (10007, 0.0): -110, (15013, 0.0): -110, (5003, 12.0): -105, (10007, 12.0): -70}
for key, k in s6.items():
    a = alias_db(out(k)[:, 0], FS, key[0])
    if key in S6_LIMIT:
        check(f"S6 aliasing {key[0]} Hz 0 dBFS DRIVE {key[1]:+.0f}: <= {S6_LIMIT[key]} dB", a <= S6_LIMIT[key], f"{a:.1f} dB")
    else:
        print(f"  (S6 aliasing {key[0]} Hz 0 dBFS DRIVE {key[1]:+.0f}: {a:.1f} dB, recorded)", flush=True)

for f, lv, w2, w3 in ((50, -6.0, -55.7, -56.3), (1000, 0.0, -32.4, -35.5)):
    h2s, h3s = [], []
    for fs in RATES7:
        _, rel, _ = harm(out(s7[(fs, f, lv)])[:, 0], fs, f)
        h2s.append(rel[0])
        h3s.append(rel[1])
    spread = max(max(h2s) - min(h2s), max(h3s) - min(h3s))
    check(f"S7 {f} Hz {lv:+.0f} dBFS DRIVE +6 at 44.1 .. 192 kHz: H2 / H3 within 0.2 dB of each other", spread <= 0.2,
          f"H2 {min(h2s):.2f} .. {max(h2s):.2f}, H3 {min(h3s):.2f} .. {max(h3s):.2f} dBc")
    check(f"S7 {f} Hz: H2 {w2} / H3 {w3} +- 1 dBc (48 kHz)", abs(h2s[1] - w2) <= 1.0 and abs(h3s[1] - w3) <= 1.0,
          f"H2 {h2s[1]:.2f}, H3 {h3s[1]:.2f} dBc")

_, rel8, _ = harm(out(s8_off)[:, 0], FS, 1000)
check("S8 SAT off, DRIVE +12, 1 kHz 0 dBFS: H2 and H3 <= -130 dBc", rel8[0] <= -130 and rel8[1] <= -130, f"H2 {rel8[0]:.1f}, H3 {rel8[1]:.1f} dBc")
for to, k in s8_sw.items():
    y = out(k)[:, 0]
    lat = int(result(k).get("latency", 0))
    s0 = int(1.5 * FS) + lat
    ref = max(step_max(y, FS // 2, s0 - 100), step_max(y, s0 + FS // 4, len(y)))
    sw = step_max(y, s0 - 100, s0 + FS // 4)
    check(f"S8 SAT {'on -> off' if to == 0 else 'off -> on'} while playing: largest sample step <= 1.1 x the steady one", sw <= 1.1 * ref,
          f"{sw:.5f} against {ref:.5f}")
y9 = out(s9)[:, 0]
lat9 = int(result(s9).get("latency", 0))
s0 = int(1.5 * FS) + lat9
ref9 = max(step_max(y9, FS // 2, s0 - 100), step_max(y9, s0 + FS // 4, len(y9)))
sw9 = step_max(y9, s0 - 100, s0 + FS // 4)
check("S9 DRIVE -12 -> +18 in one step while playing: largest sample step <= 1.1 x the steady one, output finite",
      sw9 <= 1.1 * ref9 and int(result(s9).get("nonfinite", -1)) == 0, f"{sw9:.5f} against {ref9:.5f}")

lp15 = butter(2, 15.0, "lowpass", fs=FS, output="sos")
for (d, lv), k in s10.items():
    y = out(k)[:, 0]
    w = sosfilt(lp15, sosfilt(lp15, y))
    r = db(np.sqrt(np.mean(w[FS:] ** 2)) / np.sqrt(np.mean(y[FS:] ** 2)))
    lim10 = -28.0 if d == 18.0 else -50.0
    check(f"S10 1 kHz bursts {lv:+.0f} dBFS DRIVE {d:+.0f}: content below 15 Hz <= {lim10} dB of the output", r <= lim10, f"{r:.1f} dB")

for name, k in s11.items():
    nf = int(result(k).get("nonfinite", -1))
    check(f"S11 {name} at DRIVE +18: every output sample finite", nf == 0, f"non-finite {nf}")

times = secms.get(s12, [])
if len(times) >= 120:
    noise_t = float(np.mean(times[0:2]))
    # (the middle one of the twenty seconds: numbers too small for the processor's fast path slow down every one of them,
    #  another program on a shared machine one or two)
    late, slowest = float(np.median(times[100:120])), float(np.max(times[100:120]))
    check("S12 120 s of silence after noise: no slow-down (median of the seconds 100-120 <= 1.5 x the noise)", late <= 1.5 * noise_t,
          f"{late:.2f} ms against {noise_t:.2f} ms per second of audio; the slowest {slowest:.2f} ms")
else:
    check("S12 denormal timing available", False, f"{len(times)} seconds timed")

S13_WANT = {-12.0: 0.018, -6.0: 0.037, 0.0: 0.203}
for pk, k in s13.items():
    y = out(k)[:, 0]
    n = FS
    seg = y[-n:]
    t = np.arange(n) / FS
    amp = lambda f: 2 * abs(np.dot(seg, np.exp(-2j * np.pi * f * t))) / n
    c = amp(7000)
    sb = math.sqrt(sum(amp(7000 + j * 60) ** 2 + amp(7000 - j * 60) ** 2 for j in range(1, 5)))
    imd = 100 * sb / c
    check(f"S13 SMPTE IMD (60 Hz + 7 kHz, 4:1) at {pk:+.0f} dBFS peak: {S13_WANT[pk]} % +- 20 %", abs(imd / S13_WANT[pk] - 1.0) <= 0.2, f"{imd:.4f} %")

print("--- C. the plug-in as a whole", flush=True)
K1_LAT = {8000: 65, 11025: 65, 12000: 65, 16000: 65, 22050: 65, 32000: 65, 44100: 60, 48000: 60, 88200: 49, 96000: 49,
          176400: 0, 192000: 0}
for fs, k in k1.items():
    lat = int(result(k).get("latency", -1))
    check(f"K1 {fs / 1000:g} kHz: latency reported {K1_LAT[fs]} samples", lat == K1_LAT[fs], f"{lat}")
    y, x = out(k)[:, 0], inp(k)[:, 0]
    n = fs
    t = np.arange(n) / fs
    ph = np.angle(np.dot(y[-n:], np.exp(-2j * np.pi * 1000 * t)) / np.dot(x[-n:], np.exp(-2j * np.pi * 1000 * t)))
    cycles = -ph / (2 * np.pi)
    expect_cycles = lat * 1000.0 / fs
    frac = (cycles - expect_cycles + 0.5) % 1.0 - 0.5
    tau = (expect_cycles + frac) * fs / 1000.0
    # (under 22.05 kHz the high-passes' lead at 1 kHz, about 2 us, is more than the delay the pole has at that
    #  internal rate: up to about a hundredth of a sample under the latency, still far from a sample misreported)
    lo = 0.0 if fs >= 22050 else -0.05
    check(f"K1 {fs / 1000:g} kHz: phase delay at 1 kHz - latency in [{lo:g}, 1) samples", lo <= tau - lat < 1.0, f"{tau - lat:+.3f} samples")
for fs, k in k1_imp.items():
    y = out(k)[:, 0]
    lat = int(result(k).get("latency", -1))
    pk = int(np.argmax(np.abs(y))) - fs // 2
    check(f"K1 {fs / 1000:g} kHz: an impulse comes out {lat} samples later", pk == lat, f"peak at {pk}")

y2, x2 = out(k2_exact), inp(k2_exact)
lat = int(result(k2_exact).get("latency", 0))
seg = slice(int(1.2 * FS), len(x2))
delayed = np.zeros_like(x2)
delayed[lat:] = x2[:len(x2) - lat]
diff2 = float(np.max(np.abs(y2[seg] - delayed[seg])))
check("K2 Bypass, after its fade: the output is the input delayed by the latency, sample for sample", diff2 == 0.0, f"largest difference {diff2:.3e}")
for name, k in (("compressing (defaults)", k2_dip), ("COMPRESS off", k2_dip_off)):
    yd = out(k)[:, 0]
    lat = int(result(k).get("latency", 0))
    e = envelope_db(yd)
    s0 = int(1.5 * FS) + lat
    # the lowest the envelope goes while steady before and after (a compressed tone ripples a little) against the
    # lowest it goes during the 20 ms cross-fade
    before = e[s0 - FS // 4:s0 - FS // 20]
    after = e[s0 + FS // 4:s0 + FS // 2]
    floor = min(float(np.min(before)), float(np.min(after)))
    dip = floor - float(np.min(e[s0 - 100:s0 + FS // 10]))
    check(f"K2 switching Bypass on at 1 kHz -6 dBFS, {name}: the level dips at most 0.1 dB below where it is when steady", dip <= 0.1,
          f"{float(np.median(before)):.2f} -> {float(np.median(after)):.2f} dB, dip {dip:.3f} dB")

d3 = out(k3_mix0) - out(k3_off)
r3 = db(np.max(np.abs(d3)) / np.max(np.abs(out(k3_off)))) if np.max(np.abs(d3)) > 0 else -400.0
check("K3 MIX 0 % = COMPRESS and LIMIT off (difference <= -120 dB)", r3 <= -120.0, f"{r3:.1f} dB")
y50 = out(k3_lin[50.0])
y_mix = 0.5 * out(k3_lin[100.0]) + 0.5 * out(k3_lin[0.0])
r3b = db(np.max(np.abs(y50 - y_mix)) / np.max(np.abs(y50)))
gr3 = -12.0 - level(out(k3_lin[100.0])[:, 0], FS, 1000)
check(f"K3 SAT off, GR {gr3:.1f} dB: MIX 50 % = half of 100 % + half of 0 % (difference <= -100 dB)", r3b <= -100.0, f"{r3b:.1f} dB")
yj = out(k3_jump)[:, 0]
lat = int(result(k3_jump).get("latency", 0))
s0 = int(1.5 * FS) + lat
refj = max(step_max(yj, FS // 2, s0 - 100), step_max(yj, s0 + FS // 4, len(yj)))
swj = step_max(yj, s0 - 100, s0 + FS // 4)
check("K3 MIX 100 -> 0 % in one step: largest sample step <= 1.1 x the steady one", swj <= 1.1 * refj, f"{swj:.5f} against {refj:.5f}")

check("K4 16 parameters through a saved state and back (none at its default)", result(k4).get("statemism") == "0" and result(k4).get("nparam") == "16",
      f"mismatches {result(k4).get('statemism')}, parameters {result(k4).get('nparam')}")

if k5_d is not None:
    d5 = out(k5_d) - out(k5_f)
    r5 = db(np.max(np.abs(d5)) / np.max(np.abs(out(k5_f))))
    check("K5 64-bit processing = 32-bit processing (difference <= -110 dB)", r5 <= -110.0 and result(k5_d).get("double") == "1", f"{r5:.1f} dB")
for ln in (0, 1):
    dm = out(k6_mono[ln])[:, 0] - out(k6_stereo[ln])[:, 0]
    r6 = db(np.max(np.abs(dm)) / np.max(np.abs(out(k6_mono[ln])))) if np.max(np.abs(dm)) > 0 else -400.0
    check(f"K6 mono track = left channel of the same stereo input (Link {'on' if ln else 'off'}, <= -120 dB)", r6 <= -120.0, f"{r6:.1f} dB")

y7 = out(k7)
tail_s = float(result(k7).get("tail", 0))
lat = int(result(k7).get("latency", 0))
start = FS + lat + int(round(tail_s * FS))
r7 = db(np.sqrt(np.mean(y7[start:start + FS] ** 2)))
check(f"K7 {tail_s:g} s (the tail the plug-in reports) after the input stops: output <= -100 dBFS RMS", r7 <= -100.0, f"{r7:.1f} dBFS")

T8 = {("Comp Recovery", "a1"): "Auto 1", ("Comp Recovery", "A1"): "Auto 1", ("Comp Recovery", "auto1"): "Auto 1",
      ("Comp Recovery", "auto 1"): "Auto 1", ("Comp Recovery", "a2"): "Auto 2", ("Limit Recovery", "Auto 2"): "Auto 2",
      ("Comp Attack", "fast"): "Fast", ("Limit Attack", "SLOW"): "Slow", ("Limit Level", "-17.4"): "-17.5 dBFS",
      ("Comp Ratio", "1,5"): "1.5:1", ("Comp Ratio", "4"): "4:1", ("Comp Threshold", "-17.4"): "-18 dBFS",
      ("Comp Gain", "+6 dB"): "+6 dB", ("Comp Recovery", "1500"): "1500 ms", ("Drive", "+1.5"): "+1.5 dB", ("Drive", "-0"): "0.0 dB",
      ("Comp Threshold", "24"): "-24 dBFS", ("Limit Level", "10"): "-10.0 dBFS", ("Comp Recovery", "1.5 s"): "1500 ms",
      ("Limit Recovery", "0.2 sec"): "200 ms", ("Comp Recovery", "0,4초"): "400 ms", ("Comp Recovery", "1500 ms"): "1500 ms",
      ("Comp Recovery", "100 밀리초"): "100 ms", ("Comp Gain", "6"): "+6 dB",
      ("Mix", "37.5"): "37.5 %", ("Mix", "150"): "100 %", ("Output", "−3,5"): "-3.5 dB", ("Mix", "abc"): "100 %",
      ("Comp Recovery", "1,500"): "1500 ms", ("Comp Recovery", "1,500 ms"): "1500 ms", ("Comp Recovery", "1 500"): "1500 ms",
      ("Comp Recovery", "0,400 s"): "400 ms", ("Limit Recovery", "1,000"): "800 ms", ("Mix", "1,000"): "1 %", ("Drive", "0,500"): "+0.5 dB",
      ("Output", "1,200.5"): "+12.0 dB", ("Comp Recovery", "ㅁ1"): "Auto 1", ("Comp Recovery", "ㅁ2"): "Auto 2",
      ("Limit Recovery", "며새 2"): "Auto 2", ("Comp Ratio", "4;1"): "4:1", ("Comp Ratio", "4：1"): "4:1", ("Comp Ratio", "4 : 1"): "4:1",
      ("Mix", "1/3"): "1 %", ("Comp Threshold", "－２４"): "-24 dBFS", ("Drive", "＋１．５"): "+1.5 dB", ("Mix", "５０％"): "50 %",
      ("Output", "—3"): "-3.0 dB", ("Output", "- 3"): "-3.0 dB"}
bad8 = [f"{n}={g} -> {texts.get((k8, n, g))} (want {w})" for (n, g), w in T8.items() if texts.get((k8, n, g)) != w]
check(f"K8 typed values ({len(T8)}: a1, auto 1, -17.4, 1,5, 1,500, 1/3, full width, the minus sign, text without a number ...)", not bad8, "; ".join(bad8))
N8 = {"Comp Threshold": "-36 dBFS", "Comp Ratio": "6:1", "Comp Attack": "Fast", "Comp Recovery": "Auto 2", "Comp Gain": "+14 dB",
      "Limit Level": "-15.5 dBFS", "Limit Attack": "Slow", "Limit Recovery": "200 ms", "Drive": "+7.5 dB", "Mix": "37.5 %", "Output": "-3.4 dB"}
bad8 = [f"{n}={g} -> {texts.get((k8_none, n, g))} (set to {w})" for n, w in N8.items() for g in ("dB", "-", "x") if texts.get((k8_none, n, g)) != w]
check(f"K8 text without a number, {len(N8)} parameters away from their defaults: the value each has now", not bad8, "; ".join(bad8))
check("K8 every position of every stepped parameter reads back from its own text",
      result(k8).get("choicemism") == "0" and int(result(k8).get("choicesteps", 0)) == 16 + 5 + 2 + 6 + 11 + 23 + 2 + 6 + 5 * 2,
      f"mismatches {result(k8).get('choicemism')}, positions {result(k8).get('choicesteps')}")
check("K8 no parameter hands the host a unit next to a text that already ends in it", result(k8).get("labels") == "0",
      f"parameters with a unit of their own: {result(k8).get('labels')}")
check("K9 the editor opens in a host window with audio running and closes", "latency" in result(k9))

xrts = [float(result(k).get("xrt", 0)) for k in k10]
check("K10 speed (stereo 48 kHz, block 512, GR about 10 dB, limiter, Auto 1, DRIVE +12): best of 3 >= 6 x real time",
      max(xrts) >= 6.0, " / ".join(f"{v:.1f}" for v in xrts) + " x")

print("ALL OK" if fails == 0 else f"{fails} FAILED", flush=True)
sys.exit(1 if fails else 0)
