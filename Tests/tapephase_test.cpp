// tapephase_test.cpp
// Checks the tape-phasing model: latency, the comb's notches where the
// offset puts them, cancellation through zero, the sweep's speed and the END
// modes, RELEASE and the deck keys, wow and flutter, tape age, stability at
// odd sample rates, CPU; then renders demo WAVs.
//
//   tapephase_test [render dir]

#include "../Source/DSP/TapePhase.h"
#include "../Source/VST2/Params.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <ctime>
#include <string>
#include <vector>

using namespace tbtapephase;

static const int kSr = 44100;
static const double kTwoPi = 6.283185307179586;
static int failures = 0;

static void check (bool ok, const char* what)
{
    std::printf ("  %s  %s\n", ok ? "ok  " : "FAIL", what);
    if (! ok) ++failures;
}

static bool allFinite (const std::vector<float>& x, double limit)
{
    for (size_t i = 0; i < x.size(); ++i)
        if (! (x[i] == x[i]) || std::fabs (x[i]) > limit) return false;
    return true;
}

static double rmsRange (const std::vector<float>& x, size_t from, size_t to)
{
    double s = 0.0;
    to = std::min (to, x.size());
    for (size_t i = from; i < to; ++i) s += (double) x[i] * x[i];
    return to > from ? std::sqrt (s / (to - from)) : 0.0;
}

static double db (double a, double b) { return 20.0 * std::log10 ((a + 1e-15) / (b + 1e-15)); }

static std::vector<float> sine (double f, double amp, double sec, int sr = kSr)
{
    std::vector<float> v ((size_t) (sec * sr));
    for (size_t i = 0; i < v.size(); ++i) v[i] = (float) (amp * std::sin (kTwoPi * f * i / sr));
    return v;
}

static std::vector<float> noise (double amp, double sec, unsigned seed = 1u, int sr = kSr)
{
    std::vector<float> v ((size_t) (sec * sr));
    double b0 = 0, b1 = 0, b2 = 0;
    for (size_t i = 0; i < v.size(); ++i)
    {
        seed = seed * 1664525u + 1013904223u;
        const double w = (double) (seed >> 8) / 8388608.0 - 1.0;
        // pinkish (Paul Kellet's economy filter)
        b0 = 0.99765 * b0 + w * 0.0990460;
        b1 = 0.96300 * b1 + w * 0.2965164;
        b2 = 0.57000 * b2 + w * 1.0526913;
        v[i] = (float) (amp * (b0 + b1 + b2 + w * 0.1848) * 0.25);
    }
    return v;
}

static std::vector<float> run (TapePhase& t, const std::vector<float>& in, int block = 512)
{
    std::vector<float> out (in.size());
    for (size_t pos = 0; pos < in.size(); pos += block)
    {
        const int n = (int) std::min ((size_t) block, in.size() - pos);
        t.processMono (&in[pos], &out[pos], n);
    }
    return out;
}

// Clean decks: no wow, no age, no drift, equal speeds, given offset
static void clean (TapePhase& t, double offMs)
{
    for (int k = 0; k < 2; ++k)
    {
        t.setPlaying (k, true); t.setSpeedPct (k, 0.0); t.setWowFlutter (k, 0.0); t.setTapeAge (k, 0.0);
    }
    t.setOffsetMs (offMs); t.setDrift (0.0); t.setBalance (0.5); t.setPolarityInverted (false);
    t.setEndMode (kEndHold); t.setInputGainDb (0.0); t.setOutputGainDb (0.0);
    t.prepare (kSr);
}

// Amplitude of a sine at f in y[from, to)
static double sineAmp (const std::vector<float>& y, size_t from, size_t to, double f)
{
    double sc = 0, cc = 0, ss = 0, ys = 0, yc = 0;
    for (size_t i = from; i < to; ++i)
    {
        const double s = std::sin (kTwoPi * f * i / kSr), c = std::cos (kTwoPi * f * i / kSr);
        ss += s * s; cc += c * c; sc += s * c; ys += y[i] * s; yc += y[i] * c;
    }
    const double det = ss * cc - sc * sc;
    const double A = (ys * cc - yc * sc) / det, B = (yc * ss - ys * sc) / det;
    return std::sqrt (A * A + B * B);
}

