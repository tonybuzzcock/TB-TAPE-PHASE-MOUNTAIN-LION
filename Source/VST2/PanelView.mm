// PanelView.mm
// The custom panel for TB Tape Phase: two cassette decks side by side, an
// original drawing in the TB house style (silver faceplate, black lettering,
// grey knurled knobs with a red line, keys that light up when engaged).
//
// Each deck: a smoked cassette door with the cassette behind it, whose hubs
// turn and whose tape packs wind from one spool to the other while the deck
// plays (they stop on PAUSE, and when the host's transport is stopped); a
// three-digit tape counter; a level meter; PLAY and PAUSE keys; SPEED,
// WOW & FLUTTER and TAPE AGE. Between the decks: a centre-zero meter showing
// how far deck B is behind (or ahead of) deck A, the RELEASE key, OFFSET,
// BALANCE and DRIFT, and deck B's POLARITY. Along the bottom: the TB
// electronic logo, AT END (HOLD / LOOP / BOUNCE), CUE ON PLAY, INPUT, OUTPUT,
// BYPASS (this plugin only, never the host), the presets and the readout.
//
// Cocoa, manual retain/release, and only APIs that exist in Mac OS X 10.8.5.
// Everything is drawn in code; no image files.

#import <Cocoa/Cocoa.h>

#include "Editor.h"
#include "Params.h"
#include "PanelLayout.h"
#include "Presets.h"
#include "TBLogo.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>

using namespace tbtapephase;
using namespace tbtapephase::layout;

namespace
{

// Pointer angle (radians, 0 = up, clockwise positive) for a 0..1 value over 300 degrees.
inline CGFloat valueAngle (CGFloat v) { return (CGFloat) ((-150.0 + 300.0 * v) * M_PI / 180.0); }

// Point at angle a (0 = up, clockwise) and radius r around (cx, cy) in flipped coordinates.
inline NSPoint polar (CGFloat cx, CGFloat cy, CGFloat r, CGFloat a)
{
    return NSMakePoint (cx + r * std::sin (a), cy - r * std::cos (a));
}

NSColor* rgb (int r, int g, int b) { return [NSColor colorWithCalibratedRed: r / 255.0 green: g / 255.0 blue: b / 255.0 alpha: 1.0]; }
NSColor* rgba (int r, int g, int b, CGFloat a) { return [NSColor colorWithCalibratedRed: r / 255.0 green: g / 255.0 blue: b / 255.0 alpha: a]; }
NSColor* ink() { return rgb (16, 16, 18); }
NSColor* litLime()  { return rgb (140, 238, 60); }
NSColor* litAmber() { return rgb (255, 168, 30); }
NSColor* litRed()   { return rgb (255, 46, 30); }

NSFont* boldFont (CGFloat size)
{
    NSFont* f = [NSFont fontWithName: @"Helvetica-Bold" size: size];
    return f ? f : [NSFont boldSystemFontOfSize: size];
}

NSFont* handFont (CGFloat size)
{
    NSFont* f = [NSFont fontWithName: @"MarkerFelt-Thin" size: size];
    if (! f) f = [NSFont fontWithName: @"Helvetica-Oblique" size: size];
    return f ? f : [NSFont systemFontOfSize: size];
}

NSDictionary* textAttrs (NSFont* font, NSColor* color, CGFloat kern)
{
    return [NSDictionary dictionaryWithObjectsAndKeys:
              font, NSFontAttributeName, color, NSForegroundColorAttributeName,
              [NSNumber numberWithDouble: kern], NSKernAttributeName, nil];
}

NSSize textSize (const char* s, NSFont* font, CGFloat kern = 0.0)
{
    return [[NSString stringWithUTF8String: s] sizeWithAttributes: textAttrs (font, ink(), kern)];
}

void drawText (const char* s, NSFont* font, NSColor* color, CGFloat cx, CGFloat cy, CGFloat kern = 0.0)
{
    NSString* str = [NSString stringWithUTF8String: s];
    if (! str) return;
    NSDictionary* attrs = textAttrs (font, color, kern);
    const NSSize sz = [str sizeWithAttributes: attrs];
    [str drawAtPoint: NSMakePoint (cx - (sz.width - kern) * 0.5, cy - sz.height * 0.5) withAttributes: attrs];
}

void drawTextLeft (const char* s, NSFont* font, NSColor* color, CGFloat x, CGFloat cy, CGFloat kern = 0.0)
{
    NSString* str = [NSString stringWithUTF8String: s];
    if (! str) return;
    NSDictionary* attrs = textAttrs (font, color, kern);
    const NSSize sz = [str sizeWithAttributes: attrs];
    [str drawAtPoint: NSMakePoint (x, cy - sz.height * 0.5) withAttributes: attrs];
}

// Bold text shrunk (down to minSize) until it fits maxW, centred
void drawTextFit (const char* s, CGFloat size, CGFloat minSize, NSColor* color, CGFloat cx, CGFloat cy, CGFloat maxW)
{
    CGFloat sz = size;
    while (sz > minSize && textSize (s, boldFont (sz)).width > maxW) sz -= 0.5;
    drawText (s, boldFont (sz), color, cx, cy);
}

void line (CGFloat x0, CGFloat y0, CGFloat x1, CGFloat y1, CGFloat w)
{
    NSBezierPath* p = [NSBezierPath bezierPath];
    [p moveToPoint: NSMakePoint (x0, y0)];
    [p lineToPoint: NSMakePoint (x1, y1)];
    [p setLineWidth: w];
    [p stroke];
}

void fillCircle (CGFloat cx, CGFloat cy, CGFloat r)
{
    [[NSBezierPath bezierPathWithOvalInRect: NSMakeRect (cx - r, cy - r, 2 * r, 2 * r)] fill];
}

// Tick marks round a knob: n ticks over 300 degrees
void drawTicks (CGFloat cx, CGFloat cy, CGFloat r, int n)
{
    [ink() set];
    for (int k = 0; k < n; ++k)
    {
        const CGFloat a = (CGFloat) ((-150.0 + 300.0 * k / (n - 1)) * M_PI / 180.0);
        NSBezierPath* t = [NSBezierPath bezierPath];
        [t moveToPoint: polar (cx, cy, r + 4.0, a)];
        [t lineToPoint: polar (cx, cy, r + (k % 5 == 0 ? 10.0 : 7.5), a)];
        [t setLineWidth: k % 5 == 0 ? 1.6 : 1.1];
        [t stroke];
    }
}

// 0..10 round a knob
void drawNumbers (CGFloat cx, CGFloat cy, CGFloat r)
{
    NSFont* f = boldFont (8.5);
    for (int k = 0; k <= 10; ++k)
    {
        const CGFloat a = (CGFloat) ((-150.0 + 30.0 * k) * M_PI / 180.0);
        const NSPoint p = polar (cx, cy, r + 17.5, a);
        char s[4];
        std::snprintf (s, sizeof (s), "%d", k);
        drawText (s, f, ink(), p.x, p.y);
    }
}

// Labels at the ends of the scale and (optionally) at the top
void drawEnds (CGFloat cx, CGFloat cy, CGFloat r, const char* left, const char* right, const char* top)
{
    NSFont* f = boldFont (9.0);
    const NSPoint pl = polar (cx, cy, r + 19.0, (CGFloat) (-150.0 * M_PI / 180.0));
    const NSPoint pr = polar (cx, cy, r + 19.0, (CGFloat) (150.0 * M_PI / 180.0));
    drawText (left, f, ink(), pl.x - 8.0, pl.y + 4.0);
    drawText (right, f, ink(), pr.x + 8.0, pr.y + 4.0);
    if (top) drawText (top, f, ink(), cx, cy - r - 17.0);
}

NSRect ctlRect (const Ctl& c)
{
    return NSMakeRect (c.cx - c.w * 0.5, c.cy - c.h * 0.5, c.w, c.h);
}

const double kVuZeroDbfs = -10.0;        // 0 VU on the decks' meters, peak dBFS

// VU scale position (-45 .. +45 degrees) for a level in dB re 0 VU
CGFloat vuAngle (double dbVu)
{
    dbVu = std::max (-22.0, std::min (4.0, dbVu));
    const double lo = std::pow (10.0, -20.0 / 20.0), hi = std::pow (10.0, 3.0 / 20.0);
    const double v = (std::pow (10.0, dbVu / 20.0) - lo) / (hi - lo);
    return (CGFloat) ((-45.0 + 90.0 * v) * M_PI / 180.0);
}

// Centre-zero offset meter: square-root scale so the region round zero opens up
CGFloat offsetAngle (double ms)
{
    const double a = std::min (1.0, std::sqrt (std::fabs (ms) / 20.0));
    return (CGFloat) ((ms < 0.0 ? -a : a) * 50.0 * M_PI / 180.0);
}

const CGFloat kOffPivotY = kMeterY + kMeterH + 40.0;     // the offset meter's pivot, under its face
const CGFloat kOffArcR = 118.0;

} // namespace

