// editor_test.mm  (macOS only)
// Loads the built plugin, opens its panel in an offscreen window the way a host
// does, renders screenshots, drives the controls with synthetic mouse events,
// checks the spools turn while audio runs (and stop on PAUSE), checks host
// automation messages, and closes it again.
//
//   editor_test <plugin binary> <output dir for PNGs>

#import <Cocoa/Cocoa.h>

#include "../Source/VST2/vst2_abi.h"
#include "../Source/VST2/Params.h"
#include "../Source/VST2/Editor.h"
#include "../Source/VST2/PanelLayout.h"

#include <dlfcn.h>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <string>
#include <algorithm>
#include <vector>

using namespace tbtapephase;
using namespace tbtapephase::layout;

static int failures = 0;
static void check (bool ok, const char* what)
{
    std::printf ("  %s  %s\n", ok ? "ok  " : "FAIL", what);
    if (! ok) ++failures;
}

static int automateCalls = 0, beginCalls = 0, endCalls = 0;
static VstIntPtr VST_CALL hostCallback (AEffect*, VstInt32 opcode, VstInt32, VstIntPtr, void*, float)
{
    switch (opcode)
    {
        case audioMasterVersion:   return 2400;
        case audioMasterAutomate:  ++automateCalls; return 0;
        case audioMasterBeginEdit: ++beginCalls; return 1;
        case audioMasterEndEdit:   ++endCalls; return 1;
        default:                   return 0;
    }
}

typedef AEffect* (*EntryProc) (audioMasterCallback);

static VstIntPtr call (AEffect* e, VstInt32 op, VstInt32 idx = 0, VstIntPtr val = 0, void* ptr = 0, float opt = 0.0f)
{
    return e->dispatcher (e, op, idx, val, ptr, opt);
}

static NSBitmapImageRep* grab (NSView* v)
{
    const NSRect b = [v bounds];
    NSBitmapImageRep* rep = [v bitmapImageRepForCachingDisplayInRect: b];
    [v cacheDisplayInRect: b toBitmapImageRep: rep];
    return rep;
}

static NSData* renderPNG (NSView* v, const std::string& path)
{
    NSBitmapImageRep* rep = grab (v);
    NSData* png = [rep representationUsingType: NSPNGFileType properties: [NSDictionary dictionary]];
    [png writeToFile: [NSString stringWithUTF8String: path.c_str()] atomically: YES];
    std::printf ("  wrote %s (%lu bytes)\n", path.c_str(), (unsigned long) [png length]);
    return png;
}

// Pixels that differ between two grabs inside a panel rectangle (y down)
static int regionDiff (NSBitmapImageRep* a, NSBitmapImageRep* b, NSRect r, NSView* v)
{
    const double sx = (double) [a pixelsWide] / [v bounds].size.width;
    const double sy = (double) [a pixelsHigh] / [v bounds].size.height;
    int n = 0;
    for (int y = (int) (r.origin.y * sy); y < (int) (NSMaxY (r) * sy); y += 2)
        for (int x = (int) (r.origin.x * sx); x < (int) (NSMaxX (r) * sx); x += 2)
        {
            NSColor* ca = [a colorAtX: x y: y];
            NSColor* cb = [b colorAtX: x y: y];
            if (! [ca isEqual: cb]) ++n;
        }
    return n;
}

// Send a mouse event at a point in the panel's (flipped) coordinates.
static void mouse (NSWindow* w, NSView* v, NSEventType type, NSPoint panelPt, int clicks = 1)
{
    const NSPoint wp = [v convertPoint: panelPt toView: nil];
    NSEvent* e = [NSEvent mouseEventWithType: type location: wp modifierFlags: 0 timestamp: 0
                                windowNumber: [w windowNumber] context: nil eventNumber: 0
                                  clickCount: clicks pressure: 1.0f];
    if (type == NSLeftMouseDown) [v mouseDown: e];
    else if (type == NSLeftMouseDragged) [v mouseDragged: e];
    else [v mouseUp: e];
}