static void writeWav (const std::string& path, const std::vector<float>& l, const std::vector<float>& r, int sr)
{
    FILE* f = std::fopen (path.c_str(), "wb");
    if (! f) return;
    const unsigned n = (unsigned) l.size();
    const unsigned dataBytes = n * 4;
    unsigned v;
    unsigned short s;
    std::fwrite ("RIFF", 1, 4, f); v = 36 + dataBytes; std::fwrite (&v, 4, 1, f);
    std::fwrite ("WAVEfmt ", 1, 8, f); v = 16; std::fwrite (&v, 4, 1, f);
    s = 1; std::fwrite (&s, 2, 1, f); s = 2; std::fwrite (&s, 2, 1, f);
    v = (unsigned) sr; std::fwrite (&v, 4, 1, f); v = (unsigned) sr * 4; std::fwrite (&v, 4, 1, f);
    s = 4; std::fwrite (&s, 2, 1, f); s = 16; std::fwrite (&s, 2, 1, f);
    std::fwrite ("data", 1, 4, f); std::fwrite (&dataBytes, 4, 1, f);
    for (unsigned i = 0; i < n; ++i)
    {
        const float a[2] = { l[i], r[i] };
        for (int c = 0; c < 2; ++c)
        {
            double x = a[c] * 32767.0;
            x = x > 32767.0 ? 32767.0 : (x < -32768.0 ? -32768.0 : x);
            const short q = (short) std::floor (x + 0.5);
            std::fwrite (&q, 2, 1, f);
        }
    }
    std::fclose (f);
    std::printf ("  wrote %s\n", path.c_str());
}

// A strummed, sustained chord-ish test signal (rich in harmonics) plus a light drum loop
static std::vector<float> music (double sec)
{
    std::vector<float> v ((size_t) (sec * kSr), 0.0f);
    const double notes[4] = { 110.0, 164.81, 220.0, 277.18 };
    unsigned seed = 7u;
    for (size_t i = 0; i < v.size(); ++i)
    {
        const double t = (double) i / kSr;
        double x = 0.0;
        for (int k = 0; k < 4; ++k)
            for (int h = 1; h <= 8; ++h)
                x += std::sin (kTwoPi * notes[k] * h * t + k) / (h * 1.3);
        x *= 0.05;
        // hats every 1/8 at 120 bpm, kick every beat
        const double beat = std::fmod (t, 0.5), eighth = std::fmod (t, 0.25);
        seed = seed * 1664525u + 1013904223u;
        const double w = (double) (seed >> 8) / 8388608.0 - 1.0;
        x += 0.12 * w * std::exp (-eighth * 60.0);
        x += 0.5 * std::sin (kTwoPi * 55.0 * beat * (1.0 + 2.0 * std::exp (-beat * 30.0))) * std::exp (-beat * 9.0);
        v[i] = (float) x;
    }
    return v;
}