//==============================================================================
@interface TBTapePhasePanelView : NSView <NSTextFieldDelegate>
{
    EditorHost* host;
    float shown[kNumParams];
    float meter[kNumMeters];
    NSTimer* timer;
    int dragCtl;
    CGFloat dragStartY, dragStartValue;
    int readoutParam;
    bool saveMode;
    int activePreset;
    bool presetUsed[kNumPresetSlots];
    char status[96];
    NSImage* backdrop;    // faceplate and fixed lettering, made once
    NSTextField* nameField;   // naming a preset, over the readout
    NSTextField* retiredField;// a finished one, taken away once its own event is over
    int namingSlot;

    // animation
    double lastTime;
    double reelAngle[2][2];   // deck, spool (0 supply / left, 1 take-up / right)
    double tapePos[2];        // 0 .. 1 along a side
    double vuShown[2];
    double offShown;
    double lastBlocksTime;
    float lastBlocks;
    float lastCues;
    double flashUntil;
}
- (id) initWithFrame: (NSRect) frame host: (EditorHost*) h;
- (void) shutdown;
- (void) finishNaming: (BOOL) keep;
- (double) packRadius: (int) k spool: (int) s;
- (bool) deckTurning: (int) k now: (double) now;
@end

@implementation TBTapePhasePanelView

- (id) initWithFrame: (NSRect) frame host: (EditorHost*) h
{
    self = [super initWithFrame: frame];
    if (self)
    {
        host = h;
        for (int i = 0; i < kNumParams; ++i) shown[i] = host->getParam (i);
        for (int i = 0; i < kNumMeters; ++i) meter[i] = host->getMeter (i);
        dragCtl = -1;
        readoutParam = -1;
        saveMode = false;
        activePreset = -1;
        status[0] = 0;
        backdrop = nil;
        nameField = nil;
        retiredField = nil;
        namingSlot = -1;
        lastTime = [NSDate timeIntervalSinceReferenceDate];
        reelAngle[0][0] = 0.3; reelAngle[0][1] = 1.1; reelAngle[1][0] = 0.7; reelAngle[1][1] = 0.2;
        tapePos[0] = 0.18; tapePos[1] = 0.185;
        vuShown[0] = vuShown[1] = -40.0;
        offShown = meter[kMeterOffset];
        lastBlocks = meter[kMeterBlocks];
        lastBlocksTime = -10.0;
        lastCues = meter[kMeterCues];
        flashUntil = 0.0;
        host->refreshPresets();
        for (int k = 0; k < kNumPresetSlots; ++k) presetUsed[k] = host->presetExists (k);
        timer = [[NSTimer timerWithTimeInterval: 1.0 / 30.0 target: self selector: @selector (tick:)
                                       userInfo: nil repeats: YES] retain];
        [[NSRunLoop currentRunLoop] addTimer: timer forMode: NSDefaultRunLoopMode];
        [[NSRunLoop currentRunLoop] addTimer: timer forMode: NSEventTrackingRunLoopMode];
    }
    return self;
}

- (void) dropRetired
{
    if (! retiredField) return;
    [retiredField setDelegate: nil];
    [retiredField setTarget: nil];
    [retiredField removeFromSuperview];
    [retiredField release];
    retiredField = nil;
    if (! nameField && [self window]) [[self window] makeFirstResponder: self];
    [self setNeedsDisplay: YES];
}

- (void) shutdown
{
    [NSObject cancelPreviousPerformRequestsWithTarget: self];
    namingSlot = -1;
    [self dropRetired];
    if (nameField)
    {
        [nameField setDelegate: nil];
        [nameField setTarget: nil];
        [nameField removeFromSuperview];
        [nameField release];
        nameField = nil;
    }
    if (timer) { [timer invalidate]; [timer release]; timer = nil; }
    if (backdrop) { [backdrop release]; backdrop = nil; }
    host = 0;
}

- (void) dealloc
{
    [self shutdown];
    [super dealloc];
}

- (BOOL) isFlipped { return YES; }
- (BOOL) isOpaque { return YES; }
- (BOOL) acceptsFirstMouse: (NSEvent*) e { (void) e; return YES; }

//------------------------------------------------------------------------------
// Animation: spools, counters, needles; and host-side changes

- (bool) deckTurning: (int) k now: (double) now
{
    const bool paused = isOn (shown[k ? kPauseB : kPauseA]);
    const bool alive = now - lastBlocksTime < 0.35;          // the host is running the plugin
    return ! paused && alive && meter[kMeterRunning] >= 0.5f;
}

- (void) tick: (NSTimer*) t
{
    (void) t;
    if (! host) return;
    const double now = [NSDate timeIntervalSinceReferenceDate];
    double dt = now - lastTime;
    lastTime = now;
    if (dt < 0.0 || dt > 0.25) dt = 0.25;

    bool changed = false;
    for (int i = 0; i < kNumParams; ++i)
    {
        const float v = host->getParam (i);
        if (v != shown[i]) { shown[i] = v; changed = true; }
    }
    for (int i = 0; i < kNumMeters; ++i) meter[i] = host->getMeter (i);
    if (meter[kMeterBlocks] != lastBlocks) { lastBlocks = meter[kMeterBlocks]; lastBlocksTime = now; }
    if (meter[kMeterCues] != lastCues) { lastCues = meter[kMeterCues]; flashUntil = now + 0.25; changed = true; }

    // Spools: the tape moves at one speed, so the fuller spool turns slower
    for (int k = 0; k < 2; ++k)
    {
        if (! [self deckTurning: k now: now]) continue;
        const double speed = 1.0 + 0.01 * speedPct (shown[k ? kSpeedB : kSpeedA]);
        tapePos[k] += dt * speed / 1800.0;                   // a 30-minute side
        if (tapePos[k] >= 1.0) tapePos[k] -= 1.0;
        for (int s = 0; s < 2; ++s)
        {
            const double r = [self packRadius: k spool: s];
            reelAngle[k][s] -= dt * speed * 94.0 / r;        // anticlockwise, as a cassette plays
            if (reelAngle[k][s] < -2.0 * M_PI) reelAngle[k][s] += 2.0 * M_PI;
        }
    }
    // Needles
    const double a = 1.0 - std::exp (-dt / 0.12);
    for (int k = 0; k < 2; ++k)
    {
        const double lev = meter[k ? kMeterLevelB : kMeterLevelA];
        const double dbVu = 20.0 * std::log10 (lev + 1e-6) - kVuZeroDbfs;
        vuShown[k] += (dbVu - vuShown[k]) * a;
    }
    offShown += (meter[kMeterOffset] - offShown) * (1.0 - std::exp (-dt / 0.05));

    if (changed) { [self setNeedsDisplay: YES]; return; }
    for (int k = 0; k < 2; ++k)
    {
        const CGFloat x0 = (CGFloat) kDeckX[k];
        [self setNeedsDisplayInRect: NSMakeRect (x0 + kDoorX, kDoorY, kDoorW, kDoorH)];
        [self setNeedsDisplayInRect: NSMakeRect (x0 + kCounterX, kCounterY, kCounterW, kVuY + kVuH - kCounterY)];
    }
    [self setNeedsDisplayInRect: NSMakeRect (kMeterX, kMeterY, kMeterW, kMeterH)];
    [self setNeedsDisplayInRect: NSMakeRect (kCentreCx - kReleaseW * 0.5 - 20.0, kReleaseCy - kReleaseH * 0.5 - 20.0, kReleaseW + 40.0, kReleaseH + 40.0)];
    if (readoutParam < 0 && ! status[0] && ! nameField)
        [self setNeedsDisplayInRect: NSMakeRect (kReadX, kReadY, kReadW, kReadH)];
}

// Radius of a spool's tape pack (pixels): one fills as the other empties
- (double) packRadius: (int) k spool: (int) s
{
    const double hub = 13.5, full = 44.0;
    const double frac = s == 0 ? 1.0 - tapePos[k] : tapePos[k];
    return std::sqrt (hub * hub + frac * (full * full - hub * hub));
}

//------------------------------------------------------------------------------
// The fixed parts, drawn once

