// TapePhaseVST.cpp
// VST 2.4 wrapper for TB Tape Phase (two cassette decks, tape phasing).
//
// - Parameters follow the panel: deck A, the centre section, deck B, then the
//   plugin strip (END, CUE ON PLAY, INPUT, OUTPUT) and BYPASS.
// - Stereo in, stereo out through one pair of decks (a stereo cassette: one
//   transport, one set of motors). A mono source (both inputs identical) is
//   processed once and copied.
// - Latency: the decks' common delay, 30 ms, reported to the host (and
//   updated with audioMasterIOChanged when the sample rate changes).
// - RELEASE is momentary: a rising edge re-cues the decks. With CUE ON PLAY on,
//   the host's transport starting does the same, so a mix sweeps the same way
//   every time it is played from the same place.
// - BYPASS (the panel button) crossfades to the dry input delayed by the
//   latency, then passes it bit for bit; it is not tied to the host's bypass,
//   so PatchWork is unaffected; presets leave it alone.
// - On the Mac, a custom panel (PanelView.mm); elsewhere generic controls.
// - Plain C++98; the editor uses only Cocoa APIs present in Mac OS X 10.8.5.

#include "vst2_abi.h"
#include "Params.h"
#include "Editor.h"
#include "Presets.h"
#include "../DSP/TapePhase.h"

#include <cmath>
#include <cstdio>
#include <cstring>
#include <algorithm>

#if defined(__SSE__) || defined(__x86_64__) || defined(_M_X64)
  #include <xmmintrin.h>
  #define TBVS_HAVE_SSE 1
#endif

namespace
{

const VstInt32 kUniqueID    = VST_FOURCC ('T', 'B', 't', 'p');
const VstInt32 kVersion     = 1000;       // 1.0.0
const VstInt32 kNumChannels = 2;
const char* const kPluginName = "TB Tape Phase";

using namespace tbtapephase;

// Readouts never show minus zero
inline double noNegZero (double x, double step) { return std::fabs (x) < 0.5 * step ? 0.0 : x; }

void copyString (char* dst, const char* src, size_t maxLen)
{
    std::strncpy (dst, src, maxLen);
    dst[maxLen] = 0;
}

class TapePhaseVST : public EditorHost
{
public:
    explicit TapePhaseVST (audioMasterCallback hostCallback)
        : host (hostCallback), sampleRate (44100.0), editor (0), byp (0.0f), bypK (0.01f),
          dryPos (0), wasPlaying (false), running (1.0f), releaseHeld (false), blocks (0)
    {
        std::memset (&effect, 0, sizeof (effect));
        effect.magic = kEffectMagic;
        effect.dispatcher = &dispatcherProc;
        effect.process = &processAccumulateProc;
        effect.setParameter = &setParameterProc;
        effect.getParameter = &getParameterProc;
        effect.processReplacing = &processReplacingProc;
        effect.processDoubleReplacing = 0;
        effect.numPrograms = 1;
        effect.numParams = kNumParams;
        effect.numInputs = kNumChannels;
        effect.numOutputs = kNumChannels;
        effect.flags = effFlagsCanReplacing;
#if defined(__APPLE__)
        effect.flags |= effFlagsHasEditor;
#endif
        effect.initialDelay = unit.latencySamples();
        effect.ioRatio = 1.0f;
        effect.object = this;
        effect.uniqueID = kUniqueID;
        effect.version = kVersion;

        for (int i = 0; i < kNumParams; ++i)
            params[i] = kDefaults[i];

        copyString (programName, "Default", kVstMaxProgNameLen);
        applyAllParams();
        prepare();
    }

    ~TapePhaseVST()
    {
#if defined(__APPLE__)
        if (editor) editorClose (editor);
#endif
    }

    AEffect* getAEffect() { return &effect; }