int main (int argc, char** argv)
{
    const std::string dir = argc > 1 ? argv[1] : ".";
    TapePhase* tp = new TapePhase();
    TapePhase& t = *tp;

    std::printf ("Latency\n");
    {
        clean (t, 0.0);
        std::vector<float> imp (kSr / 2, 0.0f);
        imp[100] = 0.1f;
        std::vector<float> y = run (t, imp);
        size_t at = 0; double pk = 0.0;
        for (size_t i = 0; i < y.size(); ++i) if (std::fabs (y[i]) > pk) { pk = std::fabs (y[i]); at = i; }
        std::printf ("  latency %d samples, impulse peak %.3f at +%d\n", t.latencySamples(), pk, (int) at - 100);
        check (t.latencySamples() == 1323, "30 ms at 44.1 kHz");
        t.prepare (kSr);
        const double g1k = db (sineAmp (run (t, sine (1000.0, 0.1, 0.5)), kSr / 4, kSr / 2, 1000.0), 0.1);
        std::printf ("  1 kHz through both decks: %+.2f dB\n", g1k);
        // the tape's 16 kHz top cut smears the click over a couple of samples
        check ((int) at - 100 >= t.latencySamples() && (int) at - 100 <= t.latencySamples() + 2,
               "decks together at zero offset: the input comes out L samples later");
        check (std::fabs (g1k) < 0.3, "at unity");
    }

    std::printf ("\nStatic comb (decks 2 ms apart)\n");
    {
        clean (t, 2.0);
        // notches at odd multiples of 1 / (2 * 2 ms) = 250 Hz, peaks at multiples of 500 Hz
        const double fN[3] = { 250.0, 750.0, 1250.0 };
        const double fP[3] = { 500.0, 1000.0, 1500.0 };
        double worstN = -999.0, worstP = 999.0;
        for (int k = 0; k < 3; ++k)
        {
            t.prepare (kSr);
            std::vector<float> y = run (t, sine (fN[k], 0.1, 0.5));
            worstN = std::max (worstN, db (sineAmp (y, kSr / 4, kSr / 2, fN[k]), 0.1));
            t.prepare (kSr);
            y = run (t, sine (fP[k], 0.1, 0.5));
            worstP = std::min (worstP, db (sineAmp (y, kSr / 4, kSr / 2, fP[k]), 0.1));
        }
        std::printf ("  notches no shallower than %.1f dB, peaks no lower than %+.2f dB\n", worstN, worstP);
        check (worstN < -25.0, "notches deep at 250, 750, 1250 Hz (as deep as two real machines allow)");
        check (worstP > -1.0 && worstP < 1.5, "peaks at 500, 1000, 1500 Hz near unity");

        // inverted: notches and peaks swap
        t.setPolarityInverted (true);
        t.prepare (kSr);
        std::vector<float> y = run (t, sine (500.0, 0.1, 0.5));
        const double n500 = db (sineAmp (y, kSr / 4, kSr / 2, 500.0), 0.1);
        t.prepare (kSr);
        y = run (t, sine (250.0, 0.1, 0.5));
        const double p250 = db (sineAmp (y, kSr / 4, kSr / 2, 250.0), 0.1);
        std::printf ("  POLARITY inverted: 500 Hz %.1f dB, 250 Hz %+.2f dB\n", n500, p250);
        check (n500 < -25.0 && p250 > -1.0, "POLARITY swaps notches and peaks");
        // and at 0 Hz-ish, inverted cancels: through zero, everything goes
    }

    std::printf ("\nThrough zero\n");
    {
        clean (t, 0.0);
        t.setPolarityInverted (true);
        t.prepare (kSr);
        std::vector<float> in = noise (0.3, 1.0);
        std::vector<float> y = run (t, in);
        const double r = db (rmsRange (y, kSr / 2, kSr), rmsRange (in, kSr / 2, kSr));
        std::printf ("  decks together at zero, inverted (no wow, new tape): %.1f dB\n", r);
        check (r < -18.0 && r > -35.0, "deep at zero, but never digital silence: the machines differ a little");

        // A sweep through zero, inverted: the level collapses as the decks pass
        clean (t, 4.0);
        t.setPolarityInverted (true);
        t.setSpeedPct (1, 0.1);                         // B catches up at 1 ms/s, easing through zero
        t.setTapeAge (0, 0.3); t.setTapeAge (1, 0.3); t.setWowFlutter (0, 0.2); t.setWowFlutter (1, 0.2);
        t.prepare (kSr);
        in = noise (0.3, 8.0, 3u);
        y = run (t, in);
        // 20 ms windows every 5 ms; deck B passes deck A at 4 s
        double dip = 1e9, around = 0.0;
        for (int w = 0; w < 1500; ++w)
        {
            const size_t a = (size_t) w * 220, b = a + 882;
            const double v = rmsRange (y, a, b);
            if (w >= 300) dip = std::min (dip, v);       // B passes A after about 5 s
            if (w < 300) around = std::max (around, v);
        }
        std::printf ("  negative sweep through zero: %.1f dB below the rest\n", db (around, dip));
        check (db (around, dip) > 15.0, "the level collapses as deck B passes deck A");
        check (db (around, dip) < 40.0, "but never switches off");
        writeWav (dir + "/sweep_negative_noise.wav", y, y, kSr);
    }

    std::printf ("\nThe sweep and END\n");
    {
        // B faster by 0.1 %: the offset falls 1 ms per second
        clean (t, 8.0);
        t.setSpeedPct (1, 0.1);
        t.setEndMode (kEndHold);
        t.prepare (kSr);
        std::vector<float> z (kSr * 2, 0.0f);
        run (t, z);
        const double x2 = t.currentOffsetMs();
        std::printf ("  after 2 s: %.3f ms (expect about 6.0)\n", x2);
        check (std::fabs (x2 - 6.0) < 0.03, "away from zero, SPEED difference sets the sweep rate");

        // Lingering near zero: time to go from +1 ms to -1 ms
        double tPlus = -1.0, tMinus = -1.0;
        std::vector<float> slice (kSr / 100, 0.0f);
        for (int s10 = 0; s10 < 2000 && tMinus < 0.0; ++s10)
        {
            run (t, slice);
            const double now = 2.0 + 0.01 * (s10 + 1);
            if (tPlus < 0.0 && t.currentOffsetMs() <= 1.0) tPlus = now;
            if (tMinus < 0.0 && t.currentOffsetMs() <= -1.0) tMinus = now;
        }
        double expect = 0.0;
        for (int k = 0; k < 2000; ++k) { const double x = -1.0 + 2.0 * (k + 0.5) / 2000.0; expect += (2.0 / 2000.0) / TapePhase::lingerFactor (x); }
        std::printf ("  +1 ms to -1 ms took %.2f s (%.2f s expected; 2.00 s without lingering)\n", tMinus - tPlus, expect);
        check (std::fabs ((tMinus - tPlus) - expect) < 0.05 && tMinus - tPlus > 3.5, "the sweep lingers through zero");
        std::vector<float> zz (kSr * 60, 0.0f);
        run (t, zz);
        std::printf ("  HOLD after a minute: %.2f ms\n", t.currentOffsetMs());
        check (std::fabs (t.currentOffsetMs() + TapePhase::maxOffsetMs()) < 1e-6, "HOLD stops at the end of travel");

        t.setEndMode (kEndBounce);
        t.prepare (kSr);
        std::vector<float> z22 (kSr * 22, 0.0f);
        run (t, z22);
        const double xb1 = t.currentOffsetMs();
        run (t, slice);
        const double xb2 = t.currentOffsetMs();
        std::printf ("  BOUNCE after 22 s: %.3f ms, heading %s\n", xb1, xb2 > xb1 ? "up" : "down");
        check (xb1 > -8.6 && xb1 < -1.0 && xb2 > xb1, "BOUNCE turns round at -OFFSET and heads back");

        t.setEndMode (kEndLoop);
        t.prepare (kSr);
        const int c0 = t.cueCount();
        run (t, z22);
        std::printf ("  LOOP after 22 s: %.3f ms, %d re-cue(s)\n", t.currentOffsetMs(), t.cueCount() - c0);
        check (t.cueCount() - c0 == 1 && t.currentOffsetMs() > 2.0 && t.currentOffsetMs() <= 8.0,
               "LOOP re-cues to OFFSET past -OFFSET");

        // Deck A faster: B falls further behind, away from zero; LOOP waits at the end
        clean (t, 8.0);
        t.setSpeedPct (0, 0.1);
        t.setEndMode (kEndLoop);
        t.prepare (kSr);
        std::vector<float> z40 (kSr * 40, 0.0f);
        run (t, z40);
        check (std::fabs (t.currentOffsetMs() - TapePhase::maxOffsetMs()) < 1e-6, "sweeping away from zero runs to the end and stays");

        // DRIFT alone wanders, never the same twice
        clean (t, 0.0);
        t.setDrift (1.0);
        t.prepare (kSr);
        double lo = 1e9, hi = -1e9;
        for (int s = 0; s < 30; ++s)
        {
            std::vector<float> z1 (kSr, 0.0f);
            run (t, z1);
            lo = std::min (lo, t.currentOffsetMs()); hi = std::max (hi, t.currentOffsetMs());
        }
        std::printf ("  DRIFT 10, 30 s: offset wandered between %.2f and %.2f ms\n", lo, hi);
        check (hi - lo > 1.0 && hi - lo < 60.0, "DRIFT moves the offset slowly, at random");
    }

    std::printf ("\nRELEASE and the deck keys\n");
    {
        clean (t, 8.0);
        t.setSpeedPct (1, 0.5);
        t.setEndMode (kEndHold);
        t.prepare (kSr);
        std::vector<float> in = sine (300.0, 0.2, 2.0);
        run (t, in);
        const double before = t.currentOffsetMs();
        const int c0 = t.cueCount();
        t.release();
        std::vector<float> y = run (t, sine (300.0, 0.2, 0.2));
        std::printf ("  offset %.2f ms before RELEASE, %.2f ms just after\n", before, t.currentOffsetMs());
        check (t.cueCount() == c0 + 1 && std::fabs (t.currentOffsetMs() - (8.0 - 0.5 * 10.0 * 0.2)) < 0.05,
               "RELEASE re-cues to OFFSET");
        // no click: the sample-to-sample step stays small through the crossfade
        double step = 0.0;
        for (size_t i = 1; i < y.size(); ++i) step = std::max (step, (double) std::fabs (y[i] - y[i - 1]));
        std::printf ("  largest sample step through the re-cue: %.4f (sine step %.4f)\n", step, 0.2 * kTwoPi * 300.0 / kSr);
        check (step < 0.2 * kTwoPi * 300.0 / kSr * 1.6, "the re-cue crossfades without a click");

        // PAUSE on deck B: deck A alone
        clean (t, 3.0);
        t.prepare (kSr);
        t.setPlaying (1, false);
        std::vector<float> s = sine (1000.0 / 6.0, 0.2, 1.0);   // a notch frequency of a 3 ms comb
        y = run (t, s);
        const double a = db (sineAmp (y, kSr / 2, kSr, 1000.0 / 6.0), 0.2);
        std::printf ("  deck B paused, notch frequency: %+.2f dB (deck A alone)\n", a);
        check (std::fabs (a) < 1.5 && t.deckGain (1) < 1e-3, "PAUSE on deck B leaves deck A at unity");
        const int c1 = t.cueCount();
        t.setPlaying (1, true);
        check (t.cueCount() == c1 + 1, "letting go of PAUSE re-cues");
        y = run (t, s);
        const double b = db (sineAmp (y, kSr / 2, kSr, 1000.0 / 6.0), 0.2);
        std::printf ("  both playing again: %.1f dB\n", b);
        check (b < -30.0, "both decks: the notch is back");
        t.setPlaying (0, false); t.setPlaying (1, false);
        y = run (t, s);
        check (rmsRange (y, kSr / 2, kSr) < 1e-6, "both paused: silence");
    }

    std::printf ("\nBALANCE\n");
    {
        clean (t, 3.0);
        t.setBalance (0.0);
        t.prepare (kSr);
        std::vector<float> s = sine (1000.0 / 6.0, 0.2, 1.0);
        std::vector<float> y = run (t, s);
        const double a = db (sineAmp (y, kSr / 2, kSr, 1000.0 / 6.0), 0.2);
        t.setBalance (0.75);
        t.prepare (kSr);
        y = run (t, s);
        const double m = db (sineAmp (y, kSr / 2, kSr, 1000.0 / 6.0), 0.2);
        std::printf ("  notch: BALANCE at A %+.2f dB, three-quarters to B %.1f dB\n", a, m);
        check (std::fabs (a) < 1.0, "BALANCE at A: deck A alone, no notch");
        check (m < -5.0 && m > -15.0, "part way: a shallower notch");
    }

    std::printf ("\nWow and flutter\n");
    {
        std::printf ("  at 10: wow %.2f %% peak, flutter %.2f %% peak\n", TapePhase::wowPeakPct (1.0), TapePhase::flutterPeakPct (1.0));
        // one deck, wow at 10: a steady 2 kHz tone is frequency-modulated
        clean (t, 0.0);
        t.setBalance (0.0);
        t.setWowFlutter (0, 1.0);
        t.prepare (kSr);
        std::vector<float> s = sine (2000.0, 0.2, 4.0);
        std::vector<float> y = run (t, s);
        // instantaneous frequency from zero crossings, each over 20 cycles
        std::vector<double> xs;
        for (size_t i = (size_t) kSr; i + 1 < y.size(); ++i)
            if (y[i] <= 0.0f && y[i + 1] > 0.0f) xs.push_back (i + y[i] / (y[i] - y[i + 1]));
        double fmin = 1e9, fmax = 0;
        for (size_t k = 20; k < xs.size(); ++k)
        {
            const double f = 20.0 * kSr / (xs[k] - xs[k - 20]);
            fmin = std::min (fmin, f); fmax = std::max (fmax, f);
        }
        const double dev = (fmax - fmin) / 2.0 / 2000.0 * 100.0;
        std::printf ("  2 kHz tone through deck A: %.1f .. %.1f Hz (%.2f %% peak)\n", fmin, fmax, dev);
        check (dev > 0.15 && dev < 0.9, "WOW & FLUTTER at 10 bends the pitch by tenths of a percent");
        // the two decks wobble independently: at zero offset, inverted, they no longer cancel
        clean (t, 0.0);
        t.setPolarityInverted (true);
        t.setWowFlutter (0, 0.5); t.setWowFlutter (1, 0.5);
        t.prepare (kSr);
        std::vector<float> in = noise (0.3, 2.0);
        y = run (t, in);
        const double r = db (rmsRange (y, kSr, 2 * kSr), rmsRange (in, kSr, 2 * kSr));
        std::printf ("  zero offset, inverted, wow 5 on both: %.1f dB\n", r);
        check (r > -40.0 && r < -3.0, "the decks' own wow keeps them from cancelling perfectly");
    }

    std::printf ("\nTape age\n");
    {
        clean (t, 0.0);
        t.setBalance (0.0);
        t.prepare (kSr);
        std::vector<float> s = sine (10000.0, 0.1, 0.5);
        const double newTape = db (sineAmp (run (t, s), kSr / 4, kSr / 2, 10000.0), 0.1);
        t.setTapeAge (0, 1.0);
        t.prepare (kSr);
        const double oldTape = db (sineAmp (run (t, s), kSr / 4, kSr / 2, 10000.0), 0.1);
        std::printf ("  10 kHz: new tape %+.1f dB, old tape %+.1f dB (corner %.0f -> %.0f Hz)\n",
                     newTape, oldTape, TapePhase::hfCornerHz (0.0), TapePhase::hfCornerHz (1.0));
        check (newTape > -1.5 && oldTape < newTape - 6.0, "old tape loses the top");
        std::vector<float> z (kSr * 2, 0.0f);
        std::vector<float> y = run (t, z);
        const double hiss = 20.0 * std::log10 (rmsRange (y, kSr / 2, 2 * kSr) + 1e-15);
        std::printf ("  hiss on old tape, silent input: %.1f dBFS rms\n", hiss);
        check (hiss > -75.0 && hiss < -55.0, "old tape hisses, quietly");
        t.setTapeAge (0, 0.0);
        t.prepare (kSr);
        y = run (t, z);
        check (rmsRange (y, kSr / 2, 2 * kSr) < 1e-9, "new tape: no hiss");
        // head bump
        t.prepare (kSr);
        const double bump = db (sineAmp (run (t, sine (90.0, 0.05, 1.0)), kSr / 2, kSr, 90.0), 0.05);
        std::printf ("  head bump at 90 Hz, new tape: %+.2f dB\n", bump);
        check (bump > 0.5 && bump < 2.0, "a small head bump");
    }

    std::printf ("\nStability\n");
    {
        const int rates[6] = { 1200, 8000, 44100, 96000, 192000, 384000 };
        bool ok = true;
        unsigned seed = 99u;
        for (int ri = 0; ri < 6; ++ri)
        {
            for (int trial = 0; trial < 6; ++trial)
            {
                TapePhase* u = new TapePhase();
                double r[16];
                for (int k = 0; k < 16; ++k) { seed = seed * 1664525u + 1013904223u; r[k] = (seed >> 8) / 16777216.0; }
                if (trial == 0) for (int k = 0; k < 16; ++k) r[k] = 0.0;
                if (trial == 1) for (int k = 0; k < 16; ++k) r[k] = 1.0;
                for (int k = 0; k < 2; ++k)
                {
                    u->setSpeedPct (k, speedPct (r[k])); u->setWowFlutter (k, r[2 + k]); u->setTapeAge (k, r[4 + k]);
                }
                u->setOffsetMs (offsetMs (r[6])); u->setDrift (r[7]); u->setBalance (r[8]);
                u->setPolarityInverted (r[9] > 0.5); u->setEndMode ((int) (r[10] * 2.99));
                u->setInputGainDb ((r[11] * 2.0 - 1.0) * 12.0); u->setOutputGainDb ((r[12] * 2.0 - 1.0) * 24.0);
                u->prepare (rates[ri]);
                std::vector<float> in = noise (trial == 2 ? 4.0 : 0.5, 1.5, seed, rates[ri]);
                std::vector<float> out (in.size()), out2 (in.size());
                std::vector<float> in2 (in);
                for (size_t i = 0; i < in2.size(); ++i) in2[i] *= -0.7f;
                for (size_t pos = 0; pos < in.size(); pos += 256)
                {
                    const int n = (int) std::min ((size_t) 256, in.size() - pos);
                    if ((pos / 256) % 7 == 3) u->release();
                    u->process (&in[pos], &in2[pos], &out[pos], &out2[pos], n);
                }
                if (! allFinite (out, 100.0) || ! allFinite (out2, 100.0))
                { ok = false; std::printf ("  unstable at %d Hz, trial %d\n", rates[ri], trial); }
                delete u;
            }
        }
        check (ok, "random and corner settings x 1.2 kHz .. 384 kHz x loud noise: finite");
    }

    std::printf ("\nCPU\n");
    {
        TapePhase* u = new TapePhase();
        u->prepare (kSr);
        std::vector<float> a = noise (0.3, 10.0), b = noise (0.3, 10.0, 5u), oa (a.size()), ob (a.size());
        const std::clock_t t0 = std::clock();
        for (size_t pos = 0; pos < a.size(); pos += 512)
        {
            const int n = (int) std::min ((size_t) 512, a.size() - pos);
            u->process (&a[pos], &b[pos], &oa[pos], &ob[pos], n);
        }
        const double secs = (double) (std::clock() - t0) / CLOCKS_PER_SEC;
        std::printf ("  stereo at 44.1 kHz: %.2f%% of one core\n", 100.0 * secs / 10.0);
        check (secs / 10.0 < 0.1, "under 10 % of a core");
        delete u;
    }

    std::printf ("\nDemo renders\n");
    {
        // The default settings on a mix: B released 8 ms late, catching up at 0.1 %, bouncing
        TapePhase* u = new TapePhase();
        u->setOffsetMs (8.0); u->setSpeedPct (1, 0.1);
        for (int k = 0; k < 2; ++k) { u->setWowFlutter (k, 0.2); u->setTapeAge (k, 0.3); }
        u->setDrift (0.25);
        u->setEndMode (kEndBounce);
        u->prepare (kSr);
        std::vector<float> m = music (20.0), y (m.size());
        for (size_t pos = 0; pos < m.size(); pos += 512)
        {
            const int n = (int) std::min ((size_t) 512, m.size() - pos);
            u->processMono (&m[pos], &y[pos], n);
        }
        check (allFinite (y, 4.0), "default sweep on music: finite");
        writeWav (dir + "/default_positive.wav", y, y, kSr);
        u->setPolarityInverted (true);
        u->prepare (kSr);
        for (size_t pos = 0; pos < m.size(); pos += 512)
        {
            const int n = (int) std::min ((size_t) 512, m.size() - pos);
            u->processMono (&m[pos], &y[pos], n);
        }
        writeWav (dir + "/default_negative.wav", y, y, kSr);
        // a faster classic jet: 4 ms each side, 0.5 %
        u->setPolarityInverted (false);
        u->setOffsetMs (4.0); u->setSpeedPct (1, 0.5);
        u->prepare (kSr);
        for (size_t pos = 0; pos < m.size(); pos += 512)
        {
            const int n = (int) std::min ((size_t) 512, m.size() - pos);
            u->processMono (&m[pos], &y[pos], n);
        }
        writeWav (dir + "/fast_jet.wav", y, y, kSr);
        writeWav (dir + "/dry_music.wav", m, m, kSr);
        delete u;
    }

    delete tp;
    std::printf ("\n%s (%d failure%s)\n", failures ? "FAILED" : "ALL DSP CHECKS PASSED", failures, failures == 1 ? "" : "s");
    return failures ? 1 : 0;
}
