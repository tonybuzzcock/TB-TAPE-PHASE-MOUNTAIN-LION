// vst_host_test.cpp
// A minimal VST 2.4 host that loads the built plugin binary through its entry
// point and checks it behaves: opcodes, parameters, processing, latency,
// BYPASS lined up with the latency, the host transport (CUE ON PLAY),
// sample-rate changes, in-place buffers and shutdown.
//
//   vst_host_test <path to plugin binary>
// On macOS pass the binary inside the bundle:
//   "TB Tape Phase.vst/Contents/MacOS/TBTapePhase"

#include "../Source/VST2/vst2_abi.h"
#include "../Source/DSP/TapePhase.h"
#include "../Source/VST2/Params.h"

#include <dlfcn.h>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <ctime>
#include <algorithm>
#include <vector>

using namespace tbtapephase;

static int failures = 0;
static void check (bool ok, const char* what)
{
    std::printf ("  %s  %s\n", ok ? "ok  " : "FAIL", what);
    if (! ok) ++failures;
}

static int automateCalls = 0, ioChangedCalls = 0;
static bool hostHasTime = false;
static VstTimeInfo timeInfo;
static VstIntPtr VST_CALL hostCallback (AEffect*, VstInt32 opcode, VstInt32, VstIntPtr, void*, float)
{
    switch (opcode)
    {
        case audioMasterVersion:   return 2400;
        case audioMasterAutomate:  ++automateCalls; return 0;
        case audioMasterIOChanged: ++ioChangedCalls; return 1;
        case audioMasterGetTime:   return hostHasTime ? (VstIntPtr) &timeInfo : 0;
        default:                   return 0;
    }
}

typedef AEffect* (*EntryProc) (audioMasterCallback);

static VstIntPtr call (AEffect* e, VstInt32 op, VstInt32 idx = 0, VstIntPtr val = 0, void* ptr = 0, float opt = 0.0f)
{
    return e->dispatcher (e, op, idx, val, ptr, opt);
}

static bool finite (const std::vector<float>& x)
{
    for (size_t i = 0; i < x.size(); ++i)
        if (! (x[i] == x[i]) || std::fabs (x[i]) > 100.0f) return false;
    return true;
}

static void runBlocks (AEffect* e, std::vector<float>& l, std::vector<float>& r,
                       std::vector<float>& ol, std::vector<float>& orr, int block)
{
    for (size_t pos = 0; pos < l.size(); pos += block)
    {
        const int n = (int) ((l.size() - pos) < (size_t) block ? l.size() - pos : block);
        float* in[2]  = { &l[pos], &r[pos] };
        float* out[2] = { &ol[pos], &orr[pos] };
        e->processReplacing (e, in, out, n);
    }
}

