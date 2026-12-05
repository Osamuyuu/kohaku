// Checks of Kohaku's signal processing on its own (Source/KohakuDsp.cpp, no JUCE, no plug-in):
//   D1 the bridge solver against an independent bisection over a grid of inputs, gain reductions and mismatches
//   D2 the bridge's harmonics, measured through the engine with the transformers and the class A stage left out,
//      against the small-signal formulas H3/H1 = (1 - G) A^2 / 12 and H2/H1 = (1 - G) b A / 2
//   D3 the transformer's one Newton step against a Newton iteration run to convergence
//   D4 the class A curve: its series and its closed form agree where it switches between them; SAT off = no change
// usage: KohakuDspCheck            exit code 0 = every check passes
#include <cmath>
#include <complex>
#include <cstdio>
#include <string>
#include <vector>

#include "../Source/KohakuDsp.h"

using namespace kohaku;

static int fails = 0;

static void check (const std::string& what, bool ok, const std::string& detail = {})
{
    if (! ok)
        ++fails;
    std::printf ("[%s] %s%s%s\n", ok ? "OK  " : "FAIL", what.c_str(), detail.empty() ? "" : "  (", detail.empty() ? "" : (detail + ")").c_str());
    std::fflush (stdout);
}

static std::string fmt (const char* f, double v)
{
    char b[96];
    std::snprintf (b, sizeof (b), f, v);
    return b;
}

static double db (double v) { return 20.0 * std::log10 (std::max (std::abs (v), 1.0e-300)); }

/** Amplitude of harmonic k of f over the last `seconds` of x (a whole number of cycles). */
static double harmonic (const std::vector<double>& x, double fs, double f, int k, double seconds = 1.0)
{
    const int n = (int) std::lround (fs * seconds);
    const int start = (int) x.size() - n;
    double mean = 0.0;
    for (int i = start; i < (int) x.size(); ++i)
        mean += x[(size_t) i];
    mean /= n;
    std::complex<double> acc (0.0, 0.0);
    const double w = 2.0 * kPi * f * k / fs;
    for (int i = 0; i < n; ++i)
        acc += (x[(size_t) (start + i)] - mean) * std::polar (1.0, -w * i);
    return 2.0 * std::abs (acc) / n;
}

//==============================================================================
static void d1Bridge()
{
    std::printf ("D1 bridge solver against bisection\n");
    std::vector<double> us, ms, bs;
    for (int k = 0; k <= 60; ++k)
        us.push_back (std::pow (10.0, -6.0 + 10.0 * k / 60.0));          // 1e-6 .. 1e4
    for (int k = 0; k <= 20; ++k)
        ms.push_back (100.0 * std::pow (k / 20.0, 3.0));                   // 0 .. 100, denser near 0
    for (double b : { 0.0, 0.003, 0.006, 0.009, 0.012, 0.0141 })
        bs.push_back (b);
    double worst = 0.0;
    int maxIt = 0, points = 0;
    for (double b : bs)
    {
        const double tb = std::tanh (b), s2 = 1.0 - tb * tb;
        for (double m : ms)
            for (double mag : us)
                for (double sign : { 1.0, -1.0 })
                {
                    const double u = sign * mag;
                    int it = 0;
                    const double x = solveBridge (u, m, tb, s2, b, &it);
                    // bisection on f (x) = x + m (tanh (x + b) - tb) / s2 - u, increasing, root between 0 and u
                    auto f = [&] (double v) { return v + m * (std::tanh (v + b) - tb) / s2 - u; };
                    double lo = std::min (0.0, u), hi = std::max (0.0, u);
                    for (int k = 0; k < 400 && hi > lo; ++k)
                    {
                        const double mid = 0.5 * (lo + hi);
                        if (mid <= lo || mid >= hi)
                            break;
                        (f (mid) < 0.0 ? lo : hi) = mid;
                    }
                    const double ref = 0.5 * (lo + hi);
                    const double rel = std::abs (x - ref) / std::max (std::abs (ref), 1.0e-300);
                    worst = std::max (worst, rel);
                    maxIt = std::max (maxIt, it);
                    ++points;
                }
    }
    check ("D1 " + std::to_string (points) + " points: largest relative error <= 1e-9", points == 15372 && worst <= 1.0e-9,
           fmt ("%.2e", worst) + ", points " + std::to_string (points));
    check ("D1 Newton steps <= 8", maxIt <= 8, "most " + std::to_string (maxIt));
}