- (void) drawScrewAt: (NSPoint) c radius: (CGFloat) r
{
    NSBezierPath* head = [NSBezierPath bezierPathWithOvalInRect: NSMakeRect (c.x - r, c.y - r, 2 * r, 2 * r)];
    NSGradient* g = [[[NSGradient alloc] initWithStartingColor: rgb (226, 226, 228) endingColor: rgb (120, 120, 124)] autorelease];
    [g drawInBezierPath: head relativeCenterPosition: NSMakePoint (-0.35, 0.4)];
    [rgb (70, 70, 74) set];
    [head setLineWidth: 0.7];
    [head stroke];
    const CGFloat k = r * 0.6;
    [rgb (60, 60, 64) set];
    line (c.x - k, c.y - k * 0.3, c.x + k, c.y + k * 0.3, r * 0.28);
}

- (void) drawKnobScale: (const Ctl&) c
{
    const CGFloat r = (CGFloat) c.w;
    drawTicks (c.cx, c.cy, r, 11);
    switch (c.param)
    {
        case kSpeedA: case kSpeedB: drawEnds (c.cx, c.cy, r, "-1", "+1", "0"); break;
        case kOffset:               drawEnds (c.cx, c.cy, r, "-20", "+20", "0 ms"); break;
        case kBalance:              drawEnds (c.cx, c.cy, r, "A", "B", "A = B"); break;
        case kInput:                drawEnds (c.cx, c.cy, r, "-12", "+12", 0); break;
        case kOutput:               drawEnds (c.cx, c.cy, r, "-24", "+24", 0); break;
        default:                    drawNumbers (c.cx, c.cy, r); break;
    }
}

- (void) drawVuFace: (NSRect) r title: (const char*) title
{
    NSBezierPath* bezel = [NSBezierPath bezierPathWithRoundedRect: NSInsetRect (r, -3.0, -3.0) xRadius: 4.0 yRadius: 4.0];
    [rgb (40, 40, 44) set];
    [bezel fill];
    NSBezierPath* face = [NSBezierPath bezierPathWithRect: r];
    NSGradient* g = [[[NSGradient alloc] initWithStartingColor: rgb (250, 240, 204) endingColor: rgb (232, 216, 168)] autorelease];
    [g drawInBezierPath: face angle: 90.0];

    const CGFloat cx = NSMidX (r), py = NSMaxY (r) + 22.0, R = 74.0;
    // scale arc, the red part from 0 to +3
    const double marks[10] = { -20, -10, -7, -5, -3, -1, 0, 1, 2, 3 };
    for (int k = 0; k < 10; ++k)
    {
        const CGFloat a = vuAngle (marks[k]);
        [(marks[k] > 0 ? rgb (200, 24, 20) : ink()) set];
        line (polar (cx, py, R, a).x, polar (cx, py, R, a).y, polar (cx, py, R + 7.0, a).x, polar (cx, py, R + 7.0, a).y, 1.3);
    }
    // the arc itself as short segments
    for (int s = 0; s < 60; ++s)
    {
        const double d0 = -20.0 + 23.0 * s / 60.0, d1 = -20.0 + 23.0 * (s + 1) / 60.0;
        [(d0 >= 0.0 ? rgb (200, 24, 20) : ink()) set];
        const CGFloat a0 = vuAngle (d0), a1 = vuAngle (d1);
        line (polar (cx, py, R, a0).x, polar (cx, py, R, a0).y, polar (cx, py, R, a1).x, polar (cx, py, R, a1).y, d0 >= 0.0 ? 3.0 : 1.2);
    }
    NSFont* f = boldFont (7.0);
    const double nums[5] = { -20, -10, -5, 0, 3 };
    const char* const txt[5] = { "20", "10", "5", "0", "+3" };
    for (int k = 0; k < 5; ++k)
    {
        const NSPoint p = polar (cx, py, R + 14.0, vuAngle (nums[k]));
        drawText (txt[k], f, nums[k] > 0 ? rgb (200, 24, 20) : ink(), p.x, p.y);
    }
    drawText ("VU", boldFont (10.0), ink(), cx, NSMaxY (r) - 22.0);
    drawText (title, boldFont (6.5), ink(), cx, NSMaxY (r) - 10.0, 0.4);
}

- (void) drawOffsetFace
{
    const NSRect r = NSMakeRect (kMeterX, kMeterY, kMeterW, kMeterH);
    NSBezierPath* bezel = [NSBezierPath bezierPathWithRoundedRect: NSInsetRect (r, -4.0, -4.0) xRadius: 5.0 yRadius: 5.0];
    [rgb (40, 40, 44) set];
    [bezel fill];
    NSGradient* g = [[[NSGradient alloc] initWithStartingColor: rgb (250, 240, 204) endingColor: rgb (232, 216, 168)] autorelease];
    [g drawInBezierPath: [NSBezierPath bezierPathWithRect: r] angle: 90.0];

    const CGFloat cx = (CGFloat) kCentreCx, py = kOffPivotY, R = kOffArcR;
    // the zero zone, red, +/-1 ms
    for (int s = 0; s < 40; ++s)
    {
        const double m0 = -1.0 + 2.0 * s / 40.0, m1 = -1.0 + 2.0 * (s + 1) / 40.0;
        [rgb (210, 30, 24) set];
        line (polar (cx, py, R + 2.0, offsetAngle (m0)).x, polar (cx, py, R + 2.0, offsetAngle (m0)).y,
              polar (cx, py, R + 2.0, offsetAngle (m1)).x, polar (cx, py, R + 2.0, offsetAngle (m1)).y, 5.0);
    }
    // arc
    [ink() set];
    for (int s = 0; s < 80; ++s)
    {
        const double m0 = -20.0 + 40.0 * s / 80.0, m1 = -20.0 + 40.0 * (s + 1) / 80.0;
        line (polar (cx, py, R, offsetAngle (m0)).x, polar (cx, py, R, offsetAngle (m0)).y,
              polar (cx, py, R, offsetAngle (m1)).x, polar (cx, py, R, offsetAngle (m1)).y, 1.2);
    }
    const double marks[9] = { -20, -10, -5, -1, 0, 1, 5, 10, 20 };
    const char* const txt[9] = { "20", "10", "5", "1", "0", "1", "5", "10", "20" };
    for (int k = 0; k < 9; ++k)
    {
        const CGFloat a = offsetAngle (marks[k]);
        [ink() set];
        line (polar (cx, py, R, a).x, polar (cx, py, R, a).y, polar (cx, py, R + 8.0, a).x, polar (cx, py, R + 8.0, a).y, 1.4);
        const NSPoint p = polar (cx, py, R + 17.0, a);
        drawText (txt[k], boldFont (8.0), marks[k] == 0 ? rgb (200, 24, 20) : ink(), p.x, p.y);
    }
    for (int k = 1; k < 20; ++k)     // fine ticks each ms up to 10, then every 5
    {
        if (k > 10 && k % 5) continue;
        for (int sgn = -1; sgn <= 1; sgn += 2)
        {
            const CGFloat a = offsetAngle (sgn * (double) k);
            line (polar (cx, py, R, a).x, polar (cx, py, R, a).y, polar (cx, py, R + 4.0, a).x, polar (cx, py, R + 4.0, a).y, 0.8);
        }
    }
    drawText ("B AHEAD", boldFont (7.5), ink(), kMeterX + 40.0, kMeterY + kMeterH - 26.0, 0.4);
    drawText ("B BEHIND", boldFont (7.5), ink(), kMeterX + kMeterW - 42.0, kMeterY + kMeterH - 26.0, 0.4);
    drawText ("OFFSET  ms", boldFont (9.0), ink(), cx, kMeterY + kMeterH - 24.0, 0.6);
    drawText ("DECK B AGAINST DECK A", boldFont (6.5), ink(), cx, kMeterY + kMeterH - 11.0, 0.4);
}

- (void) drawDoorBezel: (int) k
{
    const CGFloat x0 = (CGFloat) kDeckX[k];
    const NSRect door = NSMakeRect (x0 + kDoorX, kDoorY, kDoorW, kDoorH);
    // recess round the door
    NSBezierPath* recess = [NSBezierPath bezierPathWithRoundedRect: NSInsetRect (door, -4.0, -4.0) xRadius: 7.0 yRadius: 7.0];
    NSGradient* rg = [[[NSGradient alloc] initWithStartingColor: rgb (120, 120, 124) endingColor: rgb (238, 238, 240)] autorelease];
    [rg drawInBezierPath: recess angle: 90.0];
    NSBezierPath* frame = [NSBezierPath bezierPathWithRoundedRect: door xRadius: 5.0 yRadius: 5.0];
    [rgb (22, 22, 24) set];
    [frame fill];
}