int main (int argc, char** argv)
{
    if (argc < 2) { std::printf ("usage: %s <plugin binary>\n", argv[0]); return 2; }

    std::printf ("Loading %s\n", argv[1]);
    void* lib = dlopen (argv[1], RTLD_NOW | RTLD_LOCAL);
    if (! lib) { std::printf ("dlopen failed: %s\n", dlerror()); return 1; }

    EntryProc entry = (EntryProc) dlsym (lib, "VSTPluginMain");
    check (entry != 0, "exports VSTPluginMain");
#if defined(__APPLE__)
    check (dlsym (lib, "main_macho") != 0, "exports main_macho (older Mac hosts)");
#endif
    if (! entry) return 1;

    AEffect* e = entry (hostCallback);
    check (e != 0, "entry point returns an effect");
    if (! e) return 1;

    std::printf ("\nIdentity\n");
    check (e->magic == kEffectMagic, "magic is 'VstP'");
    check (e->numInputs == 2 && e->numOutputs == 2, "stereo in/out");
    check (e->numParams == kNumParams && kNumParams == 18, "18 parameters (4 + 5 + 4 panel, 4 strip, Bypass)");
    check ((e->flags & effFlagsCanReplacing) != 0, "processReplacing supported");
    check ((e->flags & effFlagsIsSynth) == 0, "not flagged as an instrument");
    check (e->initialDelay == 1323, "reports 30 ms latency at 44.1 kHz (1323 samples)");
    check (ioChangedCalls == 0, "no host calls while being created");
    check (call (e, effGetTailSize) > 1323, "reports a tail longer than the latency");
    check (e->uniqueID == VST_FOURCC ('T', 'B', 't', 'p'), "unique ID 'TBtp'");
    char buf[256];
    std::memset (buf, 0, sizeof (buf));
    call (e, effGetEffectName, 0, 0, buf);
    std::printf ("  name: %s, latency %d samples\n", buf, e->initialDelay);
    check (std::strcmp (buf, "TB Tape Phase") == 0, "effect name");
    check (call (e, effGetPlugCategory) == kPlugCategEffect, "category: effect");
    check (call (e, effGetVstVersion) == 2400, "VST 2.4");
    check (call (e, effCanDo, 0, 0, (void*) "receiveVstMidiEvent") == -1, "declines MIDI");
    check (call (e, effCanDo, 0, 0, (void*) "receiveVstTimeInfo") == 1, "asks for the host's transport");

    call (e, effOpen);
    call (e, effSetSampleRate, 0, 0, 0, 44100.0f);
    call (e, effSetBlockSize, 0, 512);

    std::printf ("\nParameters\n");
    const char* expectDisp[18] = {
        "Play", "+0.00", "2.0", "3.0",
        "+8.0", "2.5", "A = B", "Normal", "-",
        "Play", "+0.10", "2.0", "3.0",
        "Bounce", "On", "+0.0", "+0.0",
        "In" };
    for (int i = 0; i < kNumParams; ++i)
    {
        char name[64] = { 0 }, disp[64] = { 0 }, label[64] = { 0 };
        call (e, effGetParamName, i, 0, name);
        call (e, effGetParamDisplay, i, 0, disp);
        call (e, effGetParamLabel, i, 0, label);
        std::printf ("  %-8s = %-7s %-3s (%.3f)\n", name, disp, label, e->getParameter (e, i));
        check (std::strcmp (name, kParamNames[i]) == 0 && std::strlen (name) <= 8 && std::strlen (disp) <= 8,
               "name and display string length");
        check (std::strcmp (disp, expectDisp[i]) == 0, "default value as on the panel");
    }
    e->setParameter (e, kOffset, 0.25f);
    check (std::fabs (e->getParameter (e, kOffset) - 0.25f) < 1e-6f, "set/get round trip");
    e->setParameter (e, kOffset, 7.0f);
    check (e->getParameter (e, kOffset) == 1.0f, "out-of-range values are clamped");
    std::memset (buf, 0, sizeof (buf));
    call (e, effGetParamDisplay, kOffset, 0, buf);
    check (std::strcmp (buf, "+20.0") == 0, "OFFSET shows +20.0 ms at the top");
    e->setParameter (e, kOffset, kDefaults[kOffset]);
    e->setParameter (e, kSpeedB, 0.0f);
    std::memset (buf, 0, sizeof (buf));
    call (e, effGetParamDisplay, kSpeedB, 0, buf);
    check (std::strcmp (buf, "-1.00") == 0, "SPEED shows -1.00 % at the bottom");
    e->setParameter (e, kSpeedB, kDefaults[kSpeedB]);
    e->setParameter (e, kEnd, 0.5f);
    std::memset (buf, 0, sizeof (buf));
    call (e, effGetParamDisplay, kEnd, 0, buf);
    check (std::strcmp (buf, "Loop") == 0, "END in the middle is LOOP");
    e->setParameter (e, kEnd, kDefaults[kEnd]);
    e->setParameter (e, kOutput, 1.0f);
    std::memset (buf, 0, sizeof (buf));
    call (e, effGetParamDisplay, kOutput, 0, buf);
    check (std::strcmp (buf, "+24.0") == 0, "Output shows +24.0 dB at max");
    e->setParameter (e, kOutput, 0.5f);
    e->setParameter (e, 99, 0.5f);   // must be ignored, not crash
    check (e->getParameter (e, 99) == 0.0f, "invalid parameter index is harmless");

    std::printf ("\nProcessing\n");
    call (e, effMainsChanged, 0, 1);
    const int sr = 44100;
    std::vector<float> l (sr * 2), r (sr * 2), ol (sr * 2), orr (sr * 2);
    for (size_t i = 0; i < l.size(); ++i)
        l[i] = r[i] = (float) (0.2 * std::sin (2.0 * 3.14159265358979 * 196.0 * i / sr)
                             + 0.1 * std::sin (2.0 * 3.14159265358979 * 1234.0 * i / sr));

    // Reference: the DSP core directly, same settings as the plugin defaults
    TapePhase* refp = new TapePhase();
    TapePhase& ref = *refp;
    for (int k = 0; k < 2; ++k)
    {
        ref.setPlaying (k, true);
        ref.setSpeedPct (k, speedPct (kDefaults[k ? kSpeedB : kSpeedA]));
        ref.setWowFlutter (k, kDefaults[k ? kWowB : kWowA]);
        ref.setTapeAge (k, kDefaults[k ? kAgeB : kAgeA]);
    }
    ref.setOffsetMs (offsetMs (kDefaults[kOffset])); ref.setDrift (kDefaults[kDrift]);
    ref.setBalance (kDefaults[kBalance]); ref.setPolarityInverted (false); ref.setEndMode (kEndBounce);
    ref.setInputGainDb (0.0); ref.setOutputGainDb (0.0);
    ref.prepare (sr);
    ref.release();          // the plugin's first block: no transport info = playing, CUE ON PLAY
    std::vector<float> refOut (l.size());
    for (size_t pos = 0; pos < l.size(); pos += 512)
    {
        const int n = (int) std::min ((size_t) 512, l.size() - pos);
        ref.processMono (&l[pos], &refOut[pos], n);
    }
    delete refp;

    runBlocks (e, l, r, ol, orr, 512);
    double maxDiff = 0.0, maxLR = 0.0, pk = 0.0;
    for (size_t i = 0; i < l.size(); ++i)
    {
        maxDiff = std::max (maxDiff, (double) std::fabs (ol[i] - refOut[i]));
        maxLR = std::max (maxLR, (double) std::fabs (ol[i] - orr[i]));
        pk = std::max (pk, (double) std::fabs (ol[i]));
    }
    std::printf ("  output peak %.3f, max diff vs DSP core %.2g\n", pk, maxDiff);
    check (pk > 0.05, "produces output");
    check (maxDiff < 1e-6, "matches the DSP core sample for sample");
    check (maxLR == 0.0, "a mono source gives identical sides");
    check (finite (ol) && finite (orr), "output finite");

    // A stereo source keeps its sides apart
    {
        std::vector<float> a (sr), b (sr, 0.0f), oa (sr), ob (sr);
        for (int i = 0; i < sr; ++i) a[i] = (float) (0.2 * std::sin (2.0 * 3.14159265358979 * 330.0 * i / sr));
        e->setParameter (e, kAgeA, 0.0f); e->setParameter (e, kAgeB, 0.0f);    // no hiss on the silent side
        runBlocks (e, a, b, oa, ob, 256);
        double pl = 0.0, pr = 0.0;
        for (int i = sr / 2; i < sr; ++i) { pl = std::max (pl, (double) std::fabs (oa[i])); pr = std::max (pr, (double) std::fabs (ob[i])); }
        std::printf ("  left-only input: left %.3f, right %.2g\n", pl, pr);
        check (pl > 0.02 && pr < 1e-4 * pl, "stereo sides processed separately");
        e->setParameter (e, kAgeA, kDefaults[kAgeA]); e->setParameter (e, kAgeB, kDefaults[kAgeB]);
    }

    // In-place processing (output buffers are the input buffers)
    {
        std::vector<float> a (l), b (r);
        for (size_t pos = 0; pos < a.size(); pos += 333)
        {
            const int n = (int) ((a.size() - pos) < 333 ? a.size() - pos : 333);
            float* io[2] = { &a[pos], &b[pos] };
            e->processReplacing (e, io, io, n);
        }
        check (finite (a) && finite (b), "in-place processing, odd block size");
    }

    // Tiny and huge blocks
    {
        std::vector<float> a (l), b (r), oa (l.size()), ob (l.size());
        runBlocks (e, a, b, oa, ob, 1);
        check (finite (oa) && finite (ob), "1-sample blocks");
        runBlocks (e, a, b, oa, ob, 8192);
        check (finite (oa) && finite (ob), "8192-sample blocks");
    }

    // Silence in -> settles to silence out (new tape: no hiss)
    {
        e->setParameter (e, kAgeA, 0.0f); e->setParameter (e, kAgeB, 0.0f);
        e->setParameter (e, kWowA, 1.0f); e->setParameter (e, kWowB, 1.0f); e->setParameter (e, kDrift, 1.0f);
        std::vector<float> z (sr * 2, 0.0f), z2 (sr * 2, 0.0f), oa (sr * 2), ob (sr * 2);
        runBlocks (e, z, z2, oa, ob, 512);
        double tail = 0.0;
        for (int i = sr; i < sr * 2; ++i) tail = std::max (tail, (double) std::fabs (oa[i]));
        std::printf ("  residual after 1 s of silence (new tape, wow and drift at 10): %.2g\n", tail);
        check (tail < 1e-6, "silence settles to silence");
        e->setParameter (e, kAgeA, kDefaults[kAgeA]); e->setParameter (e, kAgeB, kDefaults[kAgeB]);
        e->setParameter (e, kWowA, kDefaults[kWowA]); e->setParameter (e, kWowB, kDefaults[kWowB]);
        e->setParameter (e, kDrift, kDefaults[kDrift]);
    }

    // BYPASS: this plugin only; fades to the dry input delayed by the latency, then passes it bit for bit
    {
        const int L = e->initialDelay;
        e->setParameter (e, kBypass, 1.0f);
        std::vector<float> a (l), b (r), oa (l.size()), ob (l.size());
        for (size_t i = 0; i < b.size(); ++i) b[i] *= -0.5f;
        runBlocks (e, a, b, oa, ob, 512);
        bool exact = true;
        for (size_t i = sr / 4; i < a.size(); ++i) if (oa[i] != a[i - L] || ob[i] != b[i - L]) exact = false;
        check (exact, "BYPASS passes the input bit for bit, delayed by the reported latency");
        std::vector<float> ia (l), ib (r);
        for (size_t i = 0; i < ib.size(); ++i) ib[i] *= -0.5f;
        std::vector<float> ca (ia), cb (ib);
        runBlocks (e, ia, ib, ia, ib, 37);
        bool exact2 = true;
        for (size_t i = sr / 4; i < ia.size(); ++i) if (ia[i] != ca[i - L] || ib[i] != cb[i - L]) exact2 = false;
        check (exact2, "and in place with odd block sizes");
        e->setParameter (e, kBypass, 0.0f);
        e->setParameter (e, kPolarity, 1.0f);
        runBlocks (e, a, b, oa, ob, 512);
        double d = 0.0;
        for (size_t i = sr / 4; i < a.size(); ++i) d += std::fabs (oa[i] - a[i - L]);
        check (d > 1.0, "effect back in after BYPASS");
        e->setParameter (e, kPolarity, 0.0f);
    }

    // RELEASE (rising edge) and CUE ON PLAY (the host's transport starting)
    {
        std::vector<float> a (512, 0.0f), b (512, 0.0f), oa (512), ob (512);
        float* in[2] = { &a[0], &b[0] };
        float* out[2] = { &oa[0], &ob[0] };
        // (the meters, as the panel reads them, are not reachable from here; the
        // DSP tests check the re-cue itself. Here: no crash, and the edge logic.)
        e->setParameter (e, kRelease, 1.0f);
        e->processReplacing (e, in, out, 512);
        e->setParameter (e, kRelease, 1.0f);       // held: no second cue
        e->setParameter (e, kRelease, 0.0f);
        e->processReplacing (e, in, out, 512);
        hostHasTime = true;
        std::memset (&timeInfo, 0, sizeof (timeInfo));
        timeInfo.sampleRate = 44100.0;
        timeInfo.flags = 0;                         // stopped
        e->processReplacing (e, in, out, 512);
        timeInfo.flags = kVstTransportPlaying;      // play
        e->processReplacing (e, in, out, 512);
        check (finite (oa), "RELEASE and transport changes process cleanly");
        hostHasTime = false;
    }

    std::printf ("\nSample-rate change to 96 kHz\n");
    call (e, effMainsChanged, 0, 0);
    call (e, effSetSampleRate, 0, 0, 0, 96000.0f);
    ioChangedCalls = 0;
    call (e, effMainsChanged, 0, 1);
    check (e->initialDelay == 2880 && ioChangedCalls == 1, "latency follows the sample rate (2880 samples) and the host is told");
    {
        const int sr2 = 96000;
        std::vector<float> a (sr2), b (sr2), oa (sr2), ob (sr2);
        for (int i = 0; i < sr2; ++i) { a[i] = (float) (0.2 * std::sin (2.0 * 3.14159265358979 * 196.0 * i / sr2)); b[i] = 0.5f * a[i]; }
        std::clock_t t0 = std::clock();
        runBlocks (e, a, b, oa, ob, 512);
        const double secs = (double) (std::clock() - t0) / CLOCKS_PER_SEC;
        check (finite (oa) && finite (ob), "runs at 96 kHz");
        std::printf ("  CPU at 96 kHz (stereo source): %.1f%% of one core\n", 100.0 * secs);
    }

    std::printf ("\nAutomation while processing\n");
    {
        std::vector<float> a (sr), b (sr), oa (sr), ob (sr);
        for (int i = 0; i < sr; ++i) a[i] = b[i] = (float) (0.3 * std::sin (2.0 * 3.14159265358979 * 110.0 * i / sr));
        for (size_t pos = 0; pos < a.size(); pos += 64)
        {
            const float t = (float) pos / a.size();
            for (int p = 0; p < kNumParams; ++p) e->setParameter (e, p, 0.5f + 0.5f * std::sin (6.2831853f * (p + 1) * t));
            const int n = (int) ((a.size() - pos) < 64 ? a.size() - pos : 64);
            float* in[2]  = { &a[pos], &b[pos] };
            float* out[2] = { &oa[pos], &ob[pos] };
            e->processReplacing (e, in, out, n);
        }
        double amax = 0.0; int nans = 0;
        for (size_t i = 0; i < oa.size(); ++i) { if (! (oa[i] == oa[i])) ++nans; else amax = std::max (amax, (double) std::fabs (oa[i])); }
        std::printf ("  automation: peak %.2f, NaNs %d\n", amax, nans);
        check (finite (oa), "all parameters automated together");
    }

    call (e, effMainsChanged, 0, 0);
    call (e, effClose);
    check (true, "effClose");
    dlclose (lib);

    std::printf ("\n%s (%d failure%s)\n", failures ? "FAILED" : "ALL HOST CHECKS PASSED", failures, failures == 1 ? "" : "s");
    return failures ? 1 : 0;
}
