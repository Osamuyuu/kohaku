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
void Engine::prepare (double hostRate, int f, int numChannels, int maxBlockSize, int extraDelay)
{
    fs = hostRate;
    factor = std::max (1, f);
    fsI = fs * factor;
    nCh = std::clamp (numChannels, 1, kMaxChannels);
    maxBlock = std::max (1, maxBlockSize);
    driveNow.assign ((size_t) maxBlock, 1.0);
    satNow.assign ((size_t) maxBlock, 1.0);
    outNow.assign ((size_t) maxBlock, 1.0);
    releaseSamples = std::max (1, (int) std::lround (kRampSeconds * fsI));

    for (int c = 0; c < kMaxChannels; ++c)
    {
        dcIn[c] = Biquad::highPass (2.0, fs);
        dcOut[c] = Biquad::highPass (2.0, fs);
        ironIn[c].prepare (fs, kInputIron);
        ironOut[c].prepare (fs, kOutputIron);
        slowHp[c].setup (kSlowHighPassHz, fsI);
        bridge[c].prepare (fsI);
        classA[c].prepare (fsI);
        hfPole[c] = Biquad::lowPass (std::min (kHfPoleHz, kHfPoleMaxOfRate * fsI), kHfPoleQ, fsI);
        delayLine[c].assign ((size_t) std::max (1, extraDelay), 0.0);
    }
    delayLen = std::max (0, extraDelay);
    delayPos = 0;

    drive.setup (fs, kDriveRampSeconds, true);
    sat.setup (fs, kRampSeconds);
    output.setup (fs, kRampSeconds);
    for (auto& m : makeUp)
        m.ramp.setup (fsI, kRampSeconds);
    mix.setup (fsI, kRampSeconds);
    linkRamp.setup (fsI, kRampSeconds);
    offK1 = coeff (kSectionOffTau, fsI);
    reset (st);
}

void Engine::updateCoefficients() noexcept
{
    const int r = std::clamp (st.ratio, 0, kNumRatios - 1);
    compThrDb = thresholdDb (std::clamp (st.threshold, 0, kNumThresholds - 1));
    compThrLin = dbToGain (compThrDb);
    compRatio = kRatios[r];
    compKa = coeff ((st.compSlow ? kCompAttackSlowMs[r] : kCompAttackFastMs[r]) * 1.0e-3, fsI);
    const int cr = std::clamp (st.compRecovery, 0, kNumRecoveries - 1);
    compAuto = cr >= kAuto1;
    if (compAuto)
    {
        const auto& a = kAutoRecovery[cr - kAuto1];
        compK1 = coeff (a.tau1, fsI);
        compK2 = coeff (a.tau2, fsI);
        compKs = coeff (a.tauS, fsI);
    }
    else
    {
        compK1 = coeff (kCompRecoveryMs[cr] * 1.0e-3, fsI);
        compK2 = compKs = 0.0;
    }

    limThrDb = limLevelDb (std::clamp (st.limLevel, 0, kNumLimLevels - 1));
    limThrLin = dbToGain (limThrDb);
    limKa = coeff ((st.limSlow ? kLimAttackSlowMs : kLimAttackFastMs) * 1.0e-3, fsI);
    const int lr = std::clamp (st.limRecovery, 0, kNumRecoveries - 1);
    limAuto = lr >= kAuto1;
    if (limAuto)
    {
        const auto& a = kAutoRecovery[lr - kAuto1];
        limK1 = coeff (a.tau1, fsI);
        limK2 = coeff (a.tau2, fsI);
        limKs = coeff (a.tauS, fsI);
    }
    else
    {
        limK1 = coeff (kLimRecoveryMs[lr] * 1.0e-3, fsI);
        limK2 = limKs = 0.0;
    }
}

