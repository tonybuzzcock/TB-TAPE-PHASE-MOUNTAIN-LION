// TapePhase.cpp
// See TapePhase.h. Every value that is an estimate (cassette deck behaviour
// rather than anything measured) is a named constant here, to be tuned by ear
// against the user's own two-deck recordings.

#include "TapePhase.h"
#include "../VST2/Params.h"

#include <algorithm>
#include <cstring>

namespace tbtapephase
{

namespace
{
    // ---- Estimates, tune by ear ------------------------------------------
    const double kLatencyMs       = 30.0;    // common delay; both decks sit around it
    const double kMaxOffsetMs     = 40.0;    // how far apart the decks can get
    const double kMinTurnMs       = 1.0;     // BOUNCE / LOOP turn-round with OFFSET at 0
    const double kCueFadeSec      = 0.04;    // RELEASE crossfade
    const double kTurnSec         = 0.25;    // BOUNCE: the transport eases round the turn
    // Lingering near zero: the sweep slows as the decks meet, so more of each
    // pass is spent in the jet. Speed x (kLingerMin + (1 - kLingerMin)(1 - e^(-|gap| / kLingerMs)))
    const double kLingerMin       = 0.2;     // speed at zero, share of the set speed
    const double kLingerMs        = 1.2;     // how far either side of zero it takes effect
    const double kPauseFadeSec    = 0.02;    // PLAY / PAUSE fade
    const double kThumbSec        = 0.06;    // OFFSET inertia (two of these in series)
    const double kPotSec          = 0.01;    // other knobs

    // Wow and flutter (speed deviation, peak, at 10 on the knob)
    const double kWowPeak         = 0.0035;  // 0.35 %: a tired portable
    const double kFlutterPeak     = 0.0012;  // 0.12 %
    const double kWowHz[2]        = { 0.55, 1.3 };    // reel and capstan eccentricity
    const double kWowShare[2]     = { 0.7, 0.3 };
    const double kFlutterHz[2]    = { 7.5, 11.5 };    // capstan / pinch roller
    const double kFlutterShare[2] = { 0.6, 0.4 };
    const double kRateWander      = 0.12;    // each component's rate wanders +/-12 %
    const double kScrapeSec       = 0.00002; // scrape flutter, 20 us rms at 10

    // Motor drift: a slow random wander of the speed difference
    const double kDriftSigma      = 0.0010;  // 0.10 % rms at 10
    const double kDriftTau        = 1.5;     // seconds

    // The tape
    const double kHfNewHz         = 16000.0; // HF corner, new tape
    const double kHfOldShare      = 0.62;    // ... falls by 62 % on old tape (about 6 kHz)
    const double kHfQ             = 0.62;
    const double kBumpHz          = 90.0;    // head bump
    const double kBumpDb0         = 1.0, kBumpDbAge = 2.0;
    const double kBumpQ           = 0.9;
    const double kLowCutHz        = 20.0;
    const double kDrive0          = 0.5, kDriveAge = 1.0;      // tanh drive
    const double kHissDbNew       = -84.0, kHissDbOld = -60.0; // re 1.0 = 0 dBFS
    const double kDropAge         = 0.45;    // dropouts above this age
    const double kDropRate        = 0.6;     // per second at age 1 (scaled from kDropAge)

    // Two machines never match. Deck A is the reference; deck B's differences:
    const double kMatchTrimDb     = -0.4;    // level
    const double kMatchHfMul      = 0.95;    // HF corner, share of deck A's
    const double kMatchBumpHz     = 100.0;   // head bump (deck A: kBumpHz)
    const double kMatchAzimuthHz  = 20000.0; // head alignment: a first-order all-pass corner

    const double kTwoPi = 6.283185307179586;

    double clampd (double v, double lo, double hi) { return v < lo ? lo : (v > hi ? hi : v); }

    // fc for a bilinear filter so the digital corner lands on f (prewarp), kept below 0.45 fs
    double warp (double f, double fs)
    {
        f = clampd (f, 1.0, 0.45 * fs);
        return fs / kPi * std::tan (kPi * f / fs);
    }

