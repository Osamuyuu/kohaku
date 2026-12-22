#pragma once

// Kohaku's signal processing: a feedback diode bridge compressor / limiter between an input and an output
// transformer, with a class A line amplifier after it. Plain C++ (no JUCE): the plug-in wraps it with JUCE's
// oversampling, and tools/KohakuDspCheck tests it on its own.

#include <algorithm>
#include <cmath>
#include <vector>

namespace kohaku
{

constexpr double kPi = 3.14159265358979323846;
constexpr int kMaxChannels = 2;

/** Level alignment: a sine whose peak reaches full scale is +22 dBu, so -18 dBFS = +4 dBu = 0 VU.
    dBFS is a sine's peak (AES17), dBu a sine's RMS: dBFS = dBu - 22. */
constexpr double kDbuAtFullScale = 22.0;

/** The wet path is cut to +-32 (+30 dBFS) before anything that remembers. The dry path (Bypass) is not. */
constexpr double kWetLimit = 32.0;

//==============================================================================
// Control positions (the parameters, the faceplate and the hint texts are all built from these)
constexpr int kNumThresholds = 16;                    // -42 .. -12 dBFS, 2 dB apart (-20 .. +10 dBu)
constexpr double thresholdDb (int i) noexcept { return -42.0 + 2.0 * i; }
constexpr int kDefaultThreshold = 12;                 // -18 dBFS

constexpr int kNumRatios = 5;
constexpr double kRatios[kNumRatios] = { 1.5, 2.0, 3.0, 4.0, 6.0 };
constexpr int kDefaultRatio = 1;                      // 2:1

constexpr int kNumRecoveries = 6;                     // four fixed times, then Auto 1 and Auto 2
constexpr int kAuto1 = 4, kAuto2 = 5;
constexpr double kCompRecoveryMs[4] = { 100.0, 400.0, 800.0, 1500.0 };
constexpr double kLimRecoveryMs[4] = { 50.0, 100.0, 200.0, 800.0 };

constexpr int kNumGains = 11;                         // make-up 0 .. +20 dB, 2 dB apart
constexpr double gainDb (int i) noexcept { return 2.0 * i; }

constexpr int kNumLimLevels = 23;                     // -18 .. -7 dBFS, 0.5 dB apart (+4 .. +15 dBu)
constexpr double limLevelDb (int i) noexcept { return -18.0 + 0.5 * i; }
constexpr int kDefaultLimLevel = 22;                  // -7 dBFS

constexpr double kDriveMinDb = -12.0, kDriveMaxDb = 18.0;
constexpr double kOutputMinDb = -12.0, kOutputMaxDb = 12.0;

//==============================================================================
// Side chain
constexpr double kKneeDb = 5.0;                       // the compressor reaches its ratio 5 dB over the threshold
constexpr double kLimRatio = 300.0;
constexpr double kMaxGrDb = 40.0;
// Internal attack time constants, chosen so that the attack measured the hardware's way (a 10 dB step at 1 kHz, the
// time until the output is within 1 dB of its final value) is about 3 / 6 ms (compressor) and 2 / 4 ms (limiter).
// The compressor's are 0.93 times those of the design's prototype: through the plug-in's 2 Hz DC blocking filters
// that measurement came out one cycle of the test tone later (3.7 / 6.7 ms at 400 ms recovery; tests/check_kohaku.py C6).
constexpr double kCompAttackFastMs[kNumRatios] = { 1.77, 1.58, 1.86, 2.23, 3.07 };
constexpr double kCompAttackSlowMs[kNumRatios] = { 3.63, 3.26, 3.91, 4.74, 6.42 };
constexpr double kLimAttackFastMs = 4.1, kLimAttackSlowMs = 7.6;                // about 2 / 4 ms measured
constexpr double kSlowHighPassHz = 100.0;             // Slow attack: the compressor hears less below 100 Hz
constexpr double kCompAttackNominalMs[2] = { 3.0, 6.0 };   // Fast / Slow, as tests/check_kohaku.py C6 measures them
constexpr double kLimAttackNominalMs[2] = { 2.0, 4.0 };
struct AutoRecovery { double tau1, tau2, tauS; };     // seconds
constexpr AutoRecovery kAutoRecovery[2] = { { 0.1142857, 0.8, 1.75 },     // A1: about 0.1 s after a short peak, 2 s after a long one
                                            { 0.0571429, 0.4, 4.375 } };  // A2: 0.05 s / 5 s
constexpr double kAutoFastS[2] = { 0.1, 0.05 }, kAutoSlowS[2] = { 2.0, 5.0 };   // the times the hint texts name
constexpr double kSectionOffTau = 0.005;              // a section switched off lets go in 5 ms

// Bridge
constexpr double kBridgeA0 = 0.15;                    // peak of a 0 dBu sine in the bridge's own units
constexpr double kBridgeBeta = 0.01;                  // diode mismatch: even harmonics
constexpr double kBridgeKb = 1.888388117691251;       // digital -> bridge units: A0 * 10^(22/20)
constexpr double kBridgeMinCvDb = 1.0e-4;             // below this much gain reduction the bridge is taken as linear

// The line amplifier's bandwidth: a 50 kHz pole at the internal rate. Under 13.9 kHz the host rate times 8 would put
// it at or over 0.45 x the internal rate (over the Nyquist frequency under 12.5 kHz, where the filter cannot be
// stable): there it is held at 0.45 x the internal rate, still far over the host's band.
constexpr double kHfPoleHz = 50000.0, kHfPoleQ = 0.7, kHfPoleMaxOfRate = 0.45;

// Smoothing
constexpr double kRampSeconds = 0.020;
constexpr double kDriveRampSeconds = 0.030;

//==============================================================================
/** Gain reduction (dB) the side chain asks for at an overshoot of e dB at its input. Feedback form of a static
    curve with a quadratic knee K dB wide in the input domain (slope 1 at the threshold, 1/R from K over it). */
double kneeGr (double e, double R, double K) noexcept;

/** The bridge: solves u = x + m (tanh (x + b) - tb) / s2 for x (tb = tanh b, s2 = 1 - tb^2). Newton's method,
    at most 8 steps. iterations (if given) receives the number of steps taken. */
double solveBridge (double u, double m, double tb, double s2, double b, int* iterations = nullptr) noexcept;

//==============================================================================
/** Second order section, transposed direct form II. */
struct Biquad
{
    double b0 = 1.0, b1 = 0.0, b2 = 0.0, a1 = 0.0, a2 = 0.0, z1 = 0.0, z2 = 0.0;