- (NSImage*) backdropImage
{
    if (backdrop) return backdrop;
    const CGFloat w = [self bounds].size.width;
    const CGFloat h = [self bounds].size.height;
    backdrop = [[NSImage alloc] initWithSize: NSMakeSize (w, h)];
    [backdrop lockFocusFlipped: YES];

    // Silver faceplate with a fine horizontal brush
    NSGradient* face = [[[NSGradient alloc] initWithColorsAndLocations:
                           rgb (236, 236, 238), 0.0, rgb (214, 215, 218), 0.55, rgb (196, 197, 201), 1.0, nil] autorelease];
    [face drawInRect: NSMakeRect (0, 0, w, h) angle: -90.0];
    unsigned seed = 1977u;
    for (int y = 0; y < (int) h; ++y)
    {
        seed = seed * 1664525u + 1013904223u;
        const double q = (seed >> 8) / 16777216.0;
        [[NSColor colorWithCalibratedWhite: q < 0.5 ? 1.0 : 0.0 alpha: 0.025 + 0.03 * q] set];
        NSRectFillUsingOperation (NSMakeRect (0, y, w, 1.0), NSCompositeSourceOver);
    }
    [rgb (70, 70, 74) set];
    NSFrameRectWithWidth (NSMakeRect (0, 0, w, h), 1.5);

    // Section dividers
    [rgb (120, 120, 126) set];
    line (kCentreX0, 10, kCentreX0, kStripY - 8, 1.2);
    line (kCentreX1, 10, kCentreX1, kStripY - 8, 1.2);
    line (10, kStripY, w - 10, kStripY, 1.2);
    [[NSColor colorWithCalibratedWhite: 1.0 alpha: 0.8] set];
    line (kCentreX0 + 1.2, 10, kCentreX0 + 1.2, kStripY - 8, 1.0);
    line (kCentreX1 + 1.2, 10, kCentreX1 + 1.2, kStripY - 8, 1.0);
    line (10, kStripY + 1.2, w - 10, kStripY + 1.2, 1.0);

    // Corner screws
    [self drawScrewAt: NSMakePoint (8, 8) radius: 3.5];
    [self drawScrewAt: NSMakePoint (w - 8, 8) radius: 3.5];
    [self drawScrewAt: NSMakePoint (8, h - 8) radius: 3.5];
    [self drawScrewAt: NSMakePoint (w - 8, h - 8) radius: 3.5];

    // The decks
    for (int k = 0; k < 2; ++k)
    {
        const CGFloat x0 = (CGFloat) kDeckX[k];
        drawText (k ? "DECK B" : "DECK A", boldFont (15.0), ink(), x0 + kDoorX + kDoorW * 0.5, 21.0, 2.0);
        drawText ("STEREO CASSETTE DECK", boldFont (7.5), ink(), x0 + kCounterX + kCounterW * 0.5, 21.0, 0.8);
        [self drawDoorBezel: k];
        // counter housing label
        drawText ("TAPE COUNTER", boldFont (7.5), ink(), x0 + kCounterX + kCounterW * 0.5, kCounterY + kCounterH + 9.0, 0.8);
        [self drawVuFace: NSMakeRect (x0 + kVuX, kVuY, kVuW, kVuH) title: k ? "DECK B LEVEL" : "DECK A LEVEL"];
    }

    // Centre: title, meter face
    drawText ("TAPE PHASE", boldFont (17.0), ink(), kCentreCx, 20.0, 2.5);
    drawText ("THROUGH-ZERO TAPE FLANGING", boldFont (6.5), ink(), kCentreCx, 36.0, 0.8);
    [self drawOffsetFace];
    drawText ("DECK B POLARITY", boldFont (9.0), ink(), kCentreCx, kPolY + kPolH * 0.5 + 12.0, 0.6);

    // Knob scales and labels; strip titles
    for (int i = 0; i < kNumCtls; ++i)
    {
        const Ctl& c = kCtls[i];
        if (c.type == kCtlKnob)
        {
            [self drawKnobScale: c];
            drawText (c.text, boldFont (11.0), ink(), c.cx, c.cy + c.w + 32.0, 0.6);
        }
        else if (c.type == kCtlSmallKnob)
        {
            [self drawKnobScale: c];
            drawText (c.text, boldFont (9.5), ink(), c.cx, 457.0, 0.6);
        }
    }
    drawText ("AT END OF SWEEP", boldFont (9.5), ink(), 217.0, 457.0, 0.6);
    drawText ("HOST PLAY", boldFont (9.5), ink(), 348.0, 457.0, 0.6);
    drawText ("THIS PLUGIN", boldFont (9.5), ink(), 556.0, 457.0, 0.6);
    drawText ("PRESETS", boldFont (9.5), ink(), (kSaveX + kSlotX0 + 7 * kSlotPitch + kSlotW) * 0.5, 457.0, 0.6);

    // The TB electronic logo, bottom left
    tblogo::drawTBLogo (NSMakeRect (18.0, 396.0, 104.0, 66.0));

    [backdrop unlockFocus];
    return backdrop;
}

//------------------------------------------------------------------------------
// Moving parts

- (void) drawKnobAt: (NSPoint) c radius: (CGFloat) r value: (CGFloat) v
{
    const CGFloat sa = valueAngle (v);
    NSBezierPath* skirt = [NSBezierPath bezierPath];
    const int ridges = 40;
    for (int k = 0; k <= ridges * 4; ++k)
    {
        const CGFloat t = (CGFloat) (2.0 * M_PI * k / (ridges * 4));
        const CGFloat rr = r * (1.0 - 0.04 * (0.5 - 0.5 * std::cos (ridges * t)));
        const NSPoint p = polar (c.x, c.y, rr, t + sa);
        if (k == 0) [skirt moveToPoint: p]; else [skirt lineToPoint: p];
    }
    [skirt closePath];
    [NSGraphicsContext saveGraphicsState];
    NSShadow* sh = [[[NSShadow alloc] init] autorelease];
    [sh setShadowOffset: NSMakeSize (1.5, -3.0)];
    [sh setShadowBlurRadius: 4.5];
    [sh setShadowColor: [NSColor colorWithCalibratedWhite: 0.0 alpha: 0.55]];
    [sh set];
    [rgb (90, 90, 94) set];
    [skirt fill];
    [NSGraphicsContext restoreGraphicsState];
    NSGradient* sk = [[[NSGradient alloc] initWithColorsAndLocations:
                         rgb (190, 190, 194), 0.0, rgb (128, 128, 134), 0.5, rgb (70, 70, 76), 1.0, nil] autorelease];
    [sk drawInBezierPath: skirt relativeCenterPosition: NSMakePoint (-0.35, 0.5)];
    [[NSColor colorWithCalibratedWhite: 0.0 alpha: 0.35] set];
    for (int k = 0; k < ridges; ++k)
    {
        const CGFloat t = (CGFloat) (2.0 * M_PI * k / ridges) + sa;
        const NSPoint a = polar (c.x, c.y, r * 0.78, t), b = polar (c.x, c.y, r * 0.97, t);
        line (a.x, a.y, b.x, b.y, 0.7);
    }
    const CGFloat rc = r * 0.68;
    NSBezierPath* cap = [NSBezierPath bezierPathWithOvalInRect: NSMakeRect (c.x - rc, c.y - rc, 2 * rc, 2 * rc)];
    NSGradient* cg = [[[NSGradient alloc] initWithColorsAndLocations:
                         rgb (236, 236, 238), 0.0, rgb (186, 186, 190), 0.55, rgb (140, 140, 146), 1.0, nil] autorelease];
    [cg drawInBezierPath: cap relativeCenterPosition: NSMakePoint (-0.3, 0.45)];
    [[NSColor colorWithCalibratedWhite: 0.0 alpha: 0.35] set];
    [cap setLineWidth: 0.8];
    [cap stroke];
    // red line from the cap's middle out over the skirt
    [rgb (214, 22, 18) set];
    NSBezierPath* p = [NSBezierPath bezierPath];
    [p moveToPoint: polar (c.x, c.y, r * 0.22, sa)];
    [p lineToPoint: polar (c.x, c.y, r * 0.95, sa)];
    [p setLineWidth: r > 20.0 ? 3.0 : 2.4];
    [p setLineCapStyle: NSRoundLineCapStyle];
    [p stroke];
}