    double besselI0 (double x)
    {
        double s = 1.0, t = 1.0;
        for (int k = 1; k < 40; ++k)
        {
            t *= (x * 0.5 / k) * (x * 0.5 / k);
            s += t;
            if (t < 1e-14 * s) break;
        }
        return s;
    }
}

//==============================================================================
TapePhase::TapePhase()
    : fs (44100.0), dt (1.0 / 44100.0), latency (0), writePos (0),
      offT (8.0), off1 (8.0), off (8.0), driftT (0.25), drift (0.25), balT (0.5), bal (0.5),
      polT (1.0), pol (1.0), inT (1.0), inG (1.0), outT (1.0), outG (1.0), endMode (kEndBounce),
      smK (0.01), offK (0.01),
      travelMs (0.0), dir (1.0), dirS (1.0), driftSpeed (0.0), lastRate (0.0), xMs (8.0), startSign (1), crossed (false),
      xOldMs (8.0), fade (0.0), cues (0),
      playA (true), playB (true), gA (1.0), gB (1.0), levA (0.0), levB (0.0), levRel (0.999),
      noiseSeed (12345u)
{
    for (int k = 0; k < 2; ++k)
    {
        Deck& d = deck[k];
        d.playing = true;
        d.speed = 0.0;
        d.wowT = d.wow = 0.2;
        d.ageT = d.age = 0.3;
        d.appliedAge = -1.0;
        d.gain = 1.0;
        d.scrape = 0.0;
        d.seed = 1000u + 7919u * (unsigned) k;
        d.modS = 0.0;
        d.hissAmp = 0.0;
        d.dropEnv = 1.0; d.dropTarget = 1.0; d.dropLeft = 0;
        d.drive = 0.8;
        for (int i = 0; i < 4; ++i) { d.ph[i] = 0.0; d.rate[i] = d.rateT[i] = 1.0; }
        d.trim = k ? std::pow (10.0, kMatchTrimDb / 20.0) : 1.0;
        d.hfMul = k ? kMatchHfMul : 1.0;
        d.bumpHz = k ? kMatchBumpHz : kBumpHz;
        d.apHz = k ? kMatchAzimuthHz : 0.0;
        d.apC = 0.0;
        d.apX[0] = d.apX[1] = d.apY[0] = d.apY[1] = 0.0;
    }
    deck[1].speed = 0.001;

    // Windowed-sinc table: row q is the kernel for a fraction q / kPhases,
    // taps at offsets -7 .. +8 from the sample before the read point
    const double cutoff = 0.92, beta = 7.0, half = 8.0;
    const double i0b = besselI0 (beta);
    for (int q = 0; q <= kPhases; ++q)
    {
        const double f = (double) q / kPhases;
        double row[kTaps], sum = 0.0;
        for (int j = 0; j < kTaps; ++j)
        {
            const double t = f - (double) (j - (kHalf - 1));      // distance from the read point
            const double x = kPi * cutoff * t;
            const double sinc = std::fabs (t) < 1e-9 ? cutoff : cutoff * std::sin (x) / x;
            const double r = t / half;
            const double w = std::fabs (r) < 1.0 ? besselI0 (beta * std::sqrt (1.0 - r * r)) / i0b : 0.0;
            row[j] = sinc * w;
            sum += row[j];
        }
        for (int j = 0; j < kTaps; ++j) table[q][j] = (float) (row[j] / sum);
    }

    std::memset (buf, 0, sizeof (buf));
    prepare (44100.0);
}

void TapePhase::prepare (double sampleRate)
{
    fs = sampleRate > 100.0 ? sampleRate : 44100.0;
    dt = 1.0 / fs;
    latency = (int) (kLatencyMs * 0.001 * fs + 0.5);
    smK  = 1.0 - std::exp (-1.0 / (kPotSec * fs));
    offK = 1.0 - std::exp (-1.0 / (kThumbSec * fs));
    levRel = std::exp (-1.0 / (0.3 * fs));
    for (int k = 0; k < 2; ++k) deck[k].appliedAge = -1.0;
    reset();
}

void TapePhase::reset()
{
    std::memset (buf, 0, sizeof (buf));
    writePos = 0;
    off1 = off = offT;
    drift = driftT; bal = balT; pol = polT; inG = inT; outG = outT;
    driftSpeed = 0.0;
    noiseSeed = 12345u;
    for (int k = 0; k < 2; ++k)
    {
        Deck& d = deck[k];
        d.wow = d.wowT;
        d.age = d.ageT;
        d.gain = d.playing ? 1.0 : 0.0;
        d.scrape = 0.0;
        d.seed = 1000u + 7919u * (unsigned) k;
        d.dropEnv = d.dropTarget = 1.0; d.dropLeft = 0;
        // the two decks' motors start out of step with each other
        static const double phase0[2][4] = { { 0.0, 0.3, 0.1, 0.6 }, { 0.45, 0.8, 0.35, 0.15 } };
        for (int i = 0; i < 4; ++i) { d.ph[i] = phase0[k][i]; d.rate[i] = d.rateT[i] = 1.0; }
        for (int c = 0; c < 2; ++c) { d.bump[c].reset(); d.hf[c].reset(); d.lowCut[c].reset(); d.apX[c] = d.apY[c] = 0.0; }
        if (d.apHz > 0.0)
        {
            const double t = std::tan (kPi * std::min (d.apHz, 0.45 * fs) / fs);
            d.apC = (t - 1.0) / (t + 1.0);
        }
        applyAge (d);
        d.modS = 0.0;
    }
    gA = deck[0].gain; gB = deck[1].gain;
    levA = levB = 0.0;
    cue();
    fade = 0.0;
    cues = 0;
    xMs = off;
}

//==============================================================================
// Controls

void TapePhase::setPlaying (int k, bool p)
{
    Deck& d = deck[k ? 1 : 0];
    const bool wasPlaying = d.playing;
    d.playing = p;
    if (k) playB = p; else playA = p;
    if (p && ! wasPlaying) cue();          // letting go of PAUSE: the decks start from OFFSET
}
void TapePhase::setSpeedPct (int k, double pct)   { deck[k ? 1 : 0].speed = clampd (pct, -5.0, 5.0) * 0.01; }
void TapePhase::setWowFlutter (int k, double v)   { deck[k ? 1 : 0].wowT = clampd (v, 0.0, 1.0); }
void TapePhase::setTapeAge (int k, double v)      { deck[k ? 1 : 0].ageT = clampd (v, 0.0, 1.0); }
void TapePhase::setOffsetMs (double ms)           { offT = clampd (ms, -kMaxOffsetMs, kMaxOffsetMs); }
void TapePhase::setDrift (double v)               { driftT = clampd (v, 0.0, 1.0); }
void TapePhase::setBalance (double v)             { balT = clampd (v, 0.0, 1.0); }
void TapePhase::setPolarityInverted (bool inv)    { polT = inv ? -1.0 : 1.0; }
void TapePhase::release()                         { cue(); }
void TapePhase::setEndMode (int m)                { endMode = m < kEndHold ? kEndHold : (m > kEndBounce ? kEndBounce : m); }
void TapePhase::setInputGainDb (double dB)        { inT = std::pow (10.0, clampd (dB, -60.0, 24.0) / 20.0); }
void TapePhase::setOutputGainDb (double dB)       { outT = std::pow (10.0, clampd (dB, -60.0, 36.0) / 20.0); }

double TapePhase::lingerFactor (double gapMs)
{
    return kLingerMin + (1.0 - kLingerMin) * (1.0 - std::exp (-std::fabs (gapMs) / kLingerMs));
}

double TapePhase::hfCornerHz (double age)   { return kHfNewHz * (1.0 - kHfOldShare * clampd (age, 0.0, 1.0)); }
double TapePhase::hissDb (double age)       { return age < 0.02 ? -200.0 : kHissDbNew + (kHissDbOld - kHissDbNew) * clampd (age, 0.0, 1.0); }
double TapePhase::wowPeakPct (double v)     { return 100.0 * kWowPeak * std::pow (clampd (v, 0.0, 1.0), 1.3); }
double TapePhase::flutterPeakPct (double v) { return 100.0 * kFlutterPeak * clampd (v, 0.0, 1.0); }
double TapePhase::driftSigmaPct (double v)  { return 100.0 * kDriftSigma * clampd (v, 0.0, 1.0); }

//==============================================================================
// Transport

void TapePhase::cue()
{
    xOldMs = xMs;
    fade = 1.0;
    travelMs = 0.0;
    dir = dirS = 1.0;
    startSign = std::fabs (offT) < 0.05 ? 0 : (offT > 0.0 ? 1 : -1);
    crossed = (startSign == 0);
    ++cues;
}

inline double TapePhase::rnd (unsigned& s) const
{
    s = s * 1664525u + 1013904223u;
    return (double) (s >> 8) * (2.0 / 16777216.0) - 1.0;
}

inline double TapePhase::gauss (unsigned& s) const
{
    // sum of four uniforms: close enough to Gaussian, unit variance
    return (rnd (s) + rnd (s) + rnd (s) + rnd (s)) * 0.8660254037844386;
}

void TapePhase::applyAge (Deck& d)
{
    if (std::fabs (d.age - d.appliedAge) < 0.002) return;
    d.appliedAge = d.age;
    const double age = d.age;
    const double fc = warp (hfCornerHz (age) * d.hfMul, fs);
    const double fb = warp (d.bumpHz, fs);
    const double A = std::pow (10.0, (kBumpDb0 + kBumpDbAge * age) / 40.0);
    const double w = kTwoPi * fb;
    for (int c = 0; c < 2; ++c)
    {
        d.hf[c].lowpass (fc, kHfQ, fs);
        d.bump[c].setAnalog (1.0 / (w * w), A / (kBumpQ * w), 1.0, 1.0 / (w * w), 1.0 / (A * kBumpQ * w), 1.0, fs);
        d.lowCut[c].highpass (warp (kLowCutHz, fs), fs);
    }
    d.drive = kDrive0 + kDriveAge * age;
    const double hdb = hissDb (age);
    d.hissAmp = hdb < -150.0 ? 0.0 : std::pow (10.0, hdb / 20.0);
}

// Delay modulation of one deck, seconds (positive: reading later)
double TapePhase::deckModulation (Deck& d)
{
    const double wp = kWowPeak * std::pow (d.wow, 1.3);
    const double fp = kFlutterPeak * d.wow;
    double m = 0.0;
    for (int i = 0; i < 4; ++i)
    {
        const double base = i < 2 ? kWowHz[i] : kFlutterHz[i - 2];
        const double share = i < 2 ? kWowShare[i] * wp : kFlutterShare[i - 2] * fp;
        const double f = base * d.rate[i];
        d.ph[i] += f * dt;
        if (d.ph[i] >= 1.0) d.ph[i] -= 1.0;
        // speed deviation share * cos -> position share / (2 pi f) * sin
        m += share / (kTwoPi * f) * std::sin (kTwoPi * d.ph[i]);
    }
    return m + d.scrape * d.wow;
}

void TapePhase::updateTransport()
{
    // pots
    off1 += (offT - off1) * offK;
    off  += (off1 - off) * offK;
    drift += (driftT - drift) * smK;
    bal += (balT - bal) * smK;
    pol += (polT - pol) * smK;
    inG += (inT - inG) * smK;
    outG += (outT - outG) * smK;

    const double pk = 1.0 - std::exp (-dt / kPauseFadeSec);
    for (int k = 0; k < 2; ++k)
    {
        Deck& d = deck[k];
        d.wow += (d.wowT - d.wow) * smK;
        d.age += (d.ageT - d.age) * smK;
        d.gain += ((d.playing ? 1.0 : 0.0) - d.gain) * pk;
    }
    gA = deck[0].gain; gB = deck[1].gain;

    // the slow random parts, every 16 samples
    if ((writePos & 15) == 0)
    {
        const double h = 16.0 * dt;
        const double sigma = kDriftSigma * drift;
        driftSpeed += -driftSpeed * h / kDriftTau + sigma * std::sqrt (2.0 * h / kDriftTau) * gauss (noiseSeed);
        for (int k = 0; k < 2; ++k)
        {
            Deck& d = deck[k];
            for (int i = 0; i < 4; ++i)
            {
                if (rnd (d.seed) > 1.0 - 4.0 * h)          // about twice a second, a new rate
                    d.rateT[i] = 1.0 + kRateWander * rnd (d.seed);
                d.rate[i] += (d.rateT[i] - d.rate[i]) * (h / 0.5);
            }
            // scrape flutter: noise through a ~40 Hz one-pole
            const double a = 1.0 - std::exp (-kTwoPi * 40.0 * h);
            d.scrape += (kScrapeSec * 3.0 * gauss (d.seed) - d.scrape) * a;
            if ((writePos & 31) == 0) applyAge (d);
            // dropouts on old tape
            if (d.dropLeft > 0) { d.dropLeft -= 16; if (d.dropLeft <= 0) d.dropTarget = 1.0; }
            else if (d.age > kDropAge)
            {
                const double rate = kDropRate * (d.age - kDropAge) / (1.0 - kDropAge);
                if (0.5 * (rnd (d.seed) + 1.0) < rate * h)
                {
                    const double depthDb = 2.0 + 7.0 * 0.5 * (rnd (d.seed) + 1.0);
                    d.dropTarget = std::pow (10.0, -depthDb / 20.0);
                    d.dropLeft = (int) ((0.03 + 0.12 * 0.5 * (rnd (d.seed) + 1.0)) * fs);
                }
            }
        }
    }
    for (int k = 0; k < 2; ++k)
    {
        Deck& d = deck[k];
        d.dropEnv += (d.dropTarget - d.dropEnv) * (1.0 - std::exp (-dt / 0.005));
        d.modS = deckModulation (d);
    }

    // the sweep: deck B faster than A catches it up (offset falls)
    const double rate = (deck[1].speed - deck[0].speed) + driftSpeed;
    lastRate = rate;
    dirS += (dir - dirS) * (1.0 - std::exp (-dt / kTurnSec));
    const double v = -dir * rate * 1000.0;          // ms per second, the way it is heading
    travelMs += -dirS * rate * 1000.0 * dt * lingerFactor (xMs);
    double x = off + travelMs;
    if (x > kMaxOffsetMs)  { travelMs = kMaxOffsetMs - off;  x = kMaxOffsetMs; }
    if (x < -kMaxOffsetMs) { travelMs = -kMaxOffsetMs - off; x = -kMaxOffsetMs; }
    xMs = x;

    const double turn = std::fabs (off) > kMinTurnMs ? std::fabs (off) : kMinTurnMs;
    if (endMode == kEndBounce)
    {
        if ((x >= turn && v > 0.0) || (x <= -turn && v < 0.0)) dir = -dir;
    }
    else if (endMode == kEndLoop)
    {
        if (! crossed && startSign != 0 && (x > 0.0 ? 1 : (x < 0.0 ? -1 : 0)) == -startSign) crossed = true;
        if (crossed && std::fabs (x) >= turn && x * v > 0.0) cue();
    }

    if (fade > 0.0)
    {
        fade -= dt / kCueFadeSec;
        if (fade < 0.0) fade = 0.0;
    }
}

//==============================================================================
// Reading the tape

inline int TapePhase::kernel (double D, double h[kTaps]) const
{
    D = clampd (D, (double) kHalf + 1.0, (double) (kBufSize - kTaps - 2));
    const double p = (double) writePos - D;
    const double fl = std::floor (p);
    const double f = p - fl;
    const double qf = f * kPhases;
    int q = (int) qf;
    if (q >= kPhases) q = kPhases - 1;
    const double t = qf - q;
    const float* r0 = table[q];
    const float* r1 = table[q + 1];
    for (int j = 0; j < kTaps; ++j) h[j] = r0[j] + (r1[j] - r0[j]) * t;
    return (int) fl - (kHalf - 1);
}

inline double TapePhase::apply (const float* b, int i0, const double h[kTaps]) const
{
    double s = 0.0;
    for (int j = 0; j < kTaps; ++j) s += b[(i0 + j) & kBufMask] * h[j];
    return s;
}

inline double TapePhase::tapePath (Deck& d, int ch, double v)
{
    v = std::tanh (d.drive * v) / d.drive;
    v += d.hissAmp * gauss (d.seed);
    v = d.bump[ch].tick (v);
    v = d.hf[ch].tick (v);
    v = d.lowCut[ch].tick (v);
    if (d.apHz > 0.0)
    {
        const double y = d.apC * v + d.apX[ch] - d.apC * d.apY[ch];
        d.apX[ch] = v; d.apY[ch] = y;
        v = y;
    }
    return v * d.dropEnv * d.trim;
}

void TapePhase::processImpl (const float* const* in, float* const* out, int nch, int n)
{
    const double msToS = 0.001 * fs;
    for (int i = 0; i < n; ++i)
    {
        updateTransport();
        for (int c = 0; c < nch; ++c)
        {
            double x = in[c][i];
            if (! (x == x)) x = 0.0;
            buf[c][writePos] = (float) (x * inG);
        }

        const double L = (double) latency;
        double hA[kTaps], hB[kTaps];
        const int iA = kernel (L - 0.5 * xMs * msToS + deck[0].modS * fs, hA);
        const int iB = kernel (L + 0.5 * xMs * msToS + deck[1].modS * fs, hB);
        double hA2[kTaps], hB2[kTaps];
        int iA2 = 0, iB2 = 0;
        const bool fading = fade > 0.0;
        if (fading)
        {
            iA2 = kernel (L - 0.5 * xOldMs * msToS + deck[0].modS * fs, hA2);
            iB2 = kernel (L + 0.5 * xOldMs * msToS + deck[1].modS * fs, hB2);
        }

        const double wa = (bal < 0.5 ? 1.0 : 2.0 * (1.0 - bal)) * gA;
        const double wb = (bal > 0.5 ? 1.0 : 2.0 * bal) * gB;
        const double den = wa + wb > 1.0 ? wa + wb : 1.0;

        double peakA = 0.0, peakB = 0.0;
        for (int c = 0; c < nch; ++c)
        {
            const float* b = buf[c];
            double a = apply (b, iA, hA);
            double bb = apply (b, iB, hB);
            if (fading)
            {
                // old positions out, new positions in (fade runs 1 -> 0)
                a  = a  + (apply (b, iA2, hA2) - a)  * fade;
                bb = bb + (apply (b, iB2, hB2) - bb) * fade;
            }
            a  = tapePath (deck[0], c, a);
            bb = tapePath (deck[1], c, bb);
            peakA = std::max (peakA, std::fabs (a * gA));
            peakB = std::max (peakB, std::fabs (bb * gB));
            const double y = (wa * a + wb * pol * bb) / den;
            out[c][i] = (float) (y * outG);
        }
        levA = std::max (peakA, levA * levRel);
        levB = std::max (peakB, levB * levRel);
        writePos = (writePos + 1) & kBufMask;
    }
}

void TapePhase::process (const float* inL, const float* inR, float* outL, float* outR, int n)
{
    const float* in[2] = { inL, inR };
    float* out[2] = { outL, outR };
    processImpl (in, out, 2, n);
}

void TapePhase::processMono (const float* in, float* out, int n)
{
    const float* ins[2] = { in, in };
    float* outs[2] = { out, out };
    processImpl (ins, outs, 1, n);
    // keep the second channel's history in step, for when the source turns stereo
    // (it is filled from the first channel's writes below)
    int w = writePos;
    for (int i = 0; i < n && i < kBufSize; ++i)
    {
        w = (w - 1) & kBufMask;
        buf[1][w] = buf[0][w];
    }
}

} // namespace tbtapephase