    double process (double x) noexcept
    {
        const double y = b0 * x + z1;
        z1 = b1 * x - a1 * y + z2;
        z2 = b2 * x - a2 * y;
        return y;
    }
    void reset() noexcept { z1 = z2 = 0.0; }
    bool isFinite() const noexcept { return std::isfinite (z1) && std::isfinite (z2); }

    /** Butterworth high-pass (Q 0.7071), bilinear transform with the cut-off prewarped. */
    static Biquad highPass (double fc, double fs) noexcept;
    /** Low-pass with the given Q, bilinear transform with the corner prewarped. */
    static Biquad lowPass (double fc, double q, double fs) noexcept;
};

/** First order high-pass, bilinear (the Slow attack's 100 Hz filter). */
struct OnePoleHighPass
{
    double b0 = 1.0, a1 = 0.0, xPrev = 0.0, yPrev = 0.0;
    void setup (double fc, double fs) noexcept;
    double process (double x) noexcept
    {
        const double y = b0 * (x - xPrev) + a1 * yPrev;
        xPrev = x;
        yPrev = y;
        return y;
    }
    void reset() noexcept { xPrev = yPrev = 0.0; }
};

/** A value that moves to its target in a fixed time: in equal steps (linear) or by an equal factor per sample
    (multiplicative). Restarts its full time each time the target changes. */
class Ramp
{
public:
    void setup (double sampleRate, double seconds, bool multiplicative = false) noexcept;
    void setCurrentAndTarget (double v) noexcept { current = target = v; left = 0; }
    void setTarget (double v) noexcept;
    double next() noexcept
    {
        if (left <= 0)
            return target;
        if (--left > 0)
            current = mult ? current * step : current + step;
        else
            current = target;
        return current;
    }
    double getTarget() const noexcept { return target; }
    double getCurrent() const noexcept { return left > 0 ? current : target; }
    bool isMoving() const noexcept { return left > 0; }

private:
    double current = 0.0, target = 0.0, step = 0.0;
    int steps = 1, left = 0;
    bool mult = false;
};

//==============================================================================
/** A transformer (input or output; unity turns ratio): source resistance + non-linear magnetising branch with
    three play-type hysteresis elements, integrated with the trapezoidal rule (one Newton step). Host rate.
    Linear, it is a 4 Hz first order high-pass. */
struct IronDesign
{
    double sigma = 0.0, k = 0.0, b = 0.0;   // saturation amount, hysteresis weight (each of three), core bias
};
constexpr IronDesign kInputIron { 0.4650709986081449, 0.015746234977346108, 0.0 };
constexpr IronDesign kOutputIron { 0.228178379336062, 0.005345881782149304, 0.15 };
constexpr double kIronCornerHz = 4.0;
constexpr double kIronKneeFlux = 0.006366197723675813;                 // 1 / (2 pi 25): 25 Hz 0 dBFS sine flux peak
constexpr double kIronWidths[3] = { 1.0065842420897406e-5, 1.0065842420897406e-4, 1.0065842420897407e-3 };

struct Iron
{
    void prepare (double fs, const IronDesign&) noexcept;
    void reset() noexcept;
    /** d: Drive as a gain (moves the knee and the hysteresis widths down by 1/d), wn: 0 .. 1 how much of the
        non-linearity is in (SAT). */
    double process (double vin, double d, double wn) noexcept;
    bool isFinite() const noexcept;