static void click (NSWindow* w, NSView* v, NSPoint p)
{
    mouse (w, v, NSLeftMouseDown, p);
    mouse (w, v, NSLeftMouseUp, p);
}

static void pump (double secs)
{
    [[NSRunLoop currentRunLoop] runUntilDate: [NSDate dateWithTimeIntervalSinceNow: secs]];
}

// Play audio through the plugin while the panel's timer runs, like a host playing
static void playFor (AEffect* e, double secs, double freq = 220.0)
{
    static std::vector<float> a (512), b (512), oa (512), ob (512);
    static double ph = 0.0;
    const int steps = (int) (secs / 0.02);
    for (int s = 0; s < steps; ++s)
    {
        for (int i = 0; i < 512; ++i)
        {
            ph += freq / 44100.0;
            a[i] = b[i] = (float) (0.4 * std::sin (6.283185307 * ph) + 0.15 * std::sin (6.283185307 * ph * 3.01));
        }
        float* in[2] = { &a[0], &b[0] };
        float* out[2] = { &oa[0], &ob[0] };
        e->processReplacing (e, in, out, 512);
        pump (0.02);
    }
}

static int findCtl (int param, int type, float value = -1.0f)
{
    for (int i = 0; i < kNumCtls; ++i)
        if (kCtls[i].param == param && kCtls[i].type == type && (value < 0.0f || kCtls[i].value == value)) return i;
    return -1;
}

static NSPoint at (int ctl) { return NSMakePoint (kCtls[ctl].cx, kCtls[ctl].cy); }

