# TB Tape Phase (Mountain Lion VST)

Tape phasing as it was done in the 1960s and 70s: the same material on two
machines, one released a moment after the other, the second catching up and
passing the first. Built as two cassette decks side by side.

VST 2.4, 64-bit Intel, for Mac OS X 10.8.5 (Pro Tools 11 through Blue Cat
PatchWork). Built and tested on GitHub Actions.

## How it works

- Both decks play the input from tape positions around a common 30 ms delay
  (reported to the host as latency). Deck B sits half the OFFSET behind, deck A
  half ahead, so deck B can run behind deck A **or ahead of it** and pass
  straight through zero. That's the through-zero "jet": the notches race up
  out of hearing and the sound collapses for an instant. An ordinary flanger
  can't do it.
- The read points are interpolated with a 16-tap windowed sinc, so the sweep
  stays clean even when the gap is a fraction of a sample.
- **SPEED** on each deck (+/-1 %, fine near zero) sets the sweep. Deck B faster
  than deck A catches it up: 0.1 % = 1 ms per second. **DRIFT** adds a slow
  random wander of the two motors, so no two passes are the same. The sweep
  slows as the decks meet (to a fifth of the set speed at zero, back to full
  speed a few ms away), so each pass lingers in the jet as it does when you
  ease the pause button out, rather than flying through it.
- Each deck has its own **WOW & FLUTTER** (reel and capstan wow plus flutter and
  scrape) and **TAPE AGE**: saturation, head bump, top loss (16 kHz new down
  to about 6 kHz old), hiss and, on old tape, dropouts. So the copies never
  cancel perfectly, just as with real decks. Deck B is also a slightly
  different machine (0.4 dB lower, a little less top, its head bump at 100 Hz
  and its heads a touch out of alignment), so the jet at zero goes deep
  (about -23 dB, inverted) but never drops to digital silence.
- **BALANCE** blends the decks (A = B gives the deepest notches). **POLARITY**
  INVERT flips deck B for the hollow "negative" sweep that nearly vanishes at
  zero.
- **RELEASE** is your pause buttons let go: both decks re-cue to OFFSET, with a
  40 ms crossfade. Letting either deck off PAUSE does the same. With **CUE ON
  PLAY** on, the host's transport starting does it too, so a mix sweeps the
  same way every time it's played from the same spot.
- **AT END**: HOLD (stay where the sweep runs out), LOOP (once it has crossed
  zero and gone as far again, re-cue) or BOUNCE (turn round at +/-OFFSET and
  sweep back, easing round the turn).
- The panel: the cassettes' hubs turn and their packs wind across while a deck
  plays. They stop on PAUSE and when the host's transport is stopped. The
  centre meter shows deck B against deck A on a square-root scale, so the
  region round zero is wide open. **BYPASS** is this plugin's own (it never
  touches the host's bypass) and passes the dry input delayed by the latency,
  so nothing jumps. Named presets, 6 slots.

## Estimates to tune by ear

These are named constants at the top of `Source/DSP/TapePhase.cpp`:
the 30 ms common delay and 40 ms maximum gap, wow 0.35 % / flutter 0.12 % peak at
10, motor drift 0.10 % rms at 10, HF corner 16 kHz -> 6 kHz with age, head bump
90 Hz +1..3 dB, hiss -84..-60 dBFS, dropouts above age 4.5, the 40 ms re-cue fade,
the 0.25 s ease at a BOUNCE turn, the deck B differences (-0.4 dB, 95 % of the top, 100 Hz bump,
20 kHz all-pass for head alignment), and the linger near zero (a fifth of the
speed at zero, over about 1.2 ms either side).

## Install

Actions -> latest run -> Artifacts -> `TB-TAPE-PHASE-mountain-lion-vst`, unzip
twice, copy `TB Tape Phase.vst` to `/Library/Audio/Plug-Ins/VST/`, rescan in
PatchWork.

## Tests

`make -C Tests run` (DSP: latency, notch positions and depth, cancellation
through zero, sweep rate, END modes, RELEASE, PAUSE, BALANCE, wow, tape age,
stability 1.2 kHz-384 kHz, CPU, demo WAVs) and `make -C Tests vst-run` (the
plugin in a mini host). The Mac job also opens the panel offscreen, drives every
control, checks the spools turn and stop, and publishes screenshots to the
`gui-preview` branch.