void Engine::set (const EngineSettings& s) noexcept
{
    const bool limiterOut = st.limIn && ! s.limIn, compressorOut = makeUpIn && ! s.compIn;
    const bool compressorIn = ! makeUpIn && s.compIn;
    st = s;
    updateCoefficients();
    drive.setTarget (dbToGain (std::clamp (st.driveDb, kDriveMinDb, kDriveMaxDb)));
    sat.setTarget (st.sat ? 1.0 : 0.0);
    output.setTarget (dbToGain (std::clamp (st.outputDb, kOutputMinDb, kOutputMaxDb)));
    mix.setTarget (std::clamp (st.mix, 0.0, 1.0));
    linkRamp.setTarget (st.link && nCh == 2 ? 1.0 : 0.0);

    // make-up: GAIN only while COMPRESS is in
    makeUpTargetDb = st.compIn ? gainDb (std::clamp (st.gain, 0, kNumGains - 1)) : 0.0;
    const double target = dbToGain (makeUpTargetDb);
    if (st.compIn != makeUpIn)
    {
        makeUpIn = st.compIn;
        makeUpLimIn = st.limIn;     // (what the limiter holds counts as staying only while LIMIT is in)
        for (int c = 0; c < kMaxChannels; ++c)
        {
            auto& m = makeUp[c];
            m.comingIn = makeUpIn;
            if (makeUpIn)
            {
                m.startDb = gainToDb (m.gain);
                m.startShare = compShareOf (c);
                m.ramp.setCurrentAndTarget (m.gain);
                m.ramp.setTarget (target);
            }
            else
            {
                // as much of the make-up as the reduction that goes away with the compressor goes with it; whatever
                // is over that ramps out like a GAIN change
                const double nowDb = std::max (0.0, gainToDb (m.gain)), share = compShareOf (c);
                const double matched = std::min (nowDb, share);
                m.outShare = m.lastShare = share;
                m.outRatio = share > 0.0 ? matched / share : 0.0;
                m.ramp.setCurrentAndTarget (dbToGain (nowDb - matched));
                m.ramp.setTarget (1.0);
            }
        }
    }
    else if (makeUpIn)
    {
        for (auto& m : makeUp)
            m.ramp.setTarget (target);
    }

    for (auto& r : release)     // a section that is in moves by itself
    {
        if (st.limIn)
            r.lim0 = 0.0;
        if (st.compIn)
            r.comp0 = 0.0;
    }
    if (limiterOut || compressorOut)
        armRelease (limiterOut, compressorOut, compressorIn);
}

// LIMIT IN or COMPRESS IN switched out lets go in 5 ms, GAIN, OUTPUT and MIX take 20 ms. Changed together (an A / B
// switch, Undo), the reduction would be gone long before the level it was holding down is: a burst of up to 18 dB over
// both settings. So the section then gives back only as many dB as the ramps have taken away so far, for the 20 ms they
// last. (A limit in time, not "while a ramp moves": a host that automates OUTPUT keeps that ramp moving for as long as
// it likes.) COMPRESS IN out takes the make-up along with the reduction by itself (nextMakeUp), and COMPRESS IN in
// brings it: with those only a lower OUTPUT or MIX calls for this.
void Engine::armRelease (bool limiterOut, bool compressorOut, bool compressorIn) noexcept
{
    const bool outDown = output.isMoving() && output.getTarget() < output.getCurrent();
    const bool mixDown = mix.isMoving() && mix.getTarget() < mix.getCurrent();
    for (int c = 0; c < kMaxChannels; ++c)
    {
        const auto& m = makeUp[c];
        const bool makeUpDown = compressorOut || compressorIn ? false
                              : makeUpIn ? m.ramp.isMoving() && m.ramp.getTarget() < m.gain
                                         : m.ramp.isMoving() || m.outShare > 0.0;
        if (outDown || mixDown || makeUpDown)
        {
            auto& r = release[c];
            const bool running = r.left > 0;        // (the other section went out a moment ago: it goes on)
            r = { limiterOut || (running && r.lim0 > 0.0) ? lim[c].v1 : 0.0, compressorOut || (running && r.comp0 > 0.0) ? comp[c].v1 : 0.0,
                  gainToDb (m.gain), 0.0, releaseSamples };
        }
    }
    relOutDb0 = gainToDb (output.getCurrent());
    relMix0 = mix.getCurrent();
}

void Engine::paceRelease (int c, int h, double mixNow) noexcept
{
    auto& r = release[c];
    if (r.left <= 0 || --r.left <= 0)
        return;
    double down = std::max (0.0, r.makeUpDb0 - gainToDb (makeUp[c].gain))
                + std::max (0.0, relOutDb0 - gainToDb (outNow[(size_t) h]));
    if (relMix0 > 0.0)
        down += std::max (0.0, gainToDb (relMix0 / std::max (mixNow, 1.0e-9)));
    r.taken = std::max (r.taken, down);       // (GAIN turned up again does not bring reduction back)
    lim[c].v1 = std::max (lim[c].v1, r.lim0 - r.taken);
    comp[c].v1 = std::max (comp[c].v1, r.comp0 - r.taken);
}

