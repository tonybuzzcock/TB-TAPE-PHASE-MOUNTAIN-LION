// Params.h
// Parameter table shared by the VST wrapper, the editor and the preset store.
//
// Panel order: DECK A (PLAY/PAUSE, SPEED, WOW & FLUTTER, TAPE AGE), the
// centre section (OFFSET, DRIFT, BALANCE, POLARITY, RELEASE), DECK B (the
// same four), then the plugin strip (END mode, CUE ON PLAY, INPUT, OUTPUT)
// and BYPASS (this plugin only, not the host's; presets leave it alone).
// New parameters go on the end, so saved sessions and presets keep working.

#ifndef TBTAPEPHASE_PARAMS_H
#define TBTAPEPHASE_PARAMS_H

#include <cmath>

namespace tbtapephase
{

enum Param
{
    // Deck A
    kPauseA = 0, kSpeedA, kWowA, kAgeA,
    // Centre
    kOffset, kDrift, kBalance, kPolarity, kRelease,
    // Deck B
    kPauseB, kSpeedB, kWowB, kAgeB,
    // Plugin strip
    kEnd, kCueOnPlay, kInput, kOutput,
    kBypass,
    kNumParams
};

enum Kind { kPauseSw, kSpeedPct, kKnob, kOffsetMs, kBalanceSel, kPolaritySw, kTrigger, kEndSel, kSwitch, kDb12, kDb24, kBypassSw };

const char* const kParamNames[kNumParams] = {
    "PauseA", "SpeedA", "WowFlA", "AgeA",
    "Offset", "Drift", "Balance", "Polarity", "Release",
    "PauseB", "SpeedB", "WowFlB", "AgeB",
    "End", "CueOnPly", "Input", "Output",
    "Bypass"
};

const int kParamKind[kNumParams] = {
    kPauseSw, kSpeedPct, kKnob, kKnob,
    kOffsetMs, kKnob, kBalanceSel, kPolaritySw, kTrigger,
    kPauseSw, kSpeedPct, kKnob, kKnob,
    kEndSel, kSwitch, kDb12, kDb24,
    kBypassSw
};

// SPEED: 0..1 -> -1 .. +1 %, square law so the slow end is easy to set
const double kSpeedRangePct = 1.0;
inline double speedPct (double v)
{
    const double u = 2.0 * v - 1.0;
    return kSpeedRangePct * (u < 0.0 ? -u * u : u * u);
}
inline double speedValue (double pct)
{
    double u = pct / kSpeedRangePct;
    u = u < 0.0 ? -std::sqrt (-u) : std::sqrt (u);
    double v = 0.5 * (u + 1.0);
    return v < 0.0 ? 0.0 : (v > 1.0 ? 1.0 : v);
}

// OFFSET: 0..1 -> -20 .. +20 ms (deck B behind deck A when positive)
const double kOffsetRangeMs = 20.0;
inline double offsetMs (double v) { return (2.0 * v - 1.0) * kOffsetRangeMs; }

const float kDefaults[kNumParams] = {
    0.0f,                      // DECK A playing
    0.5f,                      // DECK A SPEED 0.00 %
    0.2f,                      // DECK A WOW & FLUTTER 2
    0.3f,                      // DECK A TAPE AGE 3
    0.7f,                      // OFFSET +8 ms: deck B released a little late
    0.25f,                     // DRIFT 2.5
    0.5f,                      // BALANCE: both decks equal (deepest notches)
    0.0f,                      // POLARITY normal
    0.0f,                      // RELEASE (momentary)
    0.0f,                      // DECK B playing
    0.658113883f,              // DECK B SPEED +0.10 %: catches deck A up and passes it
    0.2f,                      // DECK B WOW & FLUTTER 2
    0.3f,                      // DECK B TAPE AGE 3
    1.0f,                      // END: BOUNCE (sweeps back and forth through zero)
    1.0f,                      // CUE ON PLAY on
    0.5f, 0.5f,                // INPUT, OUTPUT 0 dB
    0.0f                       // BYPASS off
};

const double kInputRangeDb  = 12.0;
const double kOutputRangeDb = 24.0;

enum EndMode { kEndHold = 0, kEndLoop, kEndBounce };
inline int endIndex (float v)
{
    const int r = (int) (v * 2.0f + 0.5f);
    return r < 0 ? 0 : (r > 2 ? 2 : r);
}
inline float endValue (int m) { return (float) m * 0.5f; }

inline bool isOn (float v) { return v >= 0.5f; }

// Parameters a preset leaves alone: BYPASS, the momentary RELEASE and the deck keys
inline bool presetSkips (int p) { return p == kBypass || p == kRelease || p == kPauseA || p == kPauseB; }

} // namespace tbtapephase

#endif