    //==========================================================================
    // EditorHost
    float getParam (int index) const
    {
        return (index >= 0 && index < kNumParams) ? params[index] : 0.0f;
    }
    void getParamDisplay (int index, char* text) const
    {
        if (index >= 0 && index < kNumParams) formatParam (index, text);
        else text[0] = 0;
    }
    float getMeter (int which) const
    {
        switch (which)
        {
            case kMeterOffset:  return (float) unit.currentOffsetMs();
            case kMeterLevelA:  return (float) unit.deckLevel (0);
            case kMeterLevelB:  return (float) unit.deckLevel (1);
            case kMeterRunning: return running;
            case kMeterCues:    return (float) unit.cueCount();
            case kMeterRate:    return (float) unit.relativeSpeedPct();
            case kMeterBlocks:  return (float) (blocks & 0xFFFFF);
            default:            return 0.0f;
        }
    }
    void guiBeginEdit (int index) { if (host) host (&effect, audioMasterBeginEdit, index, 0, 0, 0.0f); }
    void guiEndEdit (int index)   { if (host) host (&effect, audioMasterEndEdit, index, 0, 0, 0.0f); }
    void guiSetParam (int index, float value)
    {
        setParameter (index, value);
        if (host && index >= 0 && index < kNumParams)
            host (&effect, audioMasterAutomate, index, 0, 0, params[index]);
    }

    void refreshPresets() { presets.load(); }
    bool presetExists (int slot) const { return presets.has (slot); }
    bool savePreset (int slot)
    {
        presets.load();                 // keep slots saved by other instances
        presets.put (slot, params);
        return presets.save();
    }
    void presetName (int slot, char* text, int size) const
    {
        if (! text || size <= 0) return;
        const std::string n = presets.name (slot);
        std::strncpy (text, n.c_str(), (size_t) size - 1);
        text[size - 1] = 0;
    }
    bool renamePreset (int slot, const char* name)
    {
        presets.load();                 // keep slots saved by other instances
        if (! presets.has (slot)) return false;
        presets.setName (slot, name ? name : "");
        return presets.save();
    }
    bool loadPreset (int slot)
    {
        float v[kNumParams];
        if (! presets.get (slot, v)) return false;
        for (int i = 0; i < kNumParams; ++i)
        {
            if (presetSkips (i)) continue;     // BYPASS, RELEASE and the deck keys stay as they are
            guiBeginEdit (i);
            guiSetParam (i, v[i]);
            guiEndEdit (i);
        }
        unit.release();                     // a recalled sweep starts from its OFFSET
        return true;
    }

private:
    //==========================================================================
    static TapePhaseVST* self (AEffect* e) { return static_cast<TapePhaseVST*> (e->object); }

    static VstIntPtr VST_CALL dispatcherProc (AEffect* e, VstInt32 opcode, VstInt32 index,
                                              VstIntPtr value, void* ptr, float opt)
    {
        TapePhaseVST* p = self (e);
        if (opcode == effClose)
        {
            delete p;
            return 1;
        }
        return p->dispatch (opcode, index, value, ptr, opt);
    }

    static void VST_CALL setParameterProc (AEffect* e, VstInt32 index, float value)
    {
        self (e)->setParameter (index, value);
    }

    static float VST_CALL getParameterProc (AEffect* e, VstInt32 index)
    {
        TapePhaseVST* p = self (e);
        return (index >= 0 && index < kNumParams) ? p->params[index] : 0.0f;
    }

    static void VST_CALL processReplacingProc (AEffect* e, float** in, float** out, VstInt32 n)
    {
        self (e)->processReplacing (in, out, n);
    }

    static void VST_CALL processAccumulateProc (AEffect* e, float** in, float** out, VstInt32 n)
    {
        TapePhaseVST* p = self (e);
        float* tmp[kNumChannels];
        for (int c = 0; c < kNumChannels; ++c)
            tmp[c] = p->scratch[c];

        VstInt32 done = 0;
        while (done < n)
        {
            const VstInt32 chunk = (n - done) < kScratch ? (n - done) : kScratch;
            float* ins[kNumChannels];
            for (int c = 0; c < kNumChannels; ++c)
                ins[c] = in[c] + done;
            p->processReplacing (ins, tmp, chunk);
            for (int c = 0; c < kNumChannels; ++c)
                for (VstInt32 i = 0; i < chunk; ++i)
                    out[c][done + i] += tmp[c][i];
            done += chunk;
        }
    }