void Engine::reset (const EngineSettings& s) noexcept
{
    set (s);
    for (auto* r : { &drive, &sat, &output, &mix, &linkRamp })
        r->setCurrentAndTarget (r->getTarget());
    makeUpLimIn = st.limIn;
    for (auto& m : makeUp)
    {
        m.gain = dbToGain (makeUpTargetDb);
        m.ramp.setCurrentAndTarget (m.gain);
        m.outShare = m.outRatio = m.lastShare = 0.0;
        m.comingIn = false;
    }
    for (int c = 0; c < kMaxChannels; ++c)
        resetChannel (c);
    delayPos = 0;
    for (int c = 0; c < kMaxChannels; ++c)
        grDb[c] = 0.0;
    compGrDb = limGrDb = 0.0;
    heatDb = -120.0;
}

void Engine::resetChannel (int c) noexcept
{
    dcIn[c].reset();
    dcOut[c].reset();
    ironIn[c].reset();
    ironOut[c].reset();
    slowHp[c].reset();
    comp[c] = {};
    lim[c] = {};
    bridge[c].reset();
    classA[c].reset();
    hfPole[c].reset();
    cPrev[c] = lPrev[c] = 0.0;
    lastCv[c] = lastLimCv[c] = 0.0;
    release[c] = {};
    std::fill (delayLine[c].begin(), delayLine[c].end(), 0.0);
    eA[c] = eB[c] = eI[c] = eY[c] = 0.0;
}

bool Engine::channelIsFinite (int c) const noexcept
{
    bool ok = dcIn[c].isFinite() && dcOut[c].isFinite() && ironIn[c].isFinite() && ironOut[c].isFinite()
           && std::isfinite (slowHp[c].xPrev) && std::isfinite (slowHp[c].yPrev)
           && std::isfinite (comp[c].v1) && std::isfinite (comp[c].v2) && std::isfinite (lim[c].v1) && std::isfinite (lim[c].v2)
           && bridge[c].hpB.isFinite() && classA[c].hpE.isFinite() && hfPole[c].isFinite()
           && std::isfinite (cPrev[c]) && std::isfinite (lPrev[c]);
    for (double v : delayLine[c])
        ok = ok && std::isfinite (v);
    return ok;
}

void Engine::stepSection (Section& q, double D, double ka, bool autoRec, double k1, double k2, double ks) noexcept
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

// The compressor's share of the reduction the bridge applies (dB, last sample): what the reduction loses when the
// compressor section lets go. What the limiter holds stays, while LIMIT is in.
double Engine::compShareOf (int c) const noexcept
{
    return std::max (0.0, lastCv[c] - (makeUpLimIn ? lastLimCv[c] : 0.0));
}

// The make-up for this sample. COMPRESS IN changes the gain reduction and the make-up at once; moved on separate
// clocks (the reduction's 5 ms discharge against a 20 ms ramp) the level would swell over both settings' levels
// on the way out and dip under them on the way in. So while it switches, the make-up moves with the compressor's
// share of the reduction: switched out, as much of it as that share goes down with the share (and at the section's
// 5 ms rate should the share stop falling), and whatever is over the share ramps out over 20 ms like a GAIN change;
// switched in, it makes up the share as fast as that builds up (up to GAIN at most), and the ramp takes it the rest
// of the way.
double Engine::nextMakeUp (int c, double cvNow, double limCvNow) noexcept
{
    auto& m = makeUp[c];
    lastCv[c] = cvNow;
    lastLimCv[c] = limCvNow;
    if (makeUpIn)
    {
        double g = m.ramp.next();
        if (m.comingIn)
        {
            g = std::max (g, dbToGain (std::min (m.startDb + (compShareOf (c) - m.startShare), makeUpTargetDb)));
            if (! m.ramp.isMoving())
                m.comingIn = false;
        }
        m.gain = g;
    }
    else
    {
        if (m.outShare > 0.0)
        {
            const double share = compShareOf (c);
            if (share < m.lastShare)
                m.outShare = std::min (m.outShare, share);                      // down with the share
            else
                m.outShare = std::min (share, m.outShare * (1.0 - offK1));      // the share stays: go at 5 ms anyway
            m.lastShare = share;
            if (m.outShare < 1.0e-9)
                m.outShare = 0.0;
        }
        m.gain = dbToGain (m.outRatio * m.outShare) * m.ramp.next();   // (1 exactly once both are done)
    }
    return m.gain;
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
    blockN = n;

    const double wc = 2.0 * kPi * kIronCornerHz;
    for (int i = 0; i < n; ++i)
    {
        const double d = drive.next(), wn = sat.next();
        driveNow[(size_t) i] = d;
        satNow[(size_t) i] = wn;
        outNow[(size_t) i] = output.next();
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
        }
    }
}