//==============================================================================
static void d2BridgeHarmonics()
{
    std::printf ("D2 bridge harmonics against the small-signal formulas (5 kHz, 192 kHz, bridge alone)\n");
    struct Case { int threshold; double inDb; };
    const double fs = 192000.0, f = 5000.0;
    for (auto cs : { Case { 5, -22.0 }, Case { 10, -12.0 }, Case { 10, -6.0 } })   // T = -32 / -22 / -22 dBFS
    {
        Engine e;
        e.setStagesForTesting (false, false);
        const int n = (int) (3.0 * fs), block = 512;
        e.prepare (fs, 1, 1, block, 0);
        EngineSettings s;
        s.compIn = true;
        s.threshold = cs.threshold;
        s.ratio = 3;                 // 4:1
        s.compSlow = false;
        s.compRecovery = 3;          // 1500 ms
        s.limIn = false;
        s.sat = true;
        e.reset (s);
        std::vector<double> y ((size_t) n);
        const double amp = std::pow (10.0, cs.inDb / 20.0);
        std::vector<double> buf ((size_t) block);
        for (int pos = 0; pos < n; pos += block)
        {
            const int len = std::min (block, n - pos);
            for (int i = 0; i < len; ++i)
                buf[(size_t) i] = amp * std::sin (2.0 * kPi * f * (pos + i) / fs);
            double* ch[1] = { buf.data() };
            e.set (s);
            e.processInput (ch, len);
            e.processInternal (ch, len);
            e.processOutput (ch, len);
            for (int i = 0; i < len; ++i)
                y[(size_t) (pos + i)] = buf[(size_t) i];
        }
        const double h1 = harmonic (y, fs, f, 1), h2 = harmonic (y, fs, f, 2), h3 = harmonic (y, fs, f, 3);
        const double grDb = cs.inDb - db (h1), G = std::pow (10.0, -grDb / 20.0);
        const double A = kBridgeKb * h1;                       // the output's amplitude in the bridge's units
        const double want3 = (1.0 - G) * A * A / 12.0, want2 = (1.0 - G) * kBridgeBeta * A / 2.0;
        const double got3 = h3 / h1, got2 = h2 / h1;
        const std::string name = "D2 T " + std::to_string ((int) thresholdDb (cs.threshold)) + " dBFS, in " + std::to_string ((int) cs.inDb)
                               + " dBFS (GR " + fmt ("%.2f", grDb) + " dB)";
        check (name + ": H3 within 10 % of the formula", std::abs (got3 / want3 - 1.0) <= 0.10,
               "H3 " + fmt ("%.2f", db (got3)) + " dBc, formula " + fmt ("%.2f", db (want3)) + " dBc, ratio " + fmt ("%.3f", got3 / want3));
        check (name + ": H2 within 10 % of the formula", std::abs (got2 / want2 - 1.0) <= 0.10,
               "H2 " + fmt ("%.2f", db (got2)) + " dBc, formula " + fmt ("%.2f", db (want2)) + " dBc, ratio " + fmt ("%.3f", got2 / want2));
    }
}

//==============================================================================
/** The transformer with its implicit equation solved to convergence (the hysteresis held as in Iron). */
struct IronReference : Iron
{
    double processConverged (double vin, double d, double wn)
    {
        const double lk = kIronKneeFlux / d, ilk = d / kIronKneeFlux, inv1k = 1.0 / (1.0 + wn * 3.0 * k), sg = wn * sig, lp = lam;
        double hz = 0.0;
        for (int i = 0; i < 3; ++i)
            hz -= wn * k * z[i];
        const double rhs = lp + 0.5 * T * (vprev + vin);
        double l = (rhs - a * (hz * inv1k + Sprev)) / (1.0 + a);
        for (int it = 0; it < 60; ++it)
        {
            double su, dsu;
            sfun (l * ilk + b, su, dsu);
            const double S = sg * lk * (su - sb - sdb * l * ilk);
            const double dS = sg * (dsu - sdb);
            const double step = (l + a * (l + hz * inv1k + S) - rhs) / (1.0 + a * (1.0 + dS));
            l -= step;
            if (std::abs (step) <= 1.0e-17 + 1.0e-15 * std::abs (l))
                break;
        }
        const double dl = l - lp, sgn = dl >= 0.0 ? 1.0 : -1.0, ad = std::abs (dl);
        double gh = 0.0;
        for (int i = 0; i < 3; ++i)
        {
            const double wi = kIronWidths[i] / d, e = std::exp (-ad / wi);
            z[i] = l - sgn * wi + (z[i] - lp + sgn * wi) * e;
            gh += wn * k * (l - z[i]);
        }
        double su, dsu;
        sfun (l * ilk + b, su, dsu);
        const double S = sg * lk * (su - sb - sdb * l * ilk);
        Sprev = S;
        lastS = S;
        const double v = vin - w * ((l + gh) * inv1k + S);
        lam = l;
        vprev = v;
        return v;
    }
};