    //==========================================================================
    VstIntPtr dispatch (VstInt32 opcode, VstInt32 index, VstIntPtr value, void* ptr, float opt)
    {
        switch (opcode)
        {
            case effOpen:              return 0;
            case effSetProgram:        return 0;
            case effGetProgram:        return 0;
            case effSetProgramName:
                if (ptr) copyString (programName, (const char*) ptr, kVstMaxProgNameLen);
                return 0;
            case effGetProgramName:
                if (ptr) copyString ((char*) ptr, programName, kVstMaxProgNameLen);
                return 0;
            case effGetProgramNameIndexed:
                if (ptr && index == 0) { copyString ((char*) ptr, programName, kVstMaxProgNameLen); return 1; }
                return 0;

            case effGetParamLabel:
                if (ptr && index >= 0 && index < kNumParams)
                {
                    const int k = kParamKind[index];
                    const char* lab = "";
                    if (k == kDb12 || k == kDb24) lab = "dB";
                    else if (k == kSpeedPct) lab = "%";
                    else if (k == kOffsetMs) lab = "ms";
                    copyString ((char*) ptr, lab, kVstMaxParamStrLen);
                }
                return 0;
            case effGetParamDisplay:
                if (ptr && index >= 0 && index < kNumParams)
                    formatParam (index, (char*) ptr);
                return 0;
            case effGetParamName:
                if (ptr && index >= 0 && index < kNumParams)
                    copyString ((char*) ptr, kParamNames[index], kVstMaxParamStrLen);
                return 0;
            case effCanBeAutomated:
                return (index >= 0 && index < kNumParams) ? 1 : 0;

            case effSetSampleRate:
                if (opt > 0.0f) sampleRate = opt;
                return 0;
            case effSetBlockSize:
                return 0;
            case effMainsChanged:
                if (value) prepare();
                return 0;

#if defined(__APPLE__)
            case effEditGetRect:
                if (ptr)
                {
                    editRect.top = 0; editRect.left = 0;
                    editRect.bottom = (short) kEditorHeight; editRect.right = (short) kEditorWidth;
                    *(ERect**) ptr = &editRect;
                    return 1;
                }
                return 0;
            case effEditOpen:
                if (editor) { editorClose (editor); editor = 0; }
                if (ptr) editor = editorOpen (ptr, this);
                return editor ? 1 : 0;
            case effEditClose:
                if (editor) { editorClose (editor); editor = 0; }
                return 0;
            case effEditIdle:
                return 0;
#endif
            case effGetPlugCategory:   return kPlugCategEffect;
            case effGetEffectName:
                if (ptr) copyString ((char*) ptr, kPluginName, kVstMaxEffectNameLen);
                return 1;
            case effGetProductString:
                if (ptr) copyString ((char*) ptr, kPluginName, kVstMaxProductStrLen);
                return 1;
            case effGetVendorString:
                if (ptr) copyString ((char*) ptr, "TB", kVstMaxVendorStrLen);
                return 1;
            case effGetVendorVersion:  return kVersion;
            case effGetVstVersion:     return 2400;

            case effCanDo:
                if (ptr)
                {
                    const char* s = (const char*) ptr;
                    if (! std::strcmp (s, "plugAsChannelInsert") || ! std::strcmp (s, "plugAsSend"))
                        return 1;
                    if (! std::strcmp (s, "receiveVstTimeInfo"))
                        return 1;
                    if (! std::strcmp (s, "receiveVstEvents") || ! std::strcmp (s, "receiveVstMidiEvent")
                        || ! std::strcmp (s, "sendVstEvents") || ! std::strcmp (s, "sendVstMidiEvent"))
                        return -1;
                }
                return 0;

            case effGetTailSize:       return (VstIntPtr) (unit.latencySamples() + sampleRate * 0.1);
            case effStartProcess:      return 0;
            case effStopProcess:       return 0;
            default:                   return 0;
        }
    }