void Engine::processInternal (double* const* ch, int nI) noexcept
{
    const double invF = 1.0 / (double) factor;
    double cv[kMaxChannels] {};
    for (int i = 0; i < nI; ++i)
    {
        const int h = i / factor;
        const double d = driveNow[(size_t) h], wn = satNow[(size_t) h];
        const double mx = mix.next(), lk = linkRamp.next();

        // side chains: both are fed back (they hear the previous sample of what they control)
        for (int c = 0; c < nCh; ++c)
        {
            const double hp = slowHp[c].process (cPrev[c]);     // always running: no stale state when Slow is picked
            if (st.compIn)
            {
                const double a = std::abs (st.compSlow ? hp : cPrev[c]);
                double D = 0.0;
                if (a > compThrLin)
                {
                    D = std::min (kneeGr (20.0 * std::log10 (a) - compThrDb, compRatio, kKneeDb), kMaxGrDb);
                    if (! std::isfinite (D))
                        D = 0.0;
                }
                stepSection (comp[c], D, compKa, compAuto, compK1, compK2, compKs);
            }
            else
            {
                stepSection (comp[c], 0.0, compKa, false, offK1, 0.0, 0.0);
            }
            if (st.limIn)
            {
                const double a = std::abs (lPrev[c]);
                double D = 0.0;
                if (a > limThrLin)
                {
                    D = std::min (kneeGr (20.0 * std::log10 (a) - limThrDb, kLimRatio, 0.0), kMaxGrDb);
                    if (! std::isfinite (D))
                        D = 0.0;
                }
                stepSection (lim[c], D, limKa, limAuto, limK1, limK2, limKs);
            }
            else
            {
                stepSection (lim[c], 0.0, limKa, false, offK1, 0.0, 0.0);
            }
            paceRelease (c, h, mx);
            cv[c] = std::max (comp[c].v1, lim[c].v1);
            compGrDb = std::max (compGrDb, comp[c].v1);
            limGrDb = std::max (limGrDb, lim[c].v1);
        }
        // (the limiter's own part, linked the same way: what the reduction would be without the compressor section;
        //  the make-up follows the rest while COMPRESS IN switches)
        double cl[kMaxChannels] = { lim[0].v1, lim[1].v1 };
        if (nCh == 2)
        {
            const double linked = std::max (cv[0], cv[1]);
            cv[0] += lk * (linked - cv[0]);
            cv[1] += lk * (linked - cv[1]);
            const double linkedLim = std::max (cl[0], cl[1]);
            cl[0] += lk * (linkedLim - cl[0]);
            cl[1] += lk * (linkedLim - cl[1]);
        }

        for (int c = 0; c < nCh; ++c)
        {
            const double cvp = std::clamp (cv[c], 0.0, kMaxGrDb);
            grDb[c] = std::max (grDb[c], cvp);
            const double G = std::exp (-cvp * kLn10Over20);
            const double s = ch[c][i];
            const double yb = bridge[c].process (s, G, cvp, wn);
            cPrev[c] = yb;
            const double gm = nextMakeUp (c, cvp, std::clamp (cl[c], 0.0, kMaxGrDb));
            const double ym = yb * gm;
            lPrev[c] = ym;                                       // the limiter hears the make-up output, before Mix
            const double yx = mx * ym + (1.0 - mx) * s;
            double y = yx;
            if (useClassA)
            {
                y = classA[c].process (yx, d, wn);
                eA[c] += classA[c].lastResidual * classA[c].lastResidual * invF;
            }
            const double eb = mx * gm * wn * bridge[c].lastHp;
            eB[c] += eb * eb * invF;
            y = hfPole[c].process (y);
            if (delayLen > 0)
            {
                double& slot = delayLine[c][(size_t) delayPos];
                const double out = slot;
                slot = y;
                y = out;
            }
            ch[c][i] = y;
        }
        if (delayLen > 0 && ++delayPos == delayLen)
            delayPos = 0;
    }
}

void Engine::processOutput (double* const* ch, int n) noexcept
{
    const double wc = 2.0 * kPi * kIronCornerHz;
    for (int i = 0; i < n; ++i)
    {
        const double d = driveNow[(size_t) i], wn = satNow[(size_t) i];
        const double og = outNow[(size_t) i];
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