// A key: silver when out; lit from inside (in 'lit' colour) when engaged.
- (void) drawKey: (NSRect) r lit: (bool) lit colour: (NSColor*) col pressed: (bool) pressed
{
    NSBezierPath* well = [NSBezierPath bezierPathWithRoundedRect: NSInsetRect (r, -2.5, -2.5) xRadius: 4.0 yRadius: 4.0];
    [rgb (36, 36, 40) set];
    [well fill];
    const NSRect cap = pressed ? NSInsetRect (NSOffsetRect (r, 0.0, 1.0), 0.8, 0.8) : r;
    NSBezierPath* bp = [NSBezierPath bezierPathWithRoundedRect: cap xRadius: 3.0 yRadius: 3.0];
    if (lit)
    {
        [NSGraphicsContext saveGraphicsState];
        NSShadow* glow = [[[NSShadow alloc] init] autorelease];
        [glow setShadowOffset: NSMakeSize (0.0, 0.0)];
        [glow setShadowBlurRadius: 12.0];
        [glow setShadowColor: col];
        [glow set];
        [col set];
        [bp fill];
        [bp fill];
        [NSGraphicsContext restoreGraphicsState];
        NSGradient* g = [[[NSGradient alloc] initWithColorsAndLocations:
                            [NSColor colorWithCalibratedWhite: 1.0 alpha: 0.85], 0.0,
                            [col blendedColorWithFraction: 0.35 ofColor: [NSColor whiteColor]], 0.45,
                            col, 1.0, nil] autorelease];
        [g drawInBezierPath: bp relativeCenterPosition: NSMakePoint (0.0, -0.2)];
    }
    else
    {
        NSGradient* g = [[[NSGradient alloc] initWithColorsAndLocations:
                            rgb (246, 246, 248), 0.0, rgb (212, 212, 216), 0.5, rgb (172, 172, 178), 1.0, nil] autorelease];
        [g drawInBezierPath: bp angle: -90.0];
    }
    [[NSColor colorWithCalibratedWhite: 0.0 alpha: 0.55] set];
    [bp setLineWidth: 0.8];
    [bp stroke];
}

- (void) drawCassette: (int) k
{
    const CGFloat x0 = (CGFloat) kDeckX[k];
    const NSRect door = NSMakeRect (x0 + kDoorX, kDoorY, kDoorW, kDoorH);
    [NSGraphicsContext saveGraphicsState];
    [[NSBezierPath bezierPathWithRoundedRect: NSInsetRect (door, 3.0, 3.0) xRadius: 4.0 yRadius: 4.0] addClip];

    // the well behind the cassette
    NSGradient* wg = [[[NSGradient alloc] initWithStartingColor: rgb (30, 30, 32) endingColor: rgb (12, 12, 13)] autorelease];
    [wg drawInRect: door angle: 90.0];

    const CGFloat sx = x0 + kShellX, sy = kShellY, W = kShellW, H = kShellH;
    const CGFloat cx = sx + W * 0.5;
    // shell
    NSBezierPath* shell = [NSBezierPath bezierPathWithRoundedRect: NSMakeRect (sx, sy, W, H) xRadius: 7.0 yRadius: 7.0];
    NSGradient* sg = [[[NSGradient alloc] initWithStartingColor: rgb (64, 62, 60) endingColor: rgb (34, 33, 32)] autorelease];
    [sg drawInBezierPath: shell angle: 90.0];
    [rgb (16, 16, 16) set];
    [shell setLineWidth: 1.0];
    [shell stroke];

    // label, with the window cut through it
    const NSRect label = NSMakeRect (sx + 13.0, sy + 9.0, W - 26.0, 106.0);
    NSBezierPath* lp = [NSBezierPath bezierPathWithRoundedRect: label xRadius: 3.0 yRadius: 3.0];
    NSGradient* lg = [[[NSGradient alloc] initWithStartingColor: rgb (244, 236, 212) endingColor: rgb (226, 216, 186)] autorelease];
    [lg drawInBezierPath: lp angle: 90.0];
    [(k ? rgb (40, 84, 160) : rgb (196, 30, 26)) set];
    NSRectFill (NSMakeRect (label.origin.x, label.origin.y + 6.0, label.size.width, 9.0));
    // side letter
    [ink() set];
    NSFrameRectWithWidth (NSMakeRect (label.origin.x + 6.0, label.origin.y + 20.0, 16.0, 16.0), 1.2);
    drawText ("A", boldFont (12.0), ink(), label.origin.x + 14.0, label.origin.y + 28.5);
    drawText ("TB  C-60", boldFont (8.0), rgb (250, 246, 236), NSMidX (label), label.origin.y + 10.5, 1.5);
    drawTextLeft (k ? "phasing copy - B" : "phasing copy - A", handFont (12.0), rgb (30, 40, 120), label.origin.x + 30.0, label.origin.y + 28.0);
    [rgba (120, 110, 90, 0.6) set];
    line (label.origin.x + 28.0, label.origin.y + 37.0, NSMaxX (label) - 8.0, label.origin.y + 37.0, 0.7);

    // window
    const CGFloat wy = sy + 78.0, hubDx = 55.0;
    const NSRect win = NSMakeRect (cx - 94.0, wy - 26.0, 188.0, 52.0);
    NSBezierPath* wp = [NSBezierPath bezierPathWithRoundedRect: win xRadius: 26.0 yRadius: 26.0];
    [rgb (26, 22, 20) set];
    [wp fill];
    [NSGraphicsContext saveGraphicsState];
    [wp addClip];
    for (int s = 0; s < 2; ++s)
    {
        const CGFloat hx = cx + (s ? hubDx : -hubDx);
        const CGFloat pr = (CGFloat) [self packRadius: k spool: s];
        NSBezierPath* pack = [NSBezierPath bezierPathWithOvalInRect: NSMakeRect (hx - pr, wy - pr, 2 * pr, 2 * pr)];
        NSGradient* pg = [[[NSGradient alloc] initWithColorsAndLocations:
                             rgb (60, 40, 28), 0.0, rgb (104, 70, 46), 0.85, rgb (78, 52, 34), 1.0, nil] autorelease];
        [pg drawInBezierPath: pack relativeCenterPosition: NSMakePoint (0.0, 0.0)];
        // faint winding rings that turn with the spool
        [rgba (40, 26, 16, 0.5) set];
        for (CGFloat rr = 16.0; rr < pr - 1.0; rr += 4.5)
        {
            NSBezierPath* ring = [NSBezierPath bezierPathWithOvalInRect: NSMakeRect (hx - rr, wy - rr, 2 * rr, 2 * rr)];
            [ring setLineWidth: 0.5];
            [ring stroke];
        }
        // the hub: white ring with six teeth, turning
        const CGFloat a = (CGFloat) reelAngle[k][s];
        [rgb (236, 234, 228) set];
        fillCircle (hx, wy, 12.5);
        [rgb (24, 22, 20) set];
        fillCircle (hx, wy, 8.5);
        [rgb (236, 234, 228) set];
        for (int t = 0; t < 6; ++t)
        {
            const CGFloat ta = a + (CGFloat) (t * M_PI / 3.0);
            NSBezierPath* tooth = [NSBezierPath bezierPath];
            [tooth moveToPoint: polar (hx, wy, 8.8, ta - 0.22)];
            [tooth lineToPoint: polar (hx, wy, 5.6, ta - 0.12)];
            [tooth lineToPoint: polar (hx, wy, 5.6, ta + 0.12)];
            [tooth lineToPoint: polar (hx, wy, 8.8, ta + 0.22)];
            [tooth closePath];
            [tooth fill];
        }
        // a mark on the ring so the turning is easy to see
        [rgb (150, 146, 138) set];
        const NSPoint m = polar (hx, wy, 10.6, a + (CGFloat) (M_PI / 6.0));
        fillCircle (m.x, m.y, 1.3);
    }
    [NSGraphicsContext restoreGraphicsState];
    // window edge and its shine
    [rgba (255, 255, 255, 0.35) set];
    [wp setLineWidth: 1.2];
    [wp stroke];

    // lower part: the head opening, tape across it
    NSBezierPath* low = [NSBezierPath bezierPath];
    [low moveToPoint: NSMakePoint (sx + 40.0, sy + H)];
    [low lineToPoint: NSMakePoint (sx + 56.0, sy + 128.0)];
    [low lineToPoint: NSMakePoint (sx + W - 56.0, sy + 128.0)];
    [low lineToPoint: NSMakePoint (sx + W - 40.0, sy + H)];
    [low closePath];
    NSGradient* lowg = [[[NSGradient alloc] initWithStartingColor: rgb (84, 82, 78) endingColor: rgb (56, 54, 52)] autorelease];
    [lowg drawInBezierPath: low angle: 90.0];
    [rgb (14, 14, 14) set];
    fillCircle (cx - 62.0, sy + 146.0, 5.5);
    fillCircle (cx + 62.0, sy + 146.0, 5.5);
    NSRectFill (NSMakeRect (cx - 34.0, sy + 142.0, 9.0, 7.0));
    NSRectFill (NSMakeRect (cx + 25.0, sy + 142.0, 9.0, 7.0));
    NSRectFill (NSMakeRect (cx - 10.0, sy + 140.0, 20.0, 9.0));
    [rgb (92, 60, 38) set];
    NSRectFill (NSMakeRect (sx + 42.0, sy + H - 4.0, W - 84.0, 2.6));

    // screws
    const NSPoint screws[5] = { NSMakePoint (sx + 7.5, sy + 7.5), NSMakePoint (sx + W - 7.5, sy + 7.5),
                                NSMakePoint (sx + 7.5, sy + H - 7.5), NSMakePoint (sx + W - 7.5, sy + H - 7.5),
                                NSMakePoint (cx, sy + 122.0) };
    for (int s = 0; s < 5; ++s)
    {
        [rgb (150, 150, 152) set];
        fillCircle (screws[s].x, screws[s].y, 3.0);
        [rgb (60, 60, 62) set];
        line (screws[s].x - 2.0, screws[s].y, screws[s].x + 2.0, screws[s].y, 0.8);
        line (screws[s].x, screws[s].y - 2.0, screws[s].x, screws[s].y + 2.0, 0.8);
    }

    // the smoked door glass over everything, with a diagonal reflection
    [rgba (0, 0, 0, 0.16) set];
    NSRectFillUsingOperation (door, NSCompositeSourceOver);
    NSBezierPath* refl = [NSBezierPath bezierPath];
    [refl moveToPoint: NSMakePoint (door.origin.x + 30.0, door.origin.y)];
    [refl lineToPoint: NSMakePoint (door.origin.x + 110.0, door.origin.y)];
    [refl lineToPoint: NSMakePoint (door.origin.x + 40.0, NSMaxY (door))];
    [refl lineToPoint: NSMakePoint (door.origin.x - 40.0, NSMaxY (door))];
    [refl closePath];
    [rgba (255, 255, 255, 0.07) set];
    [refl fill];
    [NSGraphicsContext restoreGraphicsState];

    // the door's own edge
    NSBezierPath* edge = [NSBezierPath bezierPathWithRoundedRect: NSInsetRect (door, 3.0, 3.0) xRadius: 4.0 yRadius: 4.0];
    [rgba (255, 255, 255, 0.18) set];
    [edge setLineWidth: 1.0];
    [edge stroke];
    // a small lamp in the door's corner: lit while the deck turns
    const bool turning = [self deckTurning: k now: [NSDate timeIntervalSinceReferenceDate]];
    if (turning)
    {
        [NSGraphicsContext saveGraphicsState];
        NSShadow* glow = [[[NSShadow alloc] init] autorelease];
        [glow setShadowOffset: NSMakeSize (0.0, 0.0)];
        [glow setShadowBlurRadius: 6.0];
        [glow setShadowColor: litLime()];
        [glow set];
        [litLime() set];
        fillCircle (NSMaxX (door) - 14.0, door.origin.y + 13.0, 3.2);
        [NSGraphicsContext restoreGraphicsState];
    }
    else
    {
        [rgb (50, 70, 40) set];
        fillCircle (NSMaxX (door) - 14.0, door.origin.y + 13.0, 3.2);
    }
}