    static void sfun (double u, double& v, double& dv) noexcept;

    double T = 0.0, w = 0.0, a = 0.0;
    double sig = 0.0, k = 0.0, b = 0.0, sb = 0.0, sdb = 0.0;
    double lam = 0.0, vprev = 0.0, z[3] {}, Sprev = 0.0, lastS = 0.0;
};

//==============================================================================
/** Class A line amplifier: asymmetric soft limit (the negative side first), mostly second harmonic. Runs at the
    internal rate. The difference it makes is high-passed at 10 Hz so that it adds no DC. */
struct ClassAStage
{
    static constexpr double A0 = 2.054, c2 = 1.27e-3;      // +4 dBFS (+26 dBu) gives 1 % THD at 1 kHz
    static constexpr double kHighPassHz = 10.0;

    void prepare (double fsInternal) noexcept;
    void reset() noexcept { hpE.reset(); lastResidual = 0.0; }
    double process (double x, double d, double wn) noexcept;
    static double shape (double u) noexcept;                // s(u), the curve before the c2 term

    Biquad hpE;
    double lastResidual = 0.0;
};

//==============================================================================
/** The diode bridge gain cell. Its output is the linear gain G times the input plus, while it reduces gain,
    the bridge's distortion (high-passed at 10 Hz, scaled by the SAT weight). */
struct BridgeCell
{
    static constexpr double kHighPassHz = 10.0;

    void prepare (double fsInternal) noexcept;
    void reset() noexcept { hpB.reset(); lastHp = 0.0; }
    double process (double s, double G, double cvDb, double wn) noexcept;

    Biquad hpB;
    double tb = std::tanh (kBridgeBeta), s2 = 1.0 - std::tanh (kBridgeBeta) * std::tanh (kBridgeBeta);
    double lastHp = 0.0;
};

//==============================================================================
/** Everything the engine needs from the controls. */
struct EngineSettings
{
    bool compIn = true;
    int threshold = kDefaultThreshold, ratio = kDefaultRatio;
    bool compSlow = true;
    int compRecovery = kAuto1, gain = 0;
    bool limIn = false;
    int limLevel = kDefaultLimLevel;
    bool limSlow = false;
    int limRecovery = kAuto1;
    bool link = true;
    double driveDb = 0.0;
    bool sat = true;
    double mix = 1.0;           // 0 .. 1
    double outputDb = 0.0;
};

/** One section of the side chain (compressor or limiter): two capacitors, v1 = the gain reduction (dB). */
struct Section
{
    double v1 = 0.0, v2 = 0.0;
};

class Engine
{
public:
    /** factor: the oversampling the caller applies between processInput and processOutput (1, 2, 4 or 8);
        extraDelay: samples at the internal rate added at the end of processInternal (whole-sample latency). */
    void prepare (double hostRate, int factor, int numChannels, int maxBlock, int extraDelay);
    /** Everything that remembers audio is cleared, the smoothed values start at the settings. */
    void reset (const EngineSettings&) noexcept;
    void set (const EngineSettings&) noexcept;

    void processInput (double* const* ch, int n) noexcept;          // host rate, in place
    void processInternal (double* const* ch, int nInternal) noexcept; // host rate * factor, in place, nInternal = n * factor
    void processOutput (double* const* ch, int n) noexcept;         // host rate, in place

    /** False if any state of channel c is no longer a finite number. */
    bool channelIsFinite (int c) const noexcept;
    /** Clears one channel's states (after a non-finite state). */
    void resetChannel (int c) noexcept;

    int getFactor() const noexcept { return factor; }
    double getInternalRate() const noexcept { return fsI; }

