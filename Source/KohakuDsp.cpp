#include "KohakuDsp.h"

namespace kohaku
{

namespace
{
    constexpr double kLn10Over20 = 0.11512925464970228;   // ln (10) / 20

    double coeff (double tauSeconds, double fs) noexcept { return 1.0 - std::exp (-1.0 / (tauSeconds * fs)); }
    double dbToGain (double db) noexcept { return std::exp (db * kLn10Over20); }
    double gainToDb (double g) noexcept { return std::log (g) / kLn10Over20; }
}

//==============================================================================
double kneeGr (double e, double R, double K) noexcept
{
    if (e <= 0.0)
        return 0.0;
    const double c = 1.0 - 1.0 / R;
    if (K <= 0.0)
        return (R - 1.0) * e;
    const double eK = K * (1.0 - 0.5 * c);
    if (e < eK)
    {
        const double d = (K / c) * (1.0 - std::sqrt (std::max (0.0, 1.0 - 2.0 * c * e / K)));
        return d - e;
    }
    const double d = K + R * (e - eK);
    return c * (d - 0.5 * K);
}

double settledGr (double d, double R, double K) noexcept
{
    if (d <= 0.0)
        return 0.0;
    const double c = 1.0 - 1.0 / R;
    if (K <= 0.0 || d >= K)
        return c * (d - 0.5 * K);
    return c * d * d / (2.0 * K);
}

// u = x + m * (tanh (x + b) - tb) / s2. f' >= 1, so every step is defined. The start is the small-signal answer
// plus its first correction, kept between G u and u. The error after a step of dx is less than dx^2 (|f'' / 2 f'| =
// m |tanh| sech^2 / (s2 + m sech^2) < 1), so the loop ends as soon as that is under 1e-10 of x, without the further
// step that would only confirm it.
double solveBridge (double u, double m, double tb, double s2, double b, int* iterations) noexcept
{
    const double G = 1.0 / (1.0 + m);
    const double x0 = G * u;
    double x = x0 + (1.0 - G) * (tb * x0 * x0 + x0 * x0 * x0 * (1.0 / 3.0));
    x = u >= 0.0 ? std::clamp (x, x0, u) : std::clamp (x, u, x0);
    const double k = m / s2;
    int it = 0;
    while (it < 8)
    {
        ++it;
        const double t = std::tanh (x + b);
        const double f = x + k * (t - tb) - u;
        const double fp = 1.0 + k * (1.0 - t * t);
        const double dx = f / fp;
        x -= dx;
        if (dx * dx <= 1.0e-10 * std::abs (x) + 1.0e-18)
            break;
    }
    if (iterations != nullptr)
        *iterations = it;
    return x;
}

//==============================================================================
Biquad Biquad::highPass (double fc, double fs) noexcept
{
    const double K = std::tan (kPi * fc / fs), q = std::sqrt (0.5), a0 = 1.0 + K / q + K * K;
    Biquad f;
    f.b0 = 1.0 / a0;
    f.b1 = -2.0 / a0;
    f.b2 = 1.0 / a0;
    f.a1 = 2.0 * (K * K - 1.0) / a0;
    f.a2 = (1.0 - K / q + K * K) / a0;
    return f;
}

Biquad Biquad::lowPass (double fc, double q, double fs) noexcept
{
    const double K = std::tan (kPi * fc / fs), a0 = 1.0 + K / q + K * K;
    Biquad f;
    f.b0 = K * K / a0;
    f.b1 = 2.0 * f.b0;
    f.b2 = f.b0;
    f.a1 = 2.0 * (K * K - 1.0) / a0;
    f.a2 = (1.0 - K / q + K * K) / a0;
    return f;
}

void OnePoleHighPass::setup (double fc, double fs) noexcept
{
    const double w = std::tan (kPi * fc / fs);
    b0 = 1.0 / (1.0 + w);
    a1 = (1.0 - w) / (1.0 + w);
}

//==============================================================================
void Ramp::setup (double sampleRate, double seconds, bool multiplicative) noexcept
{
    steps = std::max (1, (int) std::lround (seconds * sampleRate));
    mult = multiplicative;
    current = target;
    left = 0;
}

void Ramp::setTarget (double v) noexcept
{
    if (v == target)
        return;
    if (left <= 0)
        current = target;
    target = v;
    left = steps;
    if (mult && current > 0.0 && target > 0.0)
        step = std::exp ((std::log (target) - std::log (current)) / (double) steps);
    else
    {
        step = (target - current) / (double) steps;
        if (mult)
        {
            current = target;      // (a multiplicative ramp needs two positive ends: jump)
            left = 0;
        }
    }
}

//==============================================================================
void Iron::sfun (double u, double& v, double& dv) noexcept
{
    const double x = std::abs (u);
    if (x <= 4.0)
    {
        const double x2 = x * x;
        v = x * x2 * (1.0 / 3.0 + 0.2 * x2);
        dv = x2 + x2 * x2;
    }
    else
    {
        v = 226.13333333333333 + 272.0 * (x - 4.0);
        dv = 272.0;
    }
    if (u < 0.0)
        v = -v;
}

void Iron::prepare (double fs, const IronDesign& design) noexcept
{
    T = 1.0 / fs;
    w = 2.0 * kPi * kIronCornerHz;
    a = 0.5 * T * w;
    sig = design.sigma;
    k = design.k;
    b = design.b;
    sfun (b, sb, sdb);      // the same function as below, so that no flux gives exactly no output
    reset();
}

void Iron::reset() noexcept
{
    lam = vprev = Sprev = lastS = 0.0;
    z[0] = z[1] = z[2] = 0.0;
}

bool Iron::isFinite() const noexcept
{
    return std::isfinite (lam) && std::isfinite (vprev) && std::isfinite (Sprev)
        && std::isfinite (z[0]) && std::isfinite (z[1]) && std::isfinite (z[2]);
}

double Iron::process (double vin, double d, double wn) noexcept
{
    const double lk = kIronKneeFlux / d, ilk = d / kIronKneeFlux, inv1k = 1.0 / (1.0 + wn * 3.0 * k), sg = wn * sig, lp = lam;
    double hz = 0.0;
    for (int i = 0; i < 3; ++i)
        hz -= wn * k * z[i];
    const double rhs = lp + 0.5 * T * (vprev + vin);
    double l = (rhs - a * (hz * inv1k + Sprev)) / (1.0 + a);                 // prediction (the last S again)
    double su, dsu;
    sfun (l * ilk + b, su, dsu);
    double S = sg * lk * (su - sb - sdb * l * ilk);
    const double dS = sg * (dsu - sdb);
    l -= (l + a * (l + hz * inv1k + S) - rhs) / (1.0 + a * (1.0 + dS));     // one Newton step
    const double dl = l - lp, sgn = dl >= 0.0 ? 1.0 : -1.0, ad = std::abs (dl);
    double gh = 0.0;
    for (int i = 0; i < 3; ++i)
    {
        const double wi = kIronWidths[i] / d, e = std::exp (-ad / wi);
        z[i] = l - sgn * wi + (z[i] - lp + sgn * wi) * e;
        gh += wn * k * (l - z[i]);
    }
    sfun (l * ilk + b, su, dsu);
    S = sg * lk * (su - sb - sdb * l * ilk);
    Sprev = S;
    lastS = S;
    const double v = vin - w * ((l + gh) * inv1k + S);
    lam = l;
    vprev = v;
    return v;
}

//==============================================================================
void ClassAStage::prepare (double fsInternal) noexcept
{
    hpE = Biquad::highPass (kHighPassHz, fsInternal);
    reset();
}

double ClassAStage::shape (double u) noexcept
{
    const double t = u * (u >= 0.0 ? 0.5 : -1.0);   // 1 / kp, 1 / kn: kp = 2, kn = 1 (the negative side clips first)
    const double t2 = t * t, t6 = t2 * t2 * t2;
    return t6 < 1.0e-4 ? u * (1.0 - t6 / 6.0 + t6 * t6 * (7.0 / 72.0))
                       : u * std::exp (std::log (1.0 + t6) * (-1.0 / 6.0));     // (1 + t6)^(-1/6)
}

double ClassAStage::process (double x, double d, double wn) noexcept
{
    const double A = A0 / d, u = x * d / A0;
    const double s = shape (u);
    const double e = A * (s + c2 * s * s) - x;
    lastResidual = wn * hpE.process (e);
    return x + lastResidual;
}

//==============================================================================
void BridgeCell::prepare (double fsInternal) noexcept
{
    hpB = Biquad::highPass (kHighPassHz, fsInternal);
    reset();
}

double BridgeCell::process (double s, double G, double cvDb, double wn) noexcept
{
    double err = 0.0;
    if (cvDb >= kBridgeMinCvDb && wn > 0.0)
    {
        const double x = solveBridge (s * kBridgeKb, 1.0 / G - 1.0, tb, s2, kBridgeBeta);
        err = x * (1.0 / kBridgeKb) - G * s;
    }
    lastHp = hpB.process (err);     // (input 0 while the bridge is linear: what is left of the distortion dies away)
    return G * s + wn * lastHp;
}

//==============================================================================
bool EngineSettings::samePath (const EngineSettings& o) const noexcept
{
    return compIn == o.compIn && threshold == o.threshold && ratio == o.ratio && compSlow == o.compSlow
        && compRecovery == o.compRecovery && gain == o.gain && limIn == o.limIn && limLevel == o.limLevel && limSlow == o.limSlow
        && limRecovery == o.limRecovery && link == o.link && mix == o.mix && outputDb == o.outputDb;
}

bool EngineSettings::sameReduction (const EngineSettings& o) const noexcept
{
    const bool sameComp = compIn == o.compIn
        && (! compIn || (threshold == o.threshold && ratio == o.ratio && compSlow == o.compSlow && compRecovery == o.compRecovery));
    const bool sameLim = limIn == o.limIn        // (the limiter hears the make-up)
        && (! limIn || (limLevel == o.limLevel && limSlow == o.limSlow && limRecovery == o.limRecovery && (compIn ? gain : 0) == (o.compIn ? o.gain : 0)));
    return sameComp && sameLim && link == o.link;
}

//==============================================================================
void SectionTiming::setRecovery (int position, const double* fixedMs, double rate) noexcept
{
    const int r = std::clamp (position, 0, kNumRecoveries - 1);
    autoRec = r >= kAuto1;
    if (autoRec)
    {
        const auto& a = kAutoRecovery[r - kAuto1];
        k1 = coeff (a.tau1, rate);
        k2 = coeff (a.tau2, rate);
        ks = coeff (a.tauS, rate);
    }
    else
    {
        k1 = coeff (fixedMs[r] * 1.0e-3, rate);
        k2 = ks = 0.0;
    }
}

void SectionTiming::step (Section& q, double D) const noexcept
{
    q.v1 += ka * std::max (0.0, D - q.v1) - k1 * (q.v1 - q.v2);
    if (autoRec)
        q.v2 += k2 * (q.v1 - q.v2) - ks * q.v2;
    else
        q.v2 = 0.0;                                      // fixed recovery: the second capacitor is out of circuit
    if (! std::isfinite (q.v1) || ! std::isfinite (q.v2))
        q = {};
    if (q.v1 < 1.0e-9) q.v1 = 0.0;                       // nothing left: no denormals
    if (q.v2 < 1.0e-9) q.v2 = 0.0;
}

//==============================================================================
void GainPath::prepare (double hostRate, double internalRate, int numChannels) noexcept
{
    fsI = internalRate;
    nCh = numChannels;
    for (int c = 0; c < kMaxChannels; ++c)
    {
        slowHp[c].setup (kSlowHighPassHz, fsI);
        bridge[c].prepare (fsI);
    }
    makeUp.setup (fsI, kRampSeconds);
    mix.setup (fsI, kRampSeconds);
    link.setup (fsI, kRampSeconds);
    output.setup (hostRate, kRampSeconds);
}

void GainPath::set (const EngineSettings& s, bool ramped) noexcept
{
    st = s;
    const int r = std::clamp (st.ratio, 0, kNumRatios - 1);
    compT.thrDb = thresholdDb (std::clamp (st.threshold, 0, kNumThresholds - 1));
    compThrLin = dbToGain (compT.thrDb);
    compRatio = kRatios[r];
    compT.ka = coeff ((st.compSlow ? kCompAttackSlowMs[r] : kCompAttackFastMs[r]) * 1.0e-3, fsI);
    compT.setRecovery (st.compRecovery, kCompRecoveryMs, fsI);
    limT.thrDb = limLevelDb (std::clamp (st.limLevel, 0, kNumLimLevels - 1));
    limThrLin = dbToGain (limT.thrDb);
    limT.ka = coeff ((st.limSlow ? kLimAttackSlowMs : kLimAttackFastMs) * 1.0e-3, fsI);
    limT.setRecovery (st.limRecovery, kLimRecoveryMs, fsI);

    auto move = [ramped] (Ramp& ramp, double v) { if (ramped) ramp.setTarget (v); else ramp.setCurrentAndTarget (v); };
    move (makeUp, dbToGain (st.compIn ? gainDb (std::clamp (st.gain, 0, kNumGains - 1)) : 0.0));    // GAIN only while COMPRESS is in
    move (mix, std::clamp (st.mix, 0.0, 1.0));
    move (link, st.link && nCh == 2 ? 1.0 : 0.0);
    move (output, dbToGain (std::clamp (st.outputDb, kOutputMinDb, kOutputMaxDb)));
}

void GainPath::resetChannel (int c) noexcept
{
    slowHp[c].reset();
    comp[c] = {};
    lim[c] = {};
    bridge[c].reset();
    cPrev[c] = lPrev[c] = 0.0;
    cv[c] = heat[c] = 0.0;
}

bool GainPath::channelIsFinite (int c) const noexcept
{
    return std::isfinite (slowHp[c].xPrev) && std::isfinite (slowHp[c].yPrev)
        && std::isfinite (comp[c].v1) && std::isfinite (comp[c].v2) && std::isfinite (lim[c].v1) && std::isfinite (lim[c].v2)
        && bridge[c].hpB.isFinite() && std::isfinite (cPrev[c]) && std::isfinite (lPrev[c]);
}

void GainPath::process (const double* s, double wn, double* y) noexcept
{
    const double mx = mix.next(), lk = link.next(), gm = makeUp.next();

    // side chains: both are fed back (they hear the previous sample of what they control). A section that is out has
    // no reduction: it is switched out by a cross-fade to a path that starts without it.
    for (int c = 0; c < nCh; ++c)
    {
        const double hp = slowHp[c].process (cPrev[c]);     // always running: no stale state when Slow is picked
        if (st.compIn)
        {
            const double a = std::abs (st.compSlow ? hp : cPrev[c]);
            double D = 0.0;
            if (a > compThrLin)
            {
                D = std::min (kneeGr (20.0 * std::log10 (a) - compT.thrDb, compRatio, kKneeDb), kMaxGrDb);
                if (! std::isfinite (D))
                    D = 0.0;
            }
            compT.step (comp[c], D);
        }
        if (st.limIn)
        {
            const double a = std::abs (lPrev[c]);
            double D = 0.0;
            if (a > limThrLin)
            {
                D = std::min (kneeGr (20.0 * std::log10 (a) - limT.thrDb, kLimRatio, 0.0), kMaxGrDb);
                if (! std::isfinite (D))
                    D = 0.0;
            }
            limT.step (lim[c], D);
        }
        cv[c] = std::max (comp[c].v1, lim[c].v1);
    }
    if (nCh == 2)
    {
        const double linked = std::max (cv[0], cv[1]);
        cv[0] += lk * (linked - cv[0]);
        cv[1] += lk * (linked - cv[1]);
    }

    for (int c = 0; c < nCh; ++c)
    {
        cv[c] = std::clamp (cv[c], 0.0, kMaxGrDb);
        const double G = std::exp (-cv[c] * kLn10Over20);
        const double yb = bridge[c].process (s[c], G, cv[c], wn);
        cPrev[c] = yb;
        const double ym = yb * gm;
        lPrev[c] = ym;                                       // the limiter hears the make-up output, before Mix
        y[c] = mx * ym + (1.0 - mx) * s[c];
        heat[c] = mx * gm * wn * bridge[c].lastHp;
    }
}

//==============================================================================
void Engine::prepare (double hostRate, int f, int numChannels, int maxBlockSize, int extraDelay, int outputDelay)
{
    fs = hostRate;
    factor = std::max (1, f);
    fsI = fs * factor;
    nCh = std::clamp (numChannels, 1, kMaxChannels);
    maxBlock = std::max (1, maxBlockSize);
    for (auto* v : { &driveNow, &satNow, &outNow, &outNew, &outOld })
        v->assign ((size_t) maxBlock, 1.0);
    outRing.assign ((size_t) std::max (0, outputDelay), 1.0);
    cellSamples = std::max (1, (int) std::lround (kCellSeconds * fs));

    for (int c = 0; c < kMaxChannels; ++c)
    {
        dcIn[c] = Biquad::highPass (2.0, fs);
        dcOut[c] = Biquad::highPass (2.0, fs);
        ironIn[c].prepare (fs, kInputIron);
        ironOut[c].prepare (fs, kOutputIron);
        classA[c].prepare (fsI);
        hfPole[c] = Biquad::lowPass (std::min (kHfPoleHz, kHfPoleMaxOfRate * fsI), kHfPoleQ, fsI);
        delayLine[c].assign ((size_t) std::max (1, extraDelay), 0.0);
        cells[c].assign ((size_t) kCells, Cell());
        cellHp[c].setup (kSlowHighPassHz, fs);
    }
    delayLen = std::max (0, extraDelay);

    for (auto& p : path)
        p.prepare (fs, fsI, nCh);
    drive.setup (fs, kDriveRampSeconds, true);
    sat.setup (fs, kRampSeconds);
    fadeSamples = std::max (1, (int) std::lround (kFadeSeconds * fsI));
    const auto s = path[current].st;
    reset (s);
}

void Engine::reset (const EngineSettings& s) noexcept
{
    auto& p = path[current];
    p.set (s, false);
    drive.setCurrentAndTarget (dbToGain (std::clamp (s.driveDb, kDriveMinDb, kDriveMaxDb)));
    sat.setCurrentAndTarget (s.sat ? 1.0 : 0.0);
    fading = switchPending = false;
    std::fill (outRing.begin(), outRing.end(), p.output.getTarget());
    outPos = delayPos = cellPos = cellCount = cellFill = 0;
    for (int c = 0; c < kMaxChannels; ++c)
    {
        resetChannel (c);
        grDb[c] = 0.0;
    }
    compGrDb = limGrDb = 0.0;
    heatDb = -120.0;
}

void Engine::resetChannel (int c) noexcept
{
    dcIn[c].reset();
    dcOut[c].reset();
    ironIn[c].reset();
    ironOut[c].reset();
    classA[c].reset();
    hfPole[c].reset();
    for (auto& p : path)
        p.resetChannel (c);
    std::fill (delayLine[c].begin(), delayLine[c].end(), 0.0);
    std::fill (cells[c].begin(), cells[c].end(), Cell());
    cellHp[c].reset();
    cellFull[c] = cellSlow[c] = 0.0;
    eA[c] = eB[c] = eI[c] = eY[c] = 0.0;
}

bool Engine::channelIsFinite (int c) const noexcept
{
    bool ok = dcIn[c].isFinite() && dcOut[c].isFinite() && ironIn[c].isFinite() && ironOut[c].isFinite()
           && classA[c].hpE.isFinite() && hfPole[c].isFinite() && path[current].channelIsFinite (c)
           && (! fading || path[1 - current].channelIsFinite (c));
    for (double v : delayLine[c])
        ok = ok && std::isfinite (v);
    return ok;
}

//==============================================================================
// COMPRESS IN and LIMIT IN, and controls that no hand turns within one block: two stepped ones, or a stepped one with a
// jump of MIX or OUTPUT, or both of those. (A host that automates OUTPUT or MIX moves them in small steps.)
bool Engine::isSwitch (const EngineSettings& a, const EngineSettings& b) noexcept
{
    if (a.compIn != b.compIn || a.limIn != b.limIn)
        return true;
    const int moved = (int) (a.threshold != b.threshold) + (int) (a.ratio != b.ratio) + (int) (a.compSlow != b.compSlow)
                    + (int) (a.compRecovery != b.compRecovery) + (int) (a.gain != b.gain) + (int) (a.limLevel != b.limLevel)
                    + (int) (a.limSlow != b.limSlow) + (int) (a.limRecovery != b.limRecovery) + (int) (a.link != b.link)
                    + (int) (std::abs (a.mix - b.mix) > 0.1) + (int) (std::abs (a.outputDb - b.outputDb) > 1.0);
    return moved >= 2;
}

void Engine::set (const EngineSettings& s, bool atOnce) noexcept
{
    auto& p = path[current];
    switchPending = switchPending || atOnce;
    if (s.samePath (p.st))
    {
        switchPending = false;
        p.st = s;
    }
    else if (switchPending || isSwitch (p.st, s))
    {
        if (fading)
            return;         // one at a time: taken up by the first block after it
        switchPending = false;
        startFade (s);
    }
    else
    {
        p.set (s, true);
    }
    drive.setTarget (dbToGain (std::clamp (s.driveDb, kDriveMinDb, kDriveMaxDb)));
    sat.setTarget (s.sat ? 1.0 : 0.0);
}

// The old settings go on as they were, with their own gain reduction and make-up, and fade out; the new ones start with
// theirs and fade in. Both are the same sound at two levels, so the level goes from the one to the other without passing
// either, whatever has been switched together. (Ramps and a section's release on separate clocks add up to bursts:
// 9 dB over both settings with GAIN +20 dB against OUTPUT -20 dB.)
void Engine::startFade (const EngineSettings& s) noexcept
{
    const auto& from = path[current];
    auto& to = path[1 - current];
    to = from;
    to.set (s, false);
    if (! s.sameReduction (from.st))
    {
        settle (to);
        for (int c = 0; c < nCh; ++c)       // what the side chains heard last, at the new level
        {
            const double g = dbToGain (from.cv[c] - to.cv[c]);
            to.cPrev[c] *= g;
            to.lPrev[c] = to.cPrev[c] * to.makeUp.getTarget();
            to.slowHp[c].xPrev *= g;
            to.slowHp[c].yPrev *= g;
        }
    }
    current = 1 - current;
    fadePos = 0;
    fading = true;
}

// The gain reduction these settings would have by now: their side chains run through the level history, in its steps of
// 4 ms. In one such step a feedback loop follows the level by itself, so the sections work on the settled curve here, with
// the attack of the closed loop (its time constant over the ratio, for the part of a wave that is near its peak).
void Engine::settle (GainPath& p) const noexcept
{
    const auto& s = p.st;
    for (int c = 0; c < kMaxChannels; ++c)
    {
        p.comp[c] = p.lim[c] = {};
        p.cv[c] = 0.0;
    }
    if (! s.compIn && ! s.limIn)
        return;

    constexpr double kPeakShare = 0.35;
    const double rate = fs / cellSamples, gmDb = gainToDb (p.makeUp.getTarget());
    const int r = std::clamp (s.ratio, 0, kNumRatios - 1);
    SectionTiming ct = p.compT, lt = p.limT;
    ct.setRecovery (s.compRecovery, kCompRecoveryMs, rate);
    lt.setRecovery (s.limRecovery, kLimRecoveryMs, rate);
    ct.ka = coeff ((s.compSlow ? kCompAttackSlowMs[r] : kCompAttackFastMs[r]) * 1.0e-3 / (p.compRatio * kPeakShare), rate);
    lt.ka = coeff (kLimAttackNominalMs[s.limSlow ? 1 : 0] * 0.5e-3, rate);

    // fixed recoveries remember no further back than a few times their length
    const bool longMemory = (s.compIn && ct.autoRec) || (s.limIn && lt.autoRec);
    const double fixedMs = std::max (s.compIn && ! ct.autoRec ? kCompRecoveryMs[std::clamp (s.compRecovery, 0, 3)] : 0.0,
                                     s.limIn && ! lt.autoRec ? kLimRecoveryMs[std::clamp (s.limRecovery, 0, 3)] : 0.0);
    const int n = std::min (cellCount, longMemory ? kCells : (int) (6.0e-3 * fixedMs * rate) + 1);
    auto dbOf = [] (double v) { return v > 1.0e-10 ? 20.0 * std::log10 (v) : -200.0; };

    double cv[kMaxChannels] {};
    for (int k = n; k >= 0; --k)            // k steps ago; 0 = the one under way
    {
        for (int c = 0; c < nCh; ++c)
        {
            const Cell cell = k > 0 ? cells[c][(size_t) ((cellPos - k + kCells) % kCells)]
                                    : Cell { (float) dbOf (cellFull[c]), (float) dbOf (cellSlow[c]) };
            if (s.compIn)
            {
                const double d = (double) (s.compSlow ? cell.slow : cell.full) - ct.thrDb;
                double D = settledGr (d, p.compRatio, kKneeDb);
                if (cv[c] > p.comp[c].v1)       // (something else holds the level lower than this section would)
                    D = std::min (D, kneeGr (d - cv[c], p.compRatio, kKneeDb));
                ct.step (p.comp[c], std::min (D, kMaxGrDb));
            }
            if (s.limIn)
            {
                const double d = (double) cell.full + gmDb - lt.thrDb;
                double D = settledGr (d, kLimRatio, 0.0);
                if (cv[c] > p.lim[c].v1)
                    D = std::min (D, kneeGr (d - cv[c], kLimRatio, 0.0));
                lt.step (p.lim[c], std::min (D, kMaxGrDb));
            }
        }
        for (int c = 0; c < nCh; ++c)
            cv[c] = std::max (p.comp[c].v1, p.lim[c].v1);
        if (nCh == 2 && s.link)
            cv[0] = cv[1] = std::max (cv[0], cv[1]);
    }
    for (int c = 0; c < nCh; ++c)
        p.cv[c] = std::clamp (cv[c], 0.0, kMaxGrDb);
}

double Engine::fadeWeight (int internalSample) const noexcept
{
    return std::min (1.0, (double) (fadePos + internalSample) / (double) fadeSamples);
}

//==============================================================================
void Engine::processInput (double* const* ch, int n) noexcept
{
    for (int c = 0; c < kMaxChannels; ++c)
    {
        grDb[c] = 0.0;
        eA[c] = eB[c] = eI[c] = eY[c] = 0.0;
    }
    compGrDb = limGrDb = 0.0;

    const double wc = 2.0 * kPi * kIronCornerHz;
    for (int i = 0; i < n; ++i)
    {
        const double d = drive.next(), wn = sat.next();
        driveNow[(size_t) i] = d;
        satNow[(size_t) i] = wn;
        const double out = outNew[(size_t) i] = path[current].output.next();
        outNow[(size_t) i] = out;
        if (fading)
        {
            const double a = fadeWeight (i * factor), old = outOld[(size_t) i] = path[1 - current].output.next();
            if (a < 1.0)
                outNow[(size_t) i] = old + a * (out - old);
        }
        for (int c = 0; c < nCh; ++c)
        {
            double x = std::clamp (ch[c][i], -kWetLimit, kWetLimit);
            x = dcIn[c].process (x);
            if (useIron)
            {
                x = ironIn[c].process (x, d, wn);
                const double s = wc * ironIn[c].lastS;
                eI[c] += s * s;
            }
            ch[c][i] = x;
            cellFull[c] = std::max (cellFull[c], std::abs (x));
            cellSlow[c] = std::max (cellSlow[c], std::abs (cellHp[c].process (x)));
        }
        if (++cellFill >= cellSamples)
            endCell();
    }
}

// (the level history: see Cell)
void Engine::endCell() noexcept
{
    auto dbOf = [] (double v) { return v > 1.0e-10 ? (float) (20.0 * std::log10 (v)) : -200.0f; };
    for (int c = 0; c < nCh; ++c)
    {
        cells[c][(size_t) cellPos] = { dbOf (cellFull[c]), dbOf (cellSlow[c]) };
        cellFull[c] = cellSlow[c] = 0.0;
    }
    cellPos = (cellPos + 1) % kCells;
    cellCount = std::min (cellCount + 1, kCells);
    cellFill = 0;
}

void Engine::processInternal (double* const* ch, int nI) noexcept
{
    const double invF = 1.0 / (double) factor;
    auto& p = path[current];
    auto& old = path[1 - current];
    for (int i = 0; i < nI; ++i)
    {
        const auto h = (size_t) (i / factor);
        const double d = driveNow[h], wn = satNow[h];
        double s[kMaxChannels] {}, y[kMaxChannels] {}, heat[kMaxChannels] {}, cv[kMaxChannels] {};
        for (int c = 0; c < nCh; ++c)
            s[c] = ch[c][i];

        p.process (s, wn, y);
        double compGr = 0.0, limGr = 0.0;
        for (int c = 0; c < nCh; ++c)
        {
            heat[c] = p.heat[c];
            cv[c] = p.cv[c];
            compGr = std::max (compGr, p.comp[c].v1);
            limGr = std::max (limGr, p.lim[c].v1);
        }
        if (fading && fadePos + i < fadeSamples)
        {
            // OUTPUT comes after this (outNow, travelling with the audio), so each setting's part is taken in here by
            // its own OUTPUT gain over the one that will be applied: the two parts add up to 1 at any time
            double yOld[kMaxChannels] {}, compOld = 0.0, limOld = 0.0;
            old.process (s, wn, yOld);
            const double a = fadeWeight (i), inNew = a * outNew[h] / outNow[h], inOld = (1.0 - a) * outOld[h] / outNow[h];
            for (int c = 0; c < nCh; ++c)
            {
                y[c] = inNew * y[c] + inOld * yOld[c];
                heat[c] = inNew * heat[c] + inOld * old.heat[c];
                cv[c] += (1.0 - a) * (old.cv[c] - cv[c]);
                compOld = std::max (compOld, old.comp[c].v1);
                limOld = std::max (limOld, old.lim[c].v1);
            }
            compGr += (1.0 - a) * (compOld - compGr);
            limGr += (1.0 - a) * (limOld - limGr);
        }
        compGrDb = std::max (compGrDb, compGr);
        limGrDb = std::max (limGrDb, limGr);

        for (int c = 0; c < nCh; ++c)
        {
            grDb[c] = std::max (grDb[c], cv[c]);
            double yc = y[c];
            if (useClassA)
            {
                yc = classA[c].process (yc, d, wn);
                eA[c] += classA[c].lastResidual * classA[c].lastResidual * invF;
            }
            eB[c] += heat[c] * heat[c] * invF;
            yc = hfPole[c].process (yc);
            if (delayLen > 0)
                std::swap (yc, delayLine[c][(size_t) delayPos]);
            ch[c][i] = yc;
        }
        if (delayLen > 0 && ++delayPos == delayLen)
            delayPos = 0;
    }
    if (fading && (fadePos += nI) >= fadeSamples)
        fading = false;
}

void Engine::processOutput (double* const* ch, int n) noexcept
{
    const double wc = 2.0 * kPi * kIronCornerHz;
    for (int i = 0; i < n; ++i)
    {
        const double d = driveNow[(size_t) i], wn = satNow[(size_t) i];
        double og = outNow[(size_t) i];
        if (! outRing.empty())
        {
            std::swap (og, outRing[(size_t) outPos]);
            if (++outPos == (int) outRing.size())
                outPos = 0;
        }
        for (int c = 0; c < nCh; ++c)
        {
            double x = dcOut[c].process (ch[c][i]);
            if (useIron)
            {
                x = ironOut[c].process (x, d, wn);
                const double s = wc * ironOut[c].lastS;
                eI[c] += s * s;
            }
            eY[c] += x * x;
            ch[c][i] = x * og;
        }
    }

    heatDb = -120.0;
    for (int c = 0; c < nCh; ++c)
    {
        const double num = eA[c] + eB[c] + eI[c];
        if (eY[c] >= 1.0e-12 * (double) std::max (1, n) && num > 0.0)
            heatDb = std::max (heatDb, std::max (-120.0, 10.0 * std::log10 (num / eY[c])));
    }
}

} // namespace kohaku