- (void) drawCounter: (int) k
{
    const CGFloat x0 = (CGFloat) kDeckX[k];
    const NSRect r = NSMakeRect (x0 + kCounterX + 22.0, kCounterY, kCounterW - 44.0, kCounterH);
    NSBezierPath* hp = [NSBezierPath bezierPathWithRoundedRect: r xRadius: 4.0 yRadius: 4.0];
    [rgb (24, 24, 26) set];
    [hp fill];
    const int count = (int) (tapePos[k] * 620.0) % 1000;
    char d[4];
    std::snprintf (d, sizeof (d), "%03d", count);
    for (int i = 0; i < 3; ++i)
    {
        const NSRect cell = NSMakeRect (r.origin.x + 7.0 + i * 27.0, r.origin.y + 5.0, 22.0, r.size.height - 10.0);
        NSGradient* g = [[[NSGradient alloc] initWithColorsAndLocations:
                            rgb (150, 150, 150), 0.0, rgb (250, 250, 248), 0.35, rgb (250, 250, 248), 0.65, rgb (150, 150, 150), 1.0, nil] autorelease];
        [g drawInRect: cell angle: 90.0];
        char s[2] = { d[i], 0 };
        drawText (s, boldFont (17.0), ink(), NSMidX (cell), NSMidY (cell));
    }
}

- (void) drawVuNeedle: (int) k
{
    const CGFloat x0 = (CGFloat) kDeckX[k];
    const NSRect r = NSMakeRect (x0 + kVuX, kVuY, kVuW, kVuH);
    const CGFloat cx = NSMidX (r), py = NSMaxY (r) + 22.0;
    const CGFloat a = vuAngle (vuShown[k]);
    [NSGraphicsContext saveGraphicsState];
    [[NSBezierPath bezierPathWithRect: r] addClip];
    [ink() set];
    line (polar (cx, py, 30.0, a).x, polar (cx, py, 30.0, a).y, polar (cx, py, 84.0, a).x, polar (cx, py, 84.0, a).y, 1.3);
    [NSGraphicsContext restoreGraphicsState];
}

- (void) drawOffsetNeedle
{
    const NSRect r = NSMakeRect (kMeterX, kMeterY, kMeterW, kMeterH);
    const CGFloat cx = (CGFloat) kCentreCx, py = kOffPivotY;
    const CGFloat a = offsetAngle (offShown);
    [NSGraphicsContext saveGraphicsState];
    [[NSBezierPath bezierPathWithRect: r] addClip];
    [ink() set];
    line (polar (cx, py, 60.0, a).x, polar (cx, py, 60.0, a).y, polar (cx, py, kOffArcR + 10.0, a).x, polar (cx, py, kOffArcR + 10.0, a).y, 1.5);
    [NSGraphicsContext restoreGraphicsState];
    // the pivot cover along the face's bottom edge
    NSBezierPath* cover = [NSBezierPath bezierPathWithRect: NSMakeRect (kMeterX, kMeterY + kMeterH - 4.0, kMeterW, 4.0)];
    [rgb (40, 40, 44) set];
    [cover fill];
}

- (void) drawKeys
{
    const double now = [NSDate timeIntervalSinceReferenceDate];
    for (int i = 0; i < kNumCtls; ++i)
    {
        const Ctl& c = kCtls[i];
        const NSRect r = ctlRect (c);
        switch (c.type)
        {
            case kCtlPlay:
            {
                const bool lit = ! isOn (shown[c.param]);
                [self drawKey: r lit: lit colour: litLime() pressed: lit];
                // a play triangle and the word
                [ink() set];
                NSBezierPath* tri = [NSBezierPath bezierPath];
                [tri moveToPoint: NSMakePoint (c.cx - 5.0, c.cy - 12.0)];
                [tri lineToPoint: NSMakePoint (c.cx + 7.0, c.cy - 5.5)];
                [tri lineToPoint: NSMakePoint (c.cx - 5.0, c.cy + 1.0)];
                [tri closePath];
                [tri fill];
                drawText (c.text, boldFont (9.0), ink(), c.cx, c.cy + 10.0, 0.6);
                break;
            }
            case kCtlPause:
            {
                const bool lit = isOn (shown[c.param]);
                [self drawKey: r lit: lit colour: litAmber() pressed: lit];
                [ink() set];
                NSRectFill (NSMakeRect (c.cx - 6.0, c.cy - 12.0, 4.0, 13.0));
                NSRectFill (NSMakeRect (c.cx + 2.0, c.cy - 12.0, 4.0, 13.0));
                drawText (c.text, boldFont (9.0), ink(), c.cx, c.cy + 10.0, 0.6);
                break;
            }
            case kCtlRelease:
            {
                const bool lit = isOn (shown[c.param]) || now < flashUntil;
                [self drawKey: r lit: lit colour: litRed() pressed: isOn (shown[c.param])];
                drawText (c.text, boldFont (14.0), ink(), c.cx, c.cy - 4.0, 2.0);
                drawText ("RE-CUE BOTH DECKS", boldFont (6.5), ink(), c.cx, c.cy + 10.0, 0.6);
                break;
            }
            case kCtlSelect:
            {
                const bool lit = std::fabs (shown[c.param] - c.value) < 0.01f
                              || (c.param == kEnd && endIndex (shown[kEnd]) == endIndex (c.value))
                              || (c.param == kPolarity && isOn (shown[kPolarity]) == isOn (c.value));
                [self drawKey: r lit: lit colour: (c.param == kPolarity && c.value > 0.5f) ? litRed() : litAmber() pressed: lit];
                drawTextFit (c.text, 9.5, 7.0, ink(), c.cx, c.cy, (CGFloat) c.w - 6.0);
                break;
            }
            case kCtlToggle:
            {
                const bool lit = isOn (shown[c.param]);
                [self drawKey: r lit: lit colour: c.param == kBypass ? litRed() : litLime() pressed: lit];
                drawTextFit (c.text, 9.0, 6.5, ink(), c.cx, c.cy, (CGFloat) c.w - 6.0);
                break;
            }
            default: break;
        }
    }
}