int main (int argc, char** argv)
{
    if (argc < 3) { std::printf ("usage: %s <plugin binary> <png dir>\n", argv[0]); return 2; }
    setvbuf (stdout, 0, _IONBF, 0);   // unbuffered, so a crash still shows how far it got
    NSAutoreleasePool* pool = [[NSAutoreleasePool alloc] init];
    [NSApplication sharedApplication];
    const std::string dir = argv[2];

    // Keep the test's presets away from any real ones
    const std::string presetFile = dir + "/test_presets/Presets.txt";
    setenv ("TBTAPEPHASE_PRESET_FILE", presetFile.c_str(), 1);
    std::remove (presetFile.c_str());

    void* lib = dlopen (argv[1], RTLD_NOW | RTLD_LOCAL);
    if (! lib) { std::printf ("dlopen failed: %s\n", dlerror()); return 1; }
    EntryProc entry = (EntryProc) dlsym (lib, "VSTPluginMain");
    if (! entry) { std::printf ("no entry point\n"); return 1; }
    AEffect* e = entry (hostCallback);
    call (e, effOpen);
    call (e, effSetSampleRate, 0, 0, 0, 44100.0f);
    call (e, effMainsChanged, 0, 1);

    std::printf ("Editor\n");
    check ((e->flags & effFlagsHasEditor) != 0, "plugin reports a custom editor");
    ERect* r = 0;
    call (e, effEditGetRect, 0, 0, &r);
    check (r && r->right - r->left == kEditorWidth && r->bottom - r->top == kEditorHeight,
           "editor size as declared");

    NSWindow* win = [[NSWindow alloc] initWithContentRect: NSMakeRect (0, 0, kEditorWidth, kEditorHeight)
                                                styleMask: NSBorderlessWindowMask
                                                  backing: NSBackingStoreBuffered defer: NO];
    NSView* parent = [win contentView];
    check (call (e, effEditOpen, 0, 0, parent) == 1, "effEditOpen succeeds");
    check ([[parent subviews] count] == 1, "panel view added to the host's view");
    NSView* panel = [[parent subviews] count] ? [[parent subviews] objectAtIndex: 0] : nil;
    if (! panel) return 1;
    check (NSEqualSizes ([panel frame].size, NSMakeSize (kEditorWidth, kEditorHeight)), "panel has the declared size");

    NSData* pngDefault = renderPNG (panel, dir + "/panel_default.png");
    check ([pngDefault length] > 20000, "panel renders");

    std::printf ("\nKnobs\n");
    {
        const int iOff = findCtl (kOffset, kCtlKnob);
        e->setParameter (e, kOffset, 0.5f);
        automateCalls = beginCalls = endCalls = 0;
        const NSPoint p = at (iOff);
        mouse (win, panel, NSLeftMouseDown,    p);
        mouse (win, panel, NSLeftMouseDragged, NSMakePoint (p.x, p.y + 25));
        mouse (win, panel, NSLeftMouseDragged, NSMakePoint (p.x, p.y + 50));
        mouse (win, panel, NSLeftMouseUp,      NSMakePoint (p.x, p.y + 50));
        const float g1 = e->getParameter (e, kOffset);
        std::printf ("  OFFSET 0.50 -> %.2f\n", g1);
        check (std::fabs (g1 - 0.25f) < 0.02f, "dragging a knob down turns it down");
        check (automateCalls > 0 && beginCalls == 1 && endCalls == 1, "host gets begin / automate / end");
        mouse (win, panel, NSLeftMouseDown, p, 2);
        mouse (win, panel, NSLeftMouseUp,   p, 2);
        check (std::fabs (e->getParameter (e, kOffset) - kDefaults[kOffset]) < 1e-6f, "double-click resets a knob");

        // Every knob answers where it is drawn, on its own
        std::vector<int> knobs;
        for (int i = 0; i < kNumCtls; ++i) if (kCtls[i].type == kCtlKnob || kCtls[i].type == kCtlSmallKnob) knobs.push_back (i);
        bool all = true;
        for (size_t k = 0; k < knobs.size(); ++k)
        {
            for (size_t j = 0; j < knobs.size(); ++j) e->setParameter (e, kCtls[knobs[j]].param, 0.5f);
            const NSPoint q = at (knobs[k]);
            mouse (win, panel, NSLeftMouseDown,    q);
            mouse (win, panel, NSLeftMouseDragged, NSMakePoint (q.x, q.y - 20));
            mouse (win, panel, NSLeftMouseUp,      NSMakePoint (q.x, q.y - 20));
            bool others = true;
            for (size_t j = 0; j < knobs.size(); ++j)
                if (j != k && e->getParameter (e, kCtls[knobs[j]].param) != 0.5f) others = false;
            if (! (e->getParameter (e, kCtls[knobs[k]].param) > 0.55f) || ! others)
            { all = false; std::printf ("  knob %s did not turn alone\n", kParamNames[kCtls[knobs[k]].param]); }
        }
        for (size_t j = 0; j < knobs.size(); ++j) e->setParameter (e, kCtls[knobs[j]].param, kDefaults[kCtls[knobs[j]].param]);
        std::printf ("  %d knobs\n", (int) knobs.size());
        check (all && knobs.size() == 11, "all eleven knobs turn, each on its own");
    }

    std::printf ("\nKeys\n");
    {
        // PAUSE toggles, PLAY lets go
        const int pauseB = findCtl (kPauseB, kCtlPause), playB = findCtl (kPauseB, kCtlPlay);
        click (win, panel, at (pauseB));
        check (isOn (e->getParameter (e, kPauseB)), "deck B PAUSE goes in");
        check (! isOn (e->getParameter (e, kPauseA)), "deck A keeps playing");
        pump (0.1);
        renderPNG (panel, dir + "/panel_deck_b_paused.png");
        click (win, panel, at (playB));
        check (! isOn (e->getParameter (e, kPauseB)), "deck B PLAY lets go of PAUSE");
        const int pauseA = findCtl (kPauseA, kCtlPause);
        click (win, panel, at (pauseA));
        click (win, panel, at (pauseA));
        check (! isOn (e->getParameter (e, kPauseA)), "PAUSE pressed twice: playing again");

        // RELEASE is momentary: in while held, out when let go
        const int rel = findCtl (kRelease, kCtlRelease);
        beginCalls = endCalls = 0;
        mouse (win, panel, NSLeftMouseDown, at (rel));
        check (isOn (e->getParameter (e, kRelease)), "RELEASE held: in");
        pump (0.05);
        renderPNG (panel, dir + "/panel_release_held.png");
        mouse (win, panel, NSLeftMouseUp, at (rel));
        check (! isOn (e->getParameter (e, kRelease)) && beginCalls == 1 && endCalls == 1, "RELEASE let go: out, one gesture for the host");

        // AT END keys
        click (win, panel, at (findCtl (kEnd, kCtlSelect, 0.0f)));
        const int m0 = endIndex (e->getParameter (e, kEnd));
        click (win, panel, at (findCtl (kEnd, kCtlSelect, 0.5f)));
        const int m1 = endIndex (e->getParameter (e, kEnd));
        click (win, panel, at (findCtl (kEnd, kCtlSelect, 1.0f)));
        const int m2 = endIndex (e->getParameter (e, kEnd));
        check (m0 == kEndHold && m1 == kEndLoop && m2 == kEndBounce, "AT END: HOLD, LOOP, BOUNCE keys");

        // POLARITY
        click (win, panel, at (findCtl (kPolarity, kCtlSelect, 1.0f)));
        check (isOn (e->getParameter (e, kPolarity)), "POLARITY INVERT");
        pump (0.05);
        renderPNG (panel, dir + "/panel_inverted.png");
        click (win, panel, at (findCtl (kPolarity, kCtlSelect, 0.0f)));
        check (! isOn (e->getParameter (e, kPolarity)), "POLARITY NORMAL");

        // CUE ON PLAY
        const int cue = findCtl (kCueOnPlay, kCtlToggle);
        click (win, panel, at (cue));
        check (! isOn (e->getParameter (e, kCueOnPlay)), "CUE ON PLAY off");
        click (win, panel, at (cue));
        check (isOn (e->getParameter (e, kCueOnPlay)), "and on again");
    }

    // BYPASS: this plugin only. Fades to the dry input (delayed by the latency), then passes it bit for bit.
    {
        const int byp = findCtl (kBypass, kCtlToggle);
        click (win, panel, at (byp));
        check (isOn (e->getParameter (e, kBypass)), "BYPASS key latches in");
        const int n = 22050, L = e->initialDelay;
        std::vector<float> a (n), b (n), oa (n), ob (n);
        for (int i = 0; i < n; ++i) { a[i] = (float) (0.3 * std::sin (0.031 * i)); b[i] = (float) (0.2 * std::sin (0.017 * i)); }
        float* in[2] = { &a[0], &b[0] };
        float* out[2] = { &oa[0], &ob[0] };
        e->processReplacing (e, in, out, n);
        bool exact = true;
        for (int i = n / 2; i < n; ++i) if (oa[i] != a[i - L] || ob[i] != b[i - L]) exact = false;
        check (exact, "bypassed: the input comes out bit for bit, delayed by the latency");
        pump (0.1);
        renderPNG (panel, dir + "/panel_bypassed.png");
        click (win, panel, at (byp));
        check (! isOn (e->getParameter (e, kBypass)), "and out again");
    }

    std::printf ("\nSpools\n");
    {
        const NSRect doorA = NSMakeRect (kDeckX[0] + kDoorX + 20, kDoorY + 30, kDoorW - 40, kDoorH - 60);
        const NSRect doorB = NSMakeRect (kDeckX[1] + kDoorX + 20, kDoorY + 30, kDoorW - 40, kDoorH - 60);
        // stopped: nothing processed lately, nothing turns
        pump (0.5);
        NSBitmapImageRep* s0 = [grab (panel) retain];
        pump (0.4);
        NSBitmapImageRep* s1 = [grab (panel) retain];
        const int still = regionDiff (s0, s1, doorA, panel);
        std::printf ("  no audio: %d pixels changed in deck A's door\n", still);
        check (still == 0, "no audio running: the spools stand still");
        // playing: both turn
        playFor (e, 0.2);
        NSBitmapImageRep* p0 = [grab (panel) retain];
        playFor (e, 0.4);
        NSBitmapImageRep* p1 = [grab (panel) retain];
        const int movA = regionDiff (p0, p1, doorA, panel), movB = regionDiff (p0, p1, doorB, panel);
        std::printf ("  playing: %d / %d pixels changed in the doors\n", movA, movB);
        check (movA > 30 && movB > 30, "audio running: both decks' spools turn");
        renderPNG (panel, dir + "/panel_playing.png");
        // deck B paused: A turns, B stands still
        e->setParameter (e, kPauseB, 1.0f);
        playFor (e, 0.2);
        NSBitmapImageRep* q0 = [grab (panel) retain];
        playFor (e, 0.4);
        NSBitmapImageRep* q1 = [grab (panel) retain];
        const int qa = regionDiff (q0, q1, doorA, panel), qb = regionDiff (q0, q1, doorB, panel);
        std::printf ("  deck B paused: %d / %d pixels changed\n", qa, qb);
        check (qa > 30 && qb == 0, "PAUSE on deck B: its spools stop, deck A's keep turning");
        e->setParameter (e, kPauseB, 0.0f);
        [s0 release]; [s1 release]; [p0 release]; [p1 release]; [q0 release]; [q1 release];
    }

    std::printf ("\nPresets\n");
    #define SLOT(k) NSMakePoint (slotCx (k), slotCy())
    const NSPoint savePt = NSMakePoint (kSaveX + kSaveW * 0.5, kSaveY + kSaveH * 0.5);
    const NSPoint readPt = NSMakePoint (kReadX + kReadW * 0.5, kReadY + kReadH * 0.5);
    e->setParameter (e, kDrift, 0.3f);
    e->setParameter (e, kPolarity, 1.0f);
    pump (0.1);
    click (win, panel, savePt);
    click (win, panel, SLOT (2));
    FILE* pf = std::fopen (presetFile.c_str(), "r");
    check (pf != 0, "SAVE then a slot writes the preset file");
    if (pf) std::fclose (pf);

    NSTextField* field = nil;
    for (NSView* sv in [panel subviews])
        if ([sv isKindOfClass: [NSTextField class]]) field = (NSTextField*) sv;
    check (field != nil, "saving opens a box to name the preset");
    renderPNG (panel, dir + "/panel_naming.png");
    if (field)
    {
        [field setStringValue: @"Itchycoo jet, negative"];
        [field sendAction: [field action] to: [field target]];       // Return
        pump (0.2);
    }
    bool named = false;
    pf = std::fopen (presetFile.c_str(), "r");
    if (pf)
    {
        char ln[256];
        while (std::fgets (ln, sizeof (ln), pf)) if (std::strstr (ln, "name 3: Itchycoo jet, negative")) named = true;
        std::fclose (pf);
    }
    check (named, "Return saves the name with the preset");
    bool gone = true;
    for (NSView* sv in [panel subviews]) if ([sv isKindOfClass: [NSTextField class]]) gone = false;
    check (gone, "and the name box goes away");
    renderPNG (panel, dir + "/panel_preset_saved.png");

    e->setParameter (e, kDrift, 0.9f);
    e->setParameter (e, kPolarity, 0.0f);
    e->setParameter (e, kBypass, 1.0f);
    e->setParameter (e, kPauseB, 1.0f);
    pump (0.1);
    automateCalls = 0;
    click (win, panel, SLOT (2));
    check (std::fabs (e->getParameter (e, kDrift) - 0.3f) < 1e-5f
           && isOn (e->getParameter (e, kPolarity)), "clicking the slot recalls the saved settings");
    check (isOn (e->getParameter (e, kBypass)) && isOn (e->getParameter (e, kPauseB)),
           "recalling a preset leaves BYPASS and the deck keys alone");
    e->setParameter (e, kBypass, 0.0f);
    e->setParameter (e, kPauseB, 0.0f);
    check (automateCalls >= kNumParams - 4, "recall tells the host about every preset parameter");
    renderPNG (panel, dir + "/panel_preset_loaded.png");

    // Clicking the readout while the preset is in use renames it; Esc keeps the old name
    click (win, panel, readPt);
    field = nil;
    for (NSView* sv in [panel subviews]) if ([sv isKindOfClass: [NSTextField class]]) field = (NSTextField*) sv;
    check (field != nil && [[field stringValue] isEqualToString: @"Itchycoo jet, negative"], "clicking the readout opens the name to edit");
    if (field)
    {
        [field setStringValue: @"Something else"];
        [(id) panel control: field textView: nil doCommandBySelector: @selector (cancelOperation:)];   // Esc
        pump (0.2);
    }
    named = false;
    pf = std::fopen (presetFile.c_str(), "r");
    if (pf)
    {
        char ln[256];
        while (std::fgets (ln, sizeof (ln), pf)) if (std::strstr (ln, "name 3: Itchycoo jet, negative")) named = true;
        std::fclose (pf);
    }
    check (named, "Esc keeps the old name");

    // A long name fits the readout
    click (win, panel, savePt);
    click (win, panel, SLOT (4));
    field = nil;
    for (NSView* sv in [panel subviews]) if ([sv isKindOfClass: [NSTextField class]]) field = (NSTextField*) sv;
    if (field)
    {
        [field setStringValue: @"Forty characters of name, all of them!!"];
        [field sendAction: [field action] to: [field target]];
        pump (0.2);
    }
    renderPNG (panel, dir + "/panel_long_name.png");

    const float before = e->getParameter (e, kDrift);
    click (win, panel, SLOT (5));                   // empty slot 6
    check (e->getParameter (e, kDrift) == before, "an empty slot changes nothing");
    e->setParameter (e, kPolarity, 0.0f);
    e->setParameter (e, kDrift, kDefaults[kDrift]);

    std::printf ("\nHost automation shows on the panel\n");
    NSData* pngBefore = renderPNG (panel, dir + "/panel_before_host.png");
    e->setParameter (e, kSpeedA, 0.9f);
    e->setParameter (e, kEnd, 0.0f);
    pump (0.3);
    NSData* pngAfter = renderPNG (panel, dir + "/panel_changed.png");
    check (! [pngAfter isEqualToData: pngBefore], "panel redraws after host changes");
    e->setParameter (e, kSpeedA, kDefaults[kSpeedA]);
    e->setParameter (e, kEnd, kDefaults[kEnd]);

    std::printf ("\nShowcase\n");
    {
        // the default sweep, a few seconds in: meter needle off centre, spools part-wound
        for (int i = 0; i < kNumParams; ++i) if (i != kRelease) e->setParameter (e, i, kDefaults[i]);
        e->setParameter (e, kRelease, 1.0f);
        e->setParameter (e, kRelease, 0.0f);
        playFor (e, 3.0);
        renderPNG (panel, dir + "/panel_showcase.png");
    }

    std::printf ("\nClose\n");
    call (e, effEditClose);
    check ([[parent subviews] count] == 0, "effEditClose removes the panel");
    check (call (e, effEditOpen, 0, 0, parent) == 1 && [[parent subviews] count] == 1, "reopens");
    call (e, effEditClose);
    call (e, effMainsChanged, 0, 0);
    call (e, effClose);
    [win release];
    [pool release];      // drain before unloading the plugin's code
    dlclose (lib);

    std::printf ("\n%s (%d failure%s)\n", failures ? "FAILED" : "ALL EDITOR CHECKS PASSED", failures, failures == 1 ? "" : "s");
    return failures ? 1 : 0;
}