static void d3Transformer()
{
    std::printf ("D3 transformer: one Newton step against Newton to convergence (48 kHz)\n");
    const double fs = 48000.0;
    double worstResidual = -400.0, worstHarm = 0.0;
    std::string worstCase;
    int cases = 0;
    for (int design = 0; design < 2; ++design)
        for (double driveDb : { 0.0, 18.0 })
            for (double f : { 20.0, 50.0, 1000.0 })
                for (double lev = -40.0; lev <= 6.0 + 1.0e-9; lev += 2.0)
                {
                    Iron fast;
                    IronReference ref;
                    const auto& dsn = design == 0 ? kInputIron : kOutputIron;
                    fast.prepare (fs, dsn);
                    ref.prepare (fs, dsn);
                    const double d = std::pow (10.0, driveDb / 20.0), amp = std::pow (10.0, lev / 20.0);
                    const int n = (int) (3.0 * fs);
                    std::vector<double> y1 ((size_t) n), y2 ((size_t) n);
                    for (int i = 0; i < n; ++i)
                    {
                        const double x = amp * std::sin (2.0 * kPi * f * i / fs);
                        y1[(size_t) i] = fast.process (x, d, 1.0);
                        y2[(size_t) i] = ref.processConverged (x, d, 1.0);
                    }
                    double e2 = 0.0, r2 = 0.0;
                    for (int i = n - (int) fs; i < n; ++i)
                    {
                        e2 += (y1[(size_t) i] - y2[(size_t) i]) * (y1[(size_t) i] - y2[(size_t) i]);
                        r2 += y2[(size_t) i] * y2[(size_t) i];
                    }
                    const double residual = 10.0 * std::log10 (std::max (e2, 1.0e-300) / r2);
                    const double h1 = harmonic (y2, fs, f, 1);
                    for (int k : { 2, 3 })
                    {
                        const double a1 = harmonic (y1, fs, f, k), a2 = harmonic (y2, fs, f, k);
                        if (db (a2 / h1) > -120.0)        // (harmonics below -120 dBc are not compared)
                            worstHarm = std::max (worstHarm, std::abs (db (a1) - db (a2)));
                    }
                    if (residual > worstResidual)
                    {
                        worstResidual = residual;
                        worstCase = std::string (design == 0 ? "input" : "output") + fmt (" %g Hz", f) + fmt (" %g dBFS", lev) + fmt (" drive %g", driveDb);
                    }
                    ++cases;
                }
    check ("D3 " + std::to_string (cases) + " cases: largest residual <= -90 dB", worstResidual <= -90.0,
           fmt ("%.1f dB", worstResidual) + " at " + worstCase);
    check ("D3 H2 / H3 (above -120 dBc) differ by <= 0.01 dB", worstHarm <= 0.01, fmt ("%.5f dB", worstHarm));
}

//==============================================================================
static void d4ClassA()
{
    std::printf ("D4 class A curve\n");
    // the series s = u (1 - t^6 / 6 + 7 t^12 / 72) is used below t^6 = 1e-4, the closed form above: they meet there
    double worst = 0.0;
    for (double sign : { 1.0, -1.0 })
    {
        const double kSide = sign > 0.0 ? 2.0 : 1.0;
        const double t = std::pow (1.0e-4, 1.0 / 6.0), u = sign * t * kSide;
        const double t6 = 1.0e-4;
        const double series = u * (1.0 - t6 / 6.0 + t6 * t6 * (7.0 / 72.0));
        const double closed = u / std::sqrt (std::cbrt (1.0 + t6));
        worst = std::max (worst, std::abs (series - closed) / std::abs (closed));
        for (double nudge : { -1.0e-9, 1.0e-9 })      // just below and just above, through the stage's own code
        {
            const double a = ClassAStage::shape (u * (1.0 + nudge)), b = ClassAStage::shape (u);
            worst = std::max (worst, std::abs (a - b) / std::abs (b) - 1.0e-9 * 1.01);
        }
    }
    check ("D4 series and closed form agree at t^6 = 1e-4 (relative difference <= 1e-12)", worst <= 1.0e-12, fmt ("%.2e", worst));

    ClassAStage st;
    st.prepare (192000.0);
    double diff = 0.0;
    unsigned s = 12345u;
    for (int i = 0; i < 200000; ++i)
    {
        s = s * 1664525u + 1013904223u;
        const double x = 8.0 * ((double) (s >> 8) / 16777216.0 - 0.5);
        diff = std::max (diff, std::abs (st.process (x, 1.0 + (i % 7), 0.0) - x));
    }
    check ("D4 SAT off (weight 0): the output is the input", diff == 0.0, fmt ("largest difference %.3e", diff));
}

int main()
{
    d1Bridge();
    d2BridgeHarmonics();
    d3Transformer();
    d4ClassA();
    std::printf (fails == 0 ? "ALL OK\n" : "%d FAILED\n", fails);
    return fails == 0 ? 0 : 1;
}