- (void) drawReadout
{
    const NSRect box = NSMakeRect (kReadX, kReadY, kReadW, kReadH);
    NSBezierPath* p = [NSBezierPath bezierPathWithRoundedRect: box xRadius: 2.0 yRadius: 2.0];
    NSGradient* glow = [[[NSGradient alloc] initWithStartingColor: rgb (206, 255, 112)
                                                      endingColor: rgb (164, 236, 70)] autorelease];
    [glow drawInBezierPath: p angle: 90.0];
    [rgb (50, 54, 50) set];
    [p setLineWidth: 1.2];
    [p stroke];

    char text[128];
    text[0] = 0;
    if (status[0])
        std::snprintf (text, sizeof (text), "%s", status);
    else if (readoutParam >= 0 && host)
    {
        char disp[16] = { 0 };
        host->getParamDisplay (readoutParam, disp);
        const char* name = kReadNames[readoutParam];
        switch (kParamKind[readoutParam])
        {
            case kSpeedPct:  std::snprintf (text, sizeof (text), "%s   %s %%", name, disp); break;
            case kOffsetMs:  std::snprintf (text, sizeof (text), "OFFSET   %s ms  (B %s)", disp,
                                            offsetMs (shown[kOffset]) >= 0.0 ? "BEHIND" : "AHEAD"); break;
            case kDb12: case kDb24: std::snprintf (text, sizeof (text), "%s   %s dB", name, disp); break;
            case kPauseSw:   std::snprintf (text, sizeof (text), "%s   %s", name, isOn (shown[readoutParam]) ? "PAUSED" : "PLAYING"); break;
            case kBypassSw:  std::snprintf (text, sizeof (text), "%s", isOn (shown[kBypass]) ? "BYPASSED" : "EFFECT IN"); break;
            case kTrigger:   std::snprintf (text, sizeof (text), "RELEASED: BOTH DECKS RE-CUED"); break;
            case kEndSel:
            {
                static const char* const names[3] = { "HOLD", "LOOP (RE-CUE)", "BOUNCE" };
                std::snprintf (text, sizeof (text), "AT END   %s", names[endIndex (shown[kEnd])]);
                break;
            }
            case kSwitch:     std::snprintf (text, sizeof (text), "%s   %s", name, isOn (shown[readoutParam]) ? "ON" : "OFF"); break;
            case kPolaritySw: std::snprintf (text, sizeof (text), "%s   %s", name, isOn (shown[readoutParam]) ? "INVERTED" : "NORMAL"); break;
            case kBalanceSel: std::snprintf (text, sizeof (text), "%s   %s", name, disp); break;
            default:          std::snprintf (text, sizeof (text), "%s   %s", name, disp); break;
        }
    }
    else
    {
        // Idle: where the sweep is now
        const double x = meter[kMeterOffset];
        if (std::fabs (x) < 0.05) std::snprintf (text, sizeof (text), "DECKS TOGETHER   0.0 ms");
        else std::snprintf (text, sizeof (text), "B %s A   %.1f ms", x > 0.0 ? "BEHIND" : "AHEAD OF", std::fabs (x));
    }
    drawTextFit (text, 16.0, 9.0, [NSColor blackColor], NSMidX (box), NSMidY (box), kReadW - 12.0);
}

- (void) drawPresets
{
    const NSRect save = NSMakeRect (kSaveX, kSaveY, kSaveW, kSaveH);
    [self drawKey: save lit: saveMode colour: litRed() pressed: saveMode];
    drawText ("SAVE", boldFont (10.5), ink(), NSMidX (save), NSMidY (save), 0.6);
    for (int k = 0; k < kNumPresetSlots; ++k)
    {
        const NSRect r = NSMakeRect (kSlotX0 + k * kSlotPitch, kSlotY, kSlotW, kSlotH);
        const bool active = k == activePreset;
        if (active)
            [self drawKey: r lit: true colour: litLime() pressed: true];
        else if (presetUsed[k])
        {
            NSBezierPath* well = [NSBezierPath bezierPathWithRoundedRect: NSInsetRect (r, -2.5, -2.5) xRadius: 4.0 yRadius: 4.0];
            [rgb (36, 36, 40) set];
            [well fill];
            NSBezierPath* bp = [NSBezierPath bezierPathWithRoundedRect: r xRadius: 3.0 yRadius: 3.0];
            NSGradient* g = [[[NSGradient alloc] initWithStartingColor: rgb (92, 92, 98) endingColor: rgb (50, 50, 54)] autorelease];
            [g drawInBezierPath: bp angle: -90.0];
        }
        else
            [self drawKey: r lit: false colour: nil pressed: false];
        char num[4];
        std::snprintf (num, sizeof (num), "%d", k + 1);
        drawText (num, boldFont (14.0), (presetUsed[k] && ! active) ? [NSColor whiteColor] : ink(), NSMidX (r), NSMidY (r));
    }
}

- (void) drawRect: (NSRect) dirty
{
    [[self backdropImage] drawInRect: [self bounds] fromRect: NSZeroRect
                           operation: NSCompositeCopy fraction: 1.0 respectFlipped: YES hints: nil];
    for (int k = 0; k < 2; ++k)
    {
        const CGFloat x0 = (CGFloat) kDeckX[k];
        if (NSIntersectsRect (dirty, NSMakeRect (x0 + kDoorX, kDoorY, kDoorW, kDoorH)))
            [self drawCassette: k];
        [self drawCounter: k];
        [self drawVuNeedle: k];
    }
    [self drawOffsetNeedle];
    for (int i = 0; i < kNumCtls; ++i)
    {
        const Ctl& c = kCtls[i];
        if (c.type == kCtlKnob || c.type == kCtlSmallKnob)
            [self drawKnobAt: NSMakePoint (c.cx, c.cy) radius: (CGFloat) c.w value: shown[c.param]];
    }
    [self drawKeys];
    [self drawPresets];
    [self drawReadout];
}

//------------------------------------------------------------------------------
// Mouse

- (int) ctlAtPoint: (NSPoint) p
{
    for (int i = 0; i < kNumCtls; ++i)
    {
        const Ctl& c = kCtls[i];
        if (c.type == kCtlKnob || c.type == kCtlSmallKnob)
        {
            const CGFloat dx = p.x - c.cx, dy = p.y - c.cy, reach = (CGFloat) c.w + 6.0;
            if (dx * dx + dy * dy < reach * reach) return i;
        }
        else if (NSPointInRect (p, NSInsetRect (ctlRect (c), -2.0, -2.0)))
            return i;
    }
    return -1;
}

- (void) setParam: (int) param value: (float) v
{
    if (! host) return;
    if (v < 0.0f) v = 0.0f;
    if (v > 1.0f) v = 1.0f;
    host->guiSetParam (param, v);
    shown[param] = host->getParam (param);
    readoutParam = param;
    [self setNeedsDisplay: YES];
}

- (void) clickParam: (int) param value: (float) v
{
    host->guiBeginEdit (param);
    [self setParam: param value: v];
    host->guiEndEdit (param);
}

//------------------------------------------------------------------------------
// Preset names: after a save, or a click on the readout while a preset is in
// use, the readout becomes a text box. Return keeps the name, Esc leaves the
// old one, a click elsewhere keeps what was typed.

- (void) showPreset: (int) slot verb: (const char*) verb
{
    char name[kMaxPresetName + 8] = { 0 };
    if (host) host->presetName (slot, name, (int) sizeof (name));
    if (name[0]) std::snprintf (status, sizeof (status), "%d   %s", slot + 1, name);
    else         std::snprintf (status, sizeof (status), "PRESET %d %s", slot + 1, verb);
    [self setNeedsDisplay: YES];
}

