// PanelLayout.h
// Where everything sits on the TB Tape Phase panel (1300 x 470, y down), shared
// by the panel (PanelView.mm) and the editor test, so the test clicks exactly
// where the controls are drawn. Plain C++.
//
//   DECK A (left)        |  centre: TAPE PHASE        |  DECK B (right)
//   cassette door with   |  OFFSET meter (centre zero)|  the same as deck A
//   spinning spools,     |  RELEASE                   |
//   counter, level meter,|  OFFSET  BALANCE  DRIFT    |
//   PLAY / PAUSE keys,   |  POLARITY: NORMAL / INVERT |
//   SPEED  WOW  AGE      |                            |
//   ---------------------------------------------------------------------
//   TB logo | AT END: HOLD LOOP BOUNCE | CUE ON PLAY | INPUT OUTPUT | BYPASS | SAVE 1-6 | readout

#ifndef TBTAPEPHASE_PANELLAYOUT_H
#define TBTAPEPHASE_PANELLAYOUT_H

#include "Params.h"

namespace tbtapephase
{
namespace layout
{

enum CtlType
{
    kCtlKnob,        // big knurled knob (r)
    kCtlSmallKnob,   // strip knob (r)
    kCtlPlay,        // deck PLAY key: lets go of PAUSE
    kCtlPause,       // deck PAUSE key: toggles
    kCtlRelease,     // momentary
    kCtlSelect,      // one of a row of lit keys: sets the parameter to 'value'
    kCtlToggle       // lit on/off key
};

struct Ctl
{
    int param;
    int type;
    double cx, cy;        // centre
    double w, h;          // keys: size; knobs: w = radius
    float value;          // kCtlSelect: the value this key sets
    const char* text;     // printed on the key (or the knob's label)
};

// Deck columns
const double kDeckX[2] = { 12.0, 810.0 };
const double kDeckW = 478.0;
const double kCentreX0 = 502.0, kCentreX1 = 798.0, kCentreCx = 650.0;
const double kStripY = 388.0;

// Within a deck (add kDeckX)
const double kDoorX = 16.0, kDoorY = 38.0, kDoorW = 290.0, kDoorH = 192.0;
const double kShellX = 30.0, kShellY = 50.0, kShellW = 262.0, kShellH = 166.0;
const double kCounterX = 322.0, kCounterY = 44.0, kCounterW = 140.0, kCounterH = 36.0;
const double kVuX = 322.0, kVuY = 100.0, kVuW = 140.0, kVuH = 78.0;
const double kKeyY = 209.0, kKeyH = 38.0, kKeyW = 66.0;
const double kPlayCx = 355.0, kPauseCx = 429.0;
const double kKnobY = 300.0, kKnobR = 24.0;
const double kSpeedCx = 80.0, kWowCx = 239.0, kAgeCx = 398.0;

// Centre
const double kMeterX = 532.0, kMeterY = 50.0, kMeterW = 236.0, kMeterH = 106.0;
const double kReleaseCy = 186.0, kReleaseW = 150.0, kReleaseH = 38.0;
const double kCentreKnobY = 256.0, kCentreKnobR = 22.0;
const double kPolY = 340.0, kPolW = 74.0, kPolH = 28.0;

// Strip
const double kSmallR = 16.0;
const double kStripKeyY = 426.0, kStripKeyH = 28.0;

const Ctl kCtls[] = {
    // Deck A
    { kPauseA, kCtlPlay,     12.0 + kPlayCx,  kKeyY, kKeyW, kKeyH, 0.0f, "PLAY" },
    { kPauseA, kCtlPause,    12.0 + kPauseCx, kKeyY, kKeyW, kKeyH, 0.0f, "PAUSE" },
    { kSpeedA, kCtlKnob,     12.0 + kSpeedCx, kKnobY, kKnobR, 0.0, 0.0f, "SPEED" },
    { kWowA,   kCtlKnob,     12.0 + kWowCx,   kKnobY, kKnobR, 0.0, 0.0f, "WOW & FLUTTER" },
    { kAgeA,   kCtlKnob,     12.0 + kAgeCx,   kKnobY, kKnobR, 0.0, 0.0f, "TAPE AGE" },
    // Centre
    { kRelease,  kCtlRelease, kCentreCx, kReleaseCy, kReleaseW, kReleaseH, 1.0f, "RELEASE" },
    { kOffset,   kCtlKnob,    kCentreCx - 96.0, kCentreKnobY, kCentreKnobR, 0.0, 0.0f, "OFFSET" },
    { kBalance,  kCtlKnob,    kCentreCx,        kCentreKnobY, kCentreKnobR, 0.0, 0.0f, "BALANCE" },
    { kDrift,    kCtlKnob,    kCentreCx + 96.0, kCentreKnobY, kCentreKnobR, 0.0, 0.0f, "DRIFT" },
    { kPolarity, kCtlSelect,  kCentreCx - 39.0, kPolY, kPolW, kPolH, 0.0f, "NORMAL" },
    { kPolarity, kCtlSelect,  kCentreCx + 39.0, kPolY, kPolW, kPolH, 1.0f, "INVERT" },
    // Deck B
    { kPauseB, kCtlPlay,     810.0 + kPlayCx,  kKeyY, kKeyW, kKeyH, 0.0f, "PLAY" },
    { kPauseB, kCtlPause,    810.0 + kPauseCx, kKeyY, kKeyW, kKeyH, 0.0f, "PAUSE" },
    { kSpeedB, kCtlKnob,     810.0 + kSpeedCx, kKnobY, kKnobR, 0.0, 0.0f, "SPEED" },
    { kWowB,   kCtlKnob,     810.0 + kWowCx,   kKnobY, kKnobR, 0.0, 0.0f, "WOW & FLUTTER" },
    { kAgeB,   kCtlKnob,     810.0 + kAgeCx,   kKnobY, kKnobR, 0.0, 0.0f, "TAPE AGE" },
    // Strip
    { kEnd,       kCtlSelect,    160.0, kStripKeyY, 54.0, kStripKeyH, 0.0f, "HOLD" },
    { kEnd,       kCtlSelect,    217.0, kStripKeyY, 54.0, kStripKeyH, 0.5f, "LOOP" },
    { kEnd,       kCtlSelect,    274.0, kStripKeyY, 54.0, kStripKeyH, 1.0f, "BOUNCE" },
    { kCueOnPlay, kCtlToggle,    348.0, kStripKeyY, 70.0, kStripKeyH, 0.0f, "CUE ON PLAY" },
    { kInput,     kCtlSmallKnob, 426.0, 424.0, kSmallR, 0.0, 0.0f, "INPUT" },
    { kOutput,    kCtlSmallKnob, 502.0, 424.0, kSmallR, 0.0, 0.0f, "OUTPUT" },
    { kBypass,    kCtlToggle,    580.0, kStripKeyY, 60.0, kStripKeyH, 0.0f, "BYPASS" },   // this plugin only
};
const int kNumCtls = (int) (sizeof (kCtls) / sizeof (kCtls[0]));

// Presets and readout
const double kSaveX = 640.0, kSaveY = 410.0, kSaveW = 50.0, kSaveH = 32.0;
const double kSlotX0 = 704.0, kSlotPitch = 42.0, kSlotW = 36.0, kSlotY = 410.0, kSlotH = 32.0;
const double kReadX = 970.0, kReadY = 408.0, kReadW = 318.0, kReadH = 36.0;

inline double slotCx (int k) { return kSlotX0 + k * kSlotPitch + kSlotW * 0.5; }
inline double slotCy ()      { return kSlotY + kSlotH * 0.5; }

// Readout names
const char* const kReadNames[kNumParams] = {
    "DECK A", "DECK A SPEED", "DECK A WOW & FLUTTER", "DECK A TAPE AGE",
    "OFFSET", "DRIFT", "BALANCE", "DECK B POLARITY", "RELEASE",
    "DECK B", "DECK B SPEED", "DECK B WOW & FLUTTER", "DECK B TAPE AGE",
    "AT END", "CUE ON PLAY", "INPUT", "OUTPUT", "BYPASS"
};

} // namespace layout
} // namespace tbtapephase

#endif