    // read after a block (processInput .. processOutput)
    double grDb[kMaxChannels] {};          // largest gain reduction of the block per channel (after the link)
    double compGrDb = 0.0, limGrDb = 0.0;  // largest of each section over the channels
    double heatDb = -120.0;                // added distortion against the output, dB (largest channel)

    /** Tests: leave out the transformers and / or the class A stage (the bridge alone, D2 of the DSP check). */
    void setStagesForTesting (bool transformers, bool amplifier) noexcept { useIron = transformers; useClassA = amplifier; }

private:
    void stepSection (Section&, double D, double ka, bool autoRec, double k1, double k2, double ks) noexcept;
    void updateCoefficients() noexcept;
    double nextMakeUp (int c, double cvNow, double limCvNow) noexcept;
    void armRelease (bool limiterOut, bool compressorOut, bool compressorIn) noexcept;
    void paceRelease (int c, int h, double mixNow) noexcept;
    double compShareOf (int c) const noexcept;

    double fs = 48000.0, fsI = 192000.0;
    int factor = 4, nCh = 2, maxBlock = 512;
    bool useIron = true, useClassA = true;
    EngineSettings st;

    // host rate
    Biquad dcIn[kMaxChannels], dcOut[kMaxChannels];
    Iron ironIn[kMaxChannels], ironOut[kMaxChannels];
    Ramp drive, sat, output;
    std::vector<double> driveNow, satNow;   // per host sample of the block (used again at the internal rate and after it)
    std::vector<double> outNow;             // OUTPUT's gain, the same way

    // internal rate
    OnePoleHighPass slowHp[kMaxChannels];
    Section comp[kMaxChannels], lim[kMaxChannels];
    BridgeCell bridge[kMaxChannels];
    ClassAStage classA[kMaxChannels];
    Biquad hfPole[kMaxChannels];
    double cPrev[kMaxChannels] {}, lPrev[kMaxChannels] {};
    Ramp mix, linkRamp;

    /** The make-up gain of one channel. It follows GAIN with a 20 ms ramp; while COMPRESS IN switches, the part of it
        that matches the compressor's share of the gain reduction moves with that share instead (see nextMakeUp). */
    struct MakeUp
    {
        Ramp ramp;                             // linear in gain. COMPRESS in: towards GAIN. Switched out: from what the
                                               // make-up was over the compressor's share then, down to 1
        double gain = 1.0;                     // applied
        double outShare = 0.0;                 // switched out: the share still going (dB)
        double outRatio = 0.0;                 // ... and the make-up that goes with it, per dB of it
        double lastShare = 0.0;                // ... the compressor's share at the last sample
        double startDb = 0.0, startShare = 0.0;   // switched in: the make-up and the compressor's share (dB) then
        bool comingIn = false;
    };
    MakeUp makeUp[kMaxChannels];
    bool makeUpIn = true;                      // COMPRESS IN as the make-up last saw it
    bool makeUpLimIn = false;                  // LIMIT IN when COMPRESS IN last switched
    double makeUpTargetDb = 0.0;
    /** LIMIT IN or COMPRESS IN switched out together with a lower GAIN, OUTPUT or MIX (see armRelease). */
    struct PacedRelease
    {
        double lim0 = 0.0, comp0 = 0.0;        // the reduction (dB) of the section(s) switched out, at the switch
        double makeUpDb0 = 0.0;                // the make-up (dB) then
        double taken = 0.0;                    // dB the ramps have taken away since
        int left = 0;                          // internal samples to go; 0 = not paced
    };
    PacedRelease release[kMaxChannels];
    double relOutDb0 = 0.0, relMix0 = 1.0;     // OUTPUT (dB) and MIX at that switch
    int releaseSamples = 1;                    // the 20 ms the ramps take, at the internal rate
    // the reduction the bridge applies and the limiter's own part of it (linked, dB), last sample
    double lastCv[kMaxChannels] {}, lastLimCv[kMaxChannels] {};
    std::vector<double> delayLine[kMaxChannels];
    int delayLen = 0, delayPos = 0;

    // side chain coefficients
    double compThrLin = 1.0, compThrDb = 0.0, compRatio = 2.0, compKa = 0.0;
    double limThrLin = 1.0, limThrDb = 0.0, limKa = 0.0;
    bool compAuto = false, limAuto = false;
    double compK1 = 0.0, compK2 = 0.0, compKs = 0.0, limK1 = 0.0, limK2 = 0.0, limKs = 0.0, offK1 = 0.0;

    // HEAT, per channel over a block
    double eA[kMaxChannels] {}, eB[kMaxChannels] {}, eI[kMaxChannels] {}, eY[kMaxChannels] {};
    int blockN = 0;
};

} // namespace kohaku