- (void) startNaming: (int) slot
{
    if (! host || slot < 0) return;
    if (nameField) [self finishNaming: YES];
    namingSlot = slot;
    char name[kMaxPresetName + 8] = { 0 };
    host->presetName (slot, name, (int) sizeof (name));

    nameField = [[NSTextField alloc] initWithFrame: NSInsetRect (NSMakeRect (kReadX, kReadY, kReadW, kReadH), 5.0, 8.0)];
    [nameField setBezeled: NO];
    [nameField setBordered: NO];
    [nameField setDrawsBackground: YES];
    [nameField setBackgroundColor: rgb (196, 250, 104)];
    [nameField setTextColor: [NSColor blackColor]];
    [nameField setFont: boldFont (13.0)];
    [nameField setAlignment: NSCenterTextAlignment];
    [nameField setFocusRingType: NSFocusRingTypeNone];
    [nameField setStringValue: [NSString stringWithUTF8String: name]];
    char hint[64];
    std::snprintf (hint, sizeof (hint), "NAME PRESET %d, THEN RETURN", slot + 1);
    [[nameField cell] setPlaceholderString: [NSString stringWithUTF8String: hint]];
    [[nameField cell] setScrollable: YES];
    [nameField setTarget: self];
    [nameField setAction: @selector (nameEntered:)];
    [nameField setDelegate: self];
    [self addSubview: nameField];
    status[0] = 0;
    readoutParam = -1;
    [[self window] makeFirstResponder: nameField];
    [self setNeedsDisplay: YES];
}

- (void) finishNaming: (BOOL) keep
{
    const int slot = namingSlot;
    if (slot < 0) return;
    namingSlot = -1;                       // only once (Return, then end of editing)
    if (keep && host && nameField)
    {
        const char* utf8 = [[nameField stringValue] UTF8String];
        host->renamePreset (slot, utf8 ? utf8 : "");
    }
    [self showPreset: slot verb: "SAVED"];
    // the field may be in the middle of sending its action: take it away afterwards
    [self dropRetired];
    retiredField = nameField;
    nameField = nil;
    [retiredField setDelegate: nil];
    [retiredField setTarget: nil];
    [self performSelector: @selector (dropRetired) withObject: nil afterDelay: 0.0];
}

- (void) nameEntered: (id) sender
{
    (void) sender;
    [self finishNaming: YES];
}

- (void) controlTextDidEndEditing: (NSNotification*) n
{
    (void) n;
    [self finishNaming: YES];
}

- (BOOL) control: (NSControl*) c textView: (NSTextView*) tv doCommandBySelector: (SEL) sel
{
    (void) c; (void) tv;
    if (sel == @selector (cancelOperation:)) { [self finishNaming: NO]; return YES; }
    return NO;
}

// SAVE button and preset slots. Returns YES if the click was handled here.
- (BOOL) presetClick: (NSPoint) p
{
    if (NSPointInRect (p, NSMakeRect (kSaveX, kSaveY, kSaveW, kSaveH)))
    {
        saveMode = ! saveMode;
        std::snprintf (status, sizeof (status), "%s", saveMode ? "SAVE: CLICK A SLOT" : "");
        [self setNeedsDisplay: YES];
        return YES;
    }
    for (int k = 0; k < kNumPresetSlots; ++k)
    {
        if (! NSPointInRect (p, NSMakeRect (kSlotX0 + k * kSlotPitch, kSlotY, kSlotW, kSlotH))) continue;
        if (saveMode)
        {
            const bool ok = host->savePreset (k);
            saveMode = false;
            host->refreshPresets();
            for (int j = 0; j < kNumPresetSlots; ++j) presetUsed[j] = host->presetExists (j);
            if (ok)
            {
                activePreset = k;
                std::snprintf (status, sizeof (status), "PRESET %d SAVED", k + 1);
                [self setNeedsDisplay: YES];
                [self startNaming: k];
                return YES;
            }
            std::snprintf (status, sizeof (status), "COULD NOT SAVE PRESET %d", k + 1);
        }
        else
        {
            host->refreshPresets();
            for (int j = 0; j < kNumPresetSlots; ++j) presetUsed[j] = host->presetExists (j);
            if (presetUsed[k] && host->loadPreset (k))
            {
                for (int j = 0; j < kNumParams; ++j) shown[j] = host->getParam (j);
                activePreset = k;
                [self showPreset: k verb: "LOADED"];
            }
            else
                std::snprintf (status, sizeof (status), "PRESET %d IS EMPTY", k + 1);
        }
        [self setNeedsDisplay: YES];
        return YES;
    }
    return NO;
}

- (void) mouseDown: (NSEvent*) e
{
    const NSPoint p = [self convertPoint: [e locationInWindow] fromView: nil];
    if (! host) return;
    if (nameField) [self finishNaming: YES];
    if (NSPointInRect (p, NSMakeRect (kReadX, kReadY, kReadW, kReadH)) && activePreset >= 0)
    {
        [self startNaming: activePreset];
        return;
    }
    if ([self presetClick: p]) return;
    const int i = [self ctlAtPoint: p];
    if (i < 0) return;
    const Ctl& c = kCtls[i];
    shown[c.param] = host->getParam (c.param);   // the live value, even between timer ticks
    readoutParam = c.param;
    status[0] = 0;
    if (c.param != kPauseA && c.param != kPauseB && c.param != kRelease && c.param != kBypass)
        activePreset = -1;     // settings are being changed away from the preset

    switch (c.type)
    {
        case kCtlPlay:    [self clickParam: c.param value: 0.0f]; return;           // let go of PAUSE
        case kCtlPause:   [self clickParam: c.param value: isOn (shown[c.param]) ? 0.0f : 1.0f]; return;
        case kCtlSelect:  [self clickParam: c.param value: c.value]; return;
        case kCtlToggle:  [self clickParam: c.param value: isOn (shown[c.param]) ? 0.0f : 1.0f]; return;
        case kCtlRelease:
            host->guiBeginEdit (c.param);              // held down until the mouse comes up
            [self setParam: c.param value: 1.0f];
            dragCtl = i;
            return;
        default: break;
    }

    host->guiBeginEdit (c.param);
    if ([e clickCount] == 2)
        [self setParam: c.param value: kDefaults[c.param]];   // double-click: back to default
    dragCtl = i;
    dragStartY = p.y;
    dragStartValue = shown[c.param];
    [self setNeedsDisplay: YES];
}

- (void) mouseDragged: (NSEvent*) e
{
    if (dragCtl < 0 || ! host) return;
    const Ctl& c = kCtls[dragCtl];
    if (c.type == kCtlRelease) return;
    const NSPoint p = [self convertPoint: [e locationInWindow] fromView: nil];
    const bool fine = ([e modifierFlags] & NSShiftKeyMask) != 0;
    const CGFloat perPixel = fine ? 1.0 / 1000.0 : 1.0 / 200.0;
    const CGFloat v = dragStartValue + (dragStartY - p.y) * perPixel;
    [self setParam: c.param value: (float) v];
}

- (void) mouseUp: (NSEvent*) e
{
    (void) e;
    if (dragCtl >= 0 && host)
    {
        const Ctl& c = kCtls[dragCtl];
        if (c.type == kCtlRelease) [self setParam: c.param value: 0.0f];
        host->guiEndEdit (c.param);
    }
    dragCtl = -1;
}

- (void) scrollWheel: (NSEvent*) e
{
    const NSPoint p = [self convertPoint: [e locationInWindow] fromView: nil];
    const int i = [self ctlAtPoint: p];
    if (i < 0 || ! host) return;
    const Ctl& c = kCtls[i];
    if (c.type != kCtlKnob && c.type != kCtlSmallKnob) return;
    const CGFloat d = [e deltaY];
    if (d == 0.0) return;
    status[0] = 0;
    activePreset = -1;
    host->guiBeginEdit (c.param);
    [self setParam: c.param value: (float) (shown[c.param] + d * 0.01)];
    host->guiEndEdit (c.param);
}

@end

//==============================================================================
namespace tbtapephase
{

// Both calls use their own autorelease pool, so nothing of this plugin's is
// left waiting in the host's pool when the editor closes or the plugin unloads.
void* editorOpen (void* parentView, EditorHost* host)
{
    NSView* parent = (NSView*) parentView;
    if (! parent || ! host) return 0;
    NSAutoreleasePool* pool = [[NSAutoreleasePool alloc] init];
    TBTapePhasePanelView* v = [[TBTapePhasePanelView alloc]
                                 initWithFrame: NSMakeRect (0, 0, kEditorWidth, kEditorHeight) host: host];
    if (v) [parent addSubview: v];
    [pool release];
    return (void*) v;    // retained until editorClose
}

void editorClose (void* handle)
{
    TBTapePhasePanelView* v = (TBTapePhasePanelView*) handle;
    if (! v) return;
    NSAutoreleasePool* pool = [[NSAutoreleasePool alloc] init];
    [v shutdown];
    [v removeFromSuperview];
    [v release];
    [pool release];
}

} // namespace tbtapephase