    void formatParam (int index, char* text) const
    {
        char buf[32];
        const float v = params[index];
        switch (kParamKind[index])
        {
            case kPauseSw:    std::strcpy (buf, isOn (v) ? "Pause" : "Play"); break;
            case kSpeedPct:   std::snprintf (buf, sizeof (buf), "%+.2f", noNegZero (speedPct (v), 0.01)); break;
            case kKnob:       std::snprintf (buf, sizeof (buf), "%.1f", v * 10.0); break;
            case kOffsetMs:   std::snprintf (buf, sizeof (buf), "%+.1f", noNegZero (offsetMs (v), 0.1)); break;
            case kBalanceSel:
            {
                const int pct = (int) std::floor (std::fabs (v - 0.5) * 200.0 + 0.5);
                if (pct == 0)      std::strcpy (buf, "A = B");
                else if (v < 0.5f) std::snprintf (buf, sizeof (buf), "A %d", pct);
                else               std::snprintf (buf, sizeof (buf), "B %d", pct);
                break;
            }
            case kPolaritySw: std::strcpy (buf, isOn (v) ? "Invert" : "Normal"); break;
            case kTrigger:    std::strcpy (buf, isOn (v) ? "Release" : "-"); break;
            case kEndSel:
            {
                static const char* const names[3] = { "Hold", "Loop", "Bounce" };
                std::strcpy (buf, names[endIndex (v)]);
                break;
            }
            case kSwitch:     std::strcpy (buf, isOn (v) ? "On" : "Off"); break;
            case kBypassSw:   std::strcpy (buf, isOn (v) ? "Bypass" : "In"); break;
            case kDb12:       std::snprintf (buf, sizeof (buf), "%+.1f", noNegZero ((v * 2.0 - 1.0) * kInputRangeDb, 0.1)); break;
            case kDb24:       std::snprintf (buf, sizeof (buf), "%+.1f", noNegZero ((v * 2.0 - 1.0) * kOutputRangeDb, 0.1)); break;
            default:          buf[0] = 0; break;
        }
        copyString (text, buf, kVstMaxParamStrLen);
    }

    void setParameter (VstInt32 index, float value)
    {
        if (index < 0 || index >= kNumParams) return;
        if (! (value == value)) return;   // NaN guard
        if (value < 0.0f) value = 0.0f;
        if (value > 1.0f) value = 1.0f;
        params[index] = value;
        applyParam (index);
    }

    void applyParam (int index)
    {
        const double v = params[index];
        const bool on = isOn (params[index]);
        switch (index)
        {
            case kPauseA:    unit.setPlaying (0, ! on); break;
            case kPauseB:    unit.setPlaying (1, ! on); break;
            case kSpeedA:    unit.setSpeedPct (0, speedPct (v)); break;
            case kSpeedB:    unit.setSpeedPct (1, speedPct (v)); break;
            case kWowA:      unit.setWowFlutter (0, v); break;
            case kWowB:      unit.setWowFlutter (1, v); break;
            case kAgeA:      unit.setTapeAge (0, v); break;
            case kAgeB:      unit.setTapeAge (1, v); break;
            case kOffset:    unit.setOffsetMs (offsetMs (v)); break;
            case kDrift:     unit.setDrift (v); break;
            case kBalance:   unit.setBalance (v); break;
            case kPolarity:  unit.setPolarityInverted (on); break;
            case kRelease:
                if (on && ! releaseHeld) unit.release();       // rising edge
                releaseHeld = on;
                break;
            case kEnd:       unit.setEndMode (endIndex (params[index])); break;
            case kInput:     unit.setInputGainDb ((v * 2.0 - 1.0) * kInputRangeDb); break;
            case kOutput:    unit.setOutputGainDb ((v * 2.0 - 1.0) * kOutputRangeDb); break;
            default: break;
        }
    }

    void applyAllParams()
    {
        for (int i = 0; i < kNumParams; ++i)
            if (i != kRelease) applyParam (i);
    }

    void prepare()
    {
        unit.prepare (sampleRate);
        const VstInt32 lat = unit.latencySamples();
        if (lat != effect.initialDelay)
        {
            effect.initialDelay = lat;
            if (host) host (&effect, audioMasterIOChanged, 0, 0, 0, 0.0f);
        }
        std::memset (dry, 0, sizeof (dry));
        dryPos = 0;
        bypK = (float) (1.0 - std::exp (-1.0 / (0.003 * sampleRate)));   // about 10 ms to settle
        byp = isOn (params[kBypass]) ? 1.0f : 0.0f;
    }

    // The host's transport: re-cue when it starts (CUE ON PLAY), and tell the
    // panel whether audio is really running (spools turn only then)
    void readTransport()
    {
        bool playing = true;
        if (host)
        {
            const VstIntPtr r = host (&effect, audioMasterGetTime, 0, 0, 0, 0.0f);
            const VstTimeInfo* ti = (const VstTimeInfo*) r;
            if (ti) playing = (ti->flags & kVstTransportPlaying) != 0;
        }
        if (playing && ! wasPlaying && isOn (params[kCueOnPlay]))
            unit.release();
        wasPlaying = playing;
        running = playing ? 1.0f : 0.0f;
    }

