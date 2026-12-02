// TapePhase.h
// Tape phasing (the 1960s / 70s "flanging" of two machines playing the same
// material), modelled as two cassette decks.
//
//   input -> INPUT trim -> both decks.
//   Each deck reads the input back at its own tape position: a delay line
//   read with a 16-tap windowed-sinc interpolator, so the read point can sit
//   anywhere, between samples, and move smoothly. The decks' positions are
//   always the common latency L plus or minus half the offset between them,
//   so deck B can run behind deck A (offset > 0) or ahead of it (< 0) and
//   pass straight through zero: the "through-zero" jet that a one-sided
//   flanger can't make.
//   Offset = OFFSET + the travel since the last RELEASE. Travel comes from
//   the decks' SPEED difference (deck B faster than A: it catches up) plus
//   DRIFT, a slow random wander of the two motors; each deck adds its own
//   wow and flutter on top.
//   Each deck then plays its own copy of the tape: a little saturation, the
//   head bump, high-frequency loss and hiss growing with TAPE AGE, dropouts
//   on old tape. And no two machines match: deck B's level, top end, head bump
//   and head alignment (phase) are a little different from deck A's, so even
//   at zero, inverted, the jet goes deep without going digitally silent.
//   So the two copies never cancel perfectly, as on real decks.
//   BALANCE blends the decks (equal = deepest notches), POLARITY flips deck B
//   (the hollow "negative" sweep that nearly vanishes at zero).
//   The sweep slows as the decks meet (lingering in the jet) and runs at the
//   set speed elsewhere.
//   END says what happens when the sweep runs out: HOLD (stay there), LOOP
//   (re-cue to OFFSET once the sweep has crossed zero and gone as far again)
//   or BOUNCE (turn round at +/-|OFFSET| and sweep back).
//   RELEASE (the pause buttons let go) re-cues the decks to OFFSET with a
//   short crossfade; so does letting either deck off PAUSE, and the host's
//   transport starting when CUE ON PLAY is on.
//
// Stereo: one transport and one set of motors for both channels (a stereo
// cassette), separate tape noise per channel. The latency L (30 ms) is fixed
// in time and reported to the host. Plain C++98, no allocation after
// construction.

#ifndef TBTAPEPHASE_TAPEPHASE_H
#define TBTAPEPHASE_TAPEPHASE_H

#include "Filters.h"

namespace tbtapephase
{

class TapePhase
{
public:
    TapePhase();

    void prepare (double sampleRate);
    void reset();

    // Deck A / B (deck 0 / 1)
    void setPlaying (int deck, bool playing);       // false: paused (silent, spools stop)
    void setSpeedPct (int deck, double pct);        // -1 .. +1 %
    void setWowFlutter (int deck, double v);        // 0..1
    void setTapeAge (int deck, double v);           // 0..1
    // Centre
    void setOffsetMs (double ms);                   // -20 .. +20
    void setDrift (double v);                       // 0..1
    void setBalance (double v);                     // 0 deck A .. 0.5 both .. 1 deck B
    void setPolarityInverted (bool inv);
    void release();                                 // re-cue to OFFSET now
    // Strip
    void setEndMode (int mode);                     // kEndHold, kEndLoop, kEndBounce (Params.h)
    void setInputGainDb (double dB);
    void setOutputGainDb (double dB);

    // Stereo in, stereo out (the outputs may not alias the inputs)
    void process (const float* inL, const float* inR, float* outL, float* outR, int numSamples);
    // A mono source: one channel through, the same as process() on identical inputs
    void processMono (const float* in, float* out, int numSamples);

    int latencySamples() const { return latency; }
    static double latencyMs() { return 30.0; }
    static double maxOffsetMs() { return 40.0; }

    // State for the panel and the tests
    double currentOffsetMs() const { return xMs; }           // deck B behind A when positive
    double deckGain (int deck) const { return deck ? gB : gA; }
    bool   isPlaying (int deck) const { return deck ? playB : playA; }
    double deckLevel (int deck) const { return deck ? levB : levA; }   // peak, decays
    int    cueCount() const { return cues; }                // RELEASEs so far (panel flash)
    double relativeSpeedPct() const { return lastRate * 100.0; }      // B relative to A, drift included

    // Static helpers
    static double lingerFactor (double gapMs);      // sweep speed share at this gap
    static double hfCornerHz (double age);
    static double hissDb (double age);
    static double wowPeakPct (double v);
    static double flutterPeakPct (double v);
    static double driftSigmaPct (double v);

private:
    enum { kBufSize = 32768, kBufMask = kBufSize - 1, kTaps = 16, kHalf = 8, kPhases = 512 };

    struct Deck
    {
        bool playing;
        double speed;           // fraction (0.001 = 0.1 %)
        double wowT, wow, ageT, age, appliedAge;
        double gain;            // pause fade
        // wow and flutter: phases and rates (Hz)
        double ph[4], rate[4], rateT[4];
        double scrape;          // filtered noise
        unsigned seed;
        double modS;            // current delay modulation, seconds
        // tape path per channel
        Biquad bump[2], hf[2];
        FirstOrder lowCut[2];
        double hissAmp;
        double dropEnv, dropTarget; int dropLeft;
        double drive;
        // this machine's own heads and electronics (deck B differs from deck A)
        double trim, hfMul, bumpHz, apHz, apC;
        double apX[2], apY[2];
    };

    void   cue();
    void   updateTransport();             // once per sample
    void   applyAge (Deck& d);
    double deckModulation (Deck& d);      // seconds
    inline double tapePath (Deck& d, int ch, double v);
    inline int  kernel (double delaySamples, double h[kTaps]) const;    // returns the first tap's index
    inline double apply (const float* b, int i0, const double h[kTaps]) const;
    void processImpl (const float* const* in, float* const* out, int nch, int n);
    inline double rnd (unsigned& s) const;    // -1..1
    inline double gauss (unsigned& s) const;

    double fs, dt;
    int latency;
    int writePos;

    // controls
    double offT, off1, off;           // OFFSET (ms) with inertia (a thumb on the reel)
    double driftT, drift;
    double balT, bal;
    double polT, pol;
    double inT, inG, outT, outG;
    int endMode;
    double smK, offK;

    // transport
    double travelMs;                  // since the last release
    double dir, dirS;                 // +1, or -1 after a bounce; dirS eases round the turn
    double driftSpeed;                // OU wander, fraction
    double lastRate;
    double xMs;                       // offset now
    int    startSign;                 // sign of the offset at the cue
    bool   crossed;
    // re-cue crossfade
    double xOldMs, fade;              // fade 1 -> 0 from the old offset to the new
    int cues;

    bool playA, playB;
    double gA, gB, levA, levB, levRel;

    Deck deck[2];
    unsigned noiseSeed;

    float buf[2][kBufSize];
    float table[kPhases + 1][kTaps];
};

} // namespace tbtapephase

#endif