    // BYPASS: fade one side's output to its (latency-delayed) dry input; fully
    // bypassed, that input bit for bit. Returns the fade at the end.
    float applyBypass (float* out, const float* dryIn, VstInt32 n, float start, float target) const
    {
        float b = start;
        for (VstInt32 i = 0; i < n; ++i)
        {
            b += (target - b) * bypK;
            if (std::fabs (target - b) < 1e-5f) b = target;
            if (b >= 1.0f) out[i] = dryIn[i];
            else           out[i] += (dryIn[i] - out[i]) * b;
        }
        return b;
    }

    void processReplacing (float** in, float** out, VstInt32 n)
    {
        if (n <= 0 || ! in || ! out) return;

#if TBVS_HAVE_SSE
        const unsigned int oldCsr = _mm_getcsr();
        _mm_setcsr (oldCsr | 0x8040);   // flush denormals to zero
#endif
        readTransport();
        ++blocks;
        const int lat = unit.latencySamples();

        // Inputs may alias the outputs (in-place): process in chunks through scratch
        VstInt32 done = 0;
        while (done < n)
        {
            const VstInt32 chunk = (n - done) < kScratch ? (n - done) : kScratch;
            std::memcpy (inBuf[0], in[0] + done, (size_t) chunk * sizeof (float));
            std::memcpy (inBuf[1], in[1] + done, (size_t) chunk * sizeof (float));
            const bool mono = in[0] == in[1]
                || std::memcmp (inBuf[0], inBuf[1], (size_t) chunk * sizeof (float)) == 0;
            if (mono)
            {
                unit.processMono (inBuf[0], out[0] + done, (int) chunk);
                if (out[1] != out[0])
                    std::memcpy (out[1] + done, out[0] + done, (size_t) chunk * sizeof (float));
            }
            else
                unit.process (inBuf[0], inBuf[1], out[0] + done, out[1] + done, (int) chunk);

            // the dry input, delayed by the latency so BYPASS lines up
            for (VstInt32 i = 0; i < chunk; ++i)
            {
                for (int c = 0; c < kNumChannels; ++c)
                {
                    dry[c][dryPos] = inBuf[c][i];
                    dryOut[c][i] = dry[c][(dryPos - lat) & kDryMask];
                }
                dryPos = (dryPos + 1) & kDryMask;
            }

            const float target = isOn (params[kBypass]) ? 1.0f : 0.0f;
            if (target != byp || byp != 0.0f)
            {
                const float start = byp;
                byp = applyBypass (out[0] + done, dryOut[0], chunk, start, target);
                if (out[1] != out[0]) applyBypass (out[1] + done, dryOut[1], chunk, start, target);
            }
            done += chunk;
        }

#if TBVS_HAVE_SSE
        _mm_setcsr (oldCsr);
#endif
    }

    //==========================================================================
    enum { kScratch = 512, kDrySize = 16384, kDryMask = kDrySize - 1 };   // 30 ms up to 384 kHz

    AEffect effect;
    audioMasterCallback host;
    double sampleRate;
    float params[kNumParams];
    char programName[kVstMaxProgNameLen + 1];
    TapePhase unit;
    void* editor;
    ERect editRect;
    PresetStore presets;
    float scratch[kNumChannels][kScratch];   // processAccumulate's outputs
    float inBuf[kNumChannels][kScratch];     // processReplacing's inputs (in-place safe)
    float dryOut[kNumChannels][kScratch];
    float dry[kNumChannels][kDrySize];
    float byp, bypK;                         // BYPASS crossfade (1 = dry)
    int dryPos;
    bool wasPlaying;
    float running;
    bool releaseHeld;
    unsigned blocks;
};

} // namespace

//==============================================================================
VST_EXPORT AEffect* VSTPluginMain (audioMasterCallback host)
{
    if (! host)
        return 0;
    TapePhaseVST* plugin = new TapePhaseVST (host);
    return plugin->getAEffect();
}

#if defined(__APPLE__)
VST_EXPORT AEffect* main_macho (audioMasterCallback host)
{
    return VSTPluginMain (host);
}
#endif
