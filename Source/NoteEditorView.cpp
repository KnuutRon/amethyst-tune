#include "NoteEditorView.h"
#include "PluginEditor.h" // theme colours
#include "Scales.h"

using namespace juce;

namespace
{
    bool isBlackKey (int midi)
    {
        const int pc = ((midi % 12) + 12) % 12;
        return pc == 1 || pc == 3 || pc == 6 || pc == 8 || pc == 10;
    }

    String noteName (int midi)
    {
        return String (scales::kKeyNames[((midi % 12) + 12) % 12]) + String (midi / 12 - 1);
    }

    String timeLabel (double sec)
    {
        const int m = (int) (sec / 60.0);
        const double s = sec - m * 60.0;
        return String (m) + ":" + (s < 10.0 ? "0" : "") + String (s, 1);
    }

    Font uiFont (float size, bool bold = false)
    {
        return Font (FontOptions (size, bold ? Font::bold : Font::plain));
    }
}

// ================================================================= NoteRoll
NoteRoll::NoteRoll (AmethystTuneProcessor& p, VocalEditor& v) : proc (p), ve (v)
{
    setWantsKeyboardFocus (true);
    setOpaque (true);

    // Pitch zoom (row height): bigger rows make precise moves easier
    rowsInBtn.setTooltip ("Taller rows: zoom pitch in (or Alt + mouse wheel)");
    rowsOutBtn.setTooltip ("Shorter rows: zoom pitch out (or Alt + mouse wheel)");
    rowsInBtn.onClick  = [this] { zoomPitch (1.25f); };
    rowsOutBtn.onClick = [this] { zoomPitch (1.0f / 1.25f); };
    for (auto* b : { &rowsInBtn, &rowsOutBtn })
    {
        b->setWantsKeyboardFocus (false);
        addAndMakeVisible (b);
    }
}

void NoteRoll::resized()
{
    // Corner above the piano keys
    rowsOutBtn.setBounds (2, 2, kKeysW / 2 - 3, kRulerH - 4);
    rowsInBtn.setBounds (kKeysW / 2 + 1, 2, kKeysW / 2 - 3, kRulerH - 4);
    clampView();
}

NoteRoll::~NoteRoll()
{
    proc.getNotePreview().noteOff(); // never leave a reference tone hanging
}

double NoteRoll::sr() const
{
    const double s = ve.getTakeSampleRate();
    return s > 0.0 ? s : 48000.0;
}

float NoteRoll::xOfSample (double s) const
{
    return (float) kKeysW + (float) ((s / sr() - viewStart) * pxPerSec);
}

double NoteRoll::sampleAtX (float x) const
{
    return ((double) (x - (float) kKeysW) / pxPerSec + viewStart) * sr();
}

float NoteRoll::yOfMidi (float m) const
{
    return (float) kRulerH + (topMidi - m) * rowH;
}

int NoteRoll::keyAt (Point<float> p) const
{
    // Row m covers pitches [m - 0.5, m + 0.5). Right of the black keys the strip
    // shows the white keys, which reach halfway into the neighbouring black rows.
    const float mf = topMidi - (p.y - (float) kRulerH) / rowH;
    int m = (int) std::lround (mf);
    if (isBlackKey (m) && p.x >= (float) kBlackKeyW)
        m = mf > (float) m ? m + 1 : m - 1;
    return jlimit (0, 127, m);
}

void NoteRoll::pressKey (int midi)
{
    if (midi == pressedKey) return;
    pressedKey = midi;
    if (midi >= 0) proc.getNotePreview().noteOn (midi);
    else           proc.getNotePreview().noteOff();
    repaint (0, 0, kKeysW, getHeight());
}

Rectangle<float> NoteRoll::noteRect (const edit::Note& n, bool original) const
{
    const double s0 = (double) (original ? n.start : n.outStart());
    const double s1 = (double) (original ? n.end : n.outEnd());
    const float pitch = original ? n.center : n.targetPitch();
    const float x0 = xOfSample (s0), x1 = xOfSample (s1);
    const float h = jmax (6.0f, rowH * 0.78f);
    return { x0, yOfMidi (pitch) - h * 0.5f, jmax (2.0f, x1 - x0), h };
}

int NoteRoll::hitNote (Point<float> p) const
{
    const auto& notes = ve.getNotes();
    for (auto it = notes.rbegin(); it != notes.rend(); ++it)
        if (noteRect (*it, false).expanded (0.0f, 2.0f).contains (p))
            return it->id;
    return -1;
}

void NoteRoll::setSelection (std::vector<int> ids)
{
    std::sort (ids.begin(), ids.end());
    ids.erase (std::unique (ids.begin(), ids.end()), ids.end());
    if (ids == selection) return;
    selection = std::move (ids);
    if (onSelectionChanged) onSelectionChanged();
    repaint();
}

bool NoteRoll::isSelected (int id) const
{
    return std::binary_search (selection.begin(), selection.end(), id);
}

// Called ~30x a second. While the song plays only the playhead moves, so only
// the strips where it was and where it is now are redrawn - a full redraw of a
// long take every frame would starve the host's UI thread.
void NoteRoll::updatePlayhead()
{
    float x = -1.0f;
    if (ve.getStatus() == VocalEditor::Status::ready && ve.isHostPlaying())
    {
        const float px = xOfSample ((double) ve.getPlayheadTakeSample());
        if (px >= (float) kKeysW && px <= (float) getWidth())
            x = std::round (px);
    }
    if (x == playheadX)
        return;
    const auto old = getPlayheadRepaintArea();
    playheadX = x;
    if (! old.isEmpty()) repaint (old);
    const auto now = getPlayheadRepaintArea();
    if (! now.isEmpty()) repaint (now);
}

Rectangle<int> NoteRoll::getPlayheadRepaintArea() const
{
    if (playheadX < 0.0f) return {};
    return { (int) playheadX - 7, 0, 15, getHeight() }; // line + the triangle on top
}

void NoteRoll::refresh()
{
    curves = ve.getCurves();

    // Drop selected ids that no longer exist (undo of a split, new take, ...)
    std::vector<int> keep;
    for (int id : selection)
        for (const auto& n : ve.getNotes())
            if (n.id == id) { keep.push_back (id); break; }
    if (keep != selection)
        setSelection (keep);

    const bool has = ve.hasTake();
    if (has && ! hadTake)
        fitToTake();
    hadTake = has;
    repaint();
}

void NoteRoll::fitToTake()
{
    const double len = (double) ve.getTakeLength() / sr();
    const float w = (float) jmax (100, getWidth() - kKeysW - 16);
    pxPerSec = len > 0.0 ? jlimit (8.0, 3000.0, (double) w / len) : 120.0;
    viewStart = 0.0;

    std::vector<float> centers;
    for (const auto& n : ve.getNotes()) centers.push_back (n.targetPitch());
    const float mid = centers.empty() ? 60.0f : edit::median (centers);
    const float rows = (float) (getHeight() - kRulerH) / rowH;
    topMidi = mid + rows * 0.5f;
    clampView();
    repaint();
}

void NoteRoll::clampView()
{
    rowH = jlimit (kMinRowH, kMaxRowH, rowH);
    pxPerSec = jlimit (8.0, 3000.0, pxPerSec);
    const float rows = (float) (getHeight() - kRulerH) / rowH;
    topMidi = jlimit (24.0f + rows, 108.0f, topMidi);
    const double len = (double) ve.getTakeLength() / sr();
    const double visible = (double) (getWidth() - kKeysW) / pxPerSec;
    viewStart = jlimit (-0.5, jmax (0.0, len - visible * 0.5), viewStart);
}

void NoteRoll::zoomTime (float factor, float anchorX)
{
    const double anchorSec = (double) (anchorX - (float) kKeysW) / pxPerSec + viewStart;
    pxPerSec *= factor;
    clampView();
    viewStart = anchorSec - (double) (anchorX - (float) kKeysW) / pxPerSec;
    clampView();
    repaint();
}

void NoteRoll::zoomPitch (float factor)
{
    const float rows = (float) (getHeight() - kRulerH) / rowH;
    const float mid = topMidi - rows * 0.5f;
    rowH *= factor;
    clampView();
    topMidi = mid + (float) (getHeight() - kRulerH) / rowH * 0.5f;
    clampView();
    repaint();
}

// ---------------------------------------------------------------- painting
void NoteRoll::paint (Graphics& g)
{
    g.fillAll (theme::bg0);
    const auto roll = getLocalBounds().toFloat().withTrimmedLeft ((float) kKeysW).withTrimmedTop ((float) kRulerH);

    paintRows (g, roll);
    {
        Graphics::ScopedSaveState s (g);
        g.reduceClipRegion (roll.toNearestInt());
        paintNotes (g, roll);
        paintCurves (g, roll);
        if (drag == Drag::rubber)
        {
            g.setColour (theme::accent.withAlpha (0.12f));
            g.fillRect (rubber);
            g.setColour (theme::accentHi.withAlpha (0.7f));
            g.drawRect (rubber, 1.0f);
        }
    }
    paintRuler (g, roll);
    paintKeys (g);
    paintOverlay (g, roll);
}

void NoteRoll::paintRows (Graphics& g, Rectangle<float> roll)
{
    const int key = (int) proc.apvts.getRawParameterValue ("key")->load();
    const int scaleIdx = jlimit (0, scales::kNumScales - 1, (int) proc.apvts.getRawParameterValue ("scale")->load());
    const int mask = scales::kScales[scaleIdx].mask;

    const int hi = (int) std::ceil (topMidi) + 1;
    const int lo = (int) std::floor (topMidi - roll.getHeight() / rowH) - 1;
    for (int m = lo; m <= hi; ++m)
    {
        const float y0 = yOfMidi ((float) m + 0.5f);
        Colour c = isBlackKey (m) ? theme::bg0 : theme::bg1;
        if (mask != 0xFFF && scales::isAllowed (m, key, mask))
            c = c.interpolatedWith (theme::accentDeep, ((m - key) % 12 + 12) % 12 == 0 ? 0.26f : 0.13f);
        g.setColour (c);
        g.fillRect (roll.getX(), y0, roll.getWidth(), rowH);
        g.setColour (((m % 12) + 12) % 12 == 0 ? theme::border : theme::border.withAlpha (0.35f));
        g.drawHorizontalLine ((int) std::round (y0 + rowH), roll.getX(), roll.getRight());
    }
}

void NoteRoll::paintRuler (Graphics& g, Rectangle<float> roll)
{
    const auto bar = Rectangle<float> (roll.getX(), 0.0f, roll.getWidth(), (float) kRulerH);
    g.setColour (theme::panel);
    g.fillRect (bar);
    g.setColour (theme::border);
    g.drawHorizontalLine (kRulerH - 1, bar.getX(), bar.getRight());

    static const double steps[] = { 0.05, 0.1, 0.25, 0.5, 1.0, 2.0, 5.0, 10.0, 15.0, 30.0, 60.0 };
    double step = 60.0;
    for (double s : steps) if (s * pxPerSec >= 70.0) { step = s; break; }

    const double t0 = std::floor (viewStart / step) * step;
    const double t1 = viewStart + roll.getWidth() / pxPerSec;
    g.setFont (uiFont (10.5f));
    for (double t = t0; t <= t1 + step; t += step)
    {
        const float x = (float) kKeysW + (float) ((t - viewStart) * pxPerSec);
        if (x < roll.getX() - 1.0f) continue;
        g.setColour (theme::border.withAlpha (0.45f));
        g.drawVerticalLine ((int) x, roll.getY(), roll.getBottom());
        g.setColour (theme::textDim);
        g.drawVerticalLine ((int) x, (float) kRulerH - 8.0f, (float) kRulerH - 1.0f);
        g.drawText (timeLabel (jmax (0.0, t)), Rectangle<float> (x + 4.0f, 2.0f, 70.0f, (float) kRulerH - 6.0f),
                    Justification::centredLeft);
    }
}

void NoteRoll::paintKeys (Graphics& g)
{
    const auto strip = Rectangle<float> (0.0f, (float) kRulerH, (float) kKeysW, (float) getHeight() - kRulerH);
    g.setColour (theme::panel);
    g.fillRect (Rectangle<float> (0.0f, 0.0f, (float) kKeysW, (float) kRulerH));
    {
        Graphics::ScopedSaveState s (g);
        g.reduceClipRegion (strip.toNearestInt());
        g.setColour (Colour (0xffd9d2ee));
        g.fillRect (strip);
        const int hi = (int) std::ceil (topMidi) + 2;
        const int lo = (int) std::floor (topMidi - strip.getHeight() / rowH) - 2;

        // White keys, like a real keyboard: each one reaches halfway into the
        // black keys next to it (E-F and B-C meet at the row edge)
        for (int m = lo; m <= hi; ++m)
        {
            if (isBlackKey (m)) continue;
            const float top = isBlackKey (m + 1) ? yOfMidi ((float) m + 1.0f) : yOfMidi ((float) m + 0.5f);
            const float bottom = isBlackKey (m - 1) ? yOfMidi ((float) m - 1.0f) : yOfMidi ((float) m - 0.5f);
            if (m == pressedKey)
            {
                g.setColour (theme::accent);
                g.fillRect (0.0f, top, (float) kKeysW, bottom - top);
            }
            g.setColour (Colour (0xff3a3150));
            g.drawHorizontalLine ((int) std::round (bottom), 0.0f, (float) kKeysW);
            if (((m % 12) + 12) % 12 == 0 && rowH >= 9.0f)
            {
                g.setColour (m == pressedKey ? theme::text : theme::accentDeep);
                g.setFont (uiFont (jmin (11.0f, rowH - 1.0f), true));
                g.drawText (noteName (m), Rectangle<float> (2.0f, yOfMidi ((float) m + 0.5f), (float) kKeysW - 6.0f, rowH),
                            Justification::centredRight);
            }
        }

        // Black keys on top, from the left edge
        for (int m = lo; m <= hi; ++m)
        {
            if (! isBlackKey (m)) continue;
            const auto r = Rectangle<float> (0.0f, yOfMidi ((float) m + 0.5f), (float) kBlackKeyW, rowH).reduced (0.0f, 0.5f);
            g.setColour (m == pressedKey ? theme::accent : Colour (0xff100b1c));
            g.fillRect (r);
            g.setColour (Colour (0xff3a3150));
            g.drawRect (r, 1.0f);
        }
    }
    g.setColour (theme::border);
    g.drawVerticalLine (kKeysW - 1, 0.0f, (float) getHeight());
}

void NoteRoll::paintNotes (Graphics& g, Rectangle<float> roll)
{
    if (! ve.hasTake()) return;
    const auto track = ve.getTrack();
    const auto area = g.getClipBounds().toFloat().getIntersection (roll); // only what is being redrawn

    for (const auto& n : ve.getNotes())
    {
        const auto r = noteRect (n, false);
        const bool moved = std::abs (n.pitchOffset) > 0.001f || n.timeOffset != 0;
        const auto extent = moved ? r.getUnion (noteRect (n, true)) : r; // incl. the ghost
        if (extent.getRight() < area.getX() - 6.0f || extent.getX() > area.getRight() + 6.0f
            || extent.getBottom() < area.getY() - 6.0f || extent.getY() > area.getBottom() + 6.0f)
            continue;
        const bool sel = isSelected (n.id);

        // Ghost at the original position
        if (moved)
        {
            const auto o = noteRect (n, true);
            g.setColour (theme::accent.withAlpha (0.10f));
            g.fillRoundedRectangle (o, 3.0f);
            g.setColour (theme::accent.withAlpha (0.35f));
            const float dash[] = { 3.0f, 3.0f };
            Path outline, dashed;
            outline.addRoundedRectangle (o, 3.0f);
            PathStrokeType (1.0f).createDashedStroke (dashed, outline, dash, 2);
            g.fillPath (dashed);
            g.drawLine (o.getCentreX(), o.getCentreY(), r.getCentreX(), r.getCentreY(), 1.0f);
        }

        if (r.getWidth() < 8.0f)
        {
            // Zoomed far out: a plain bar (gradient, outline and badges wouldn't be visible anyway,
            // and drawing them for hundreds of notes makes every redraw slow)
            g.setColour ((sel ? theme::pink : theme::accent).withAlpha (n.muted ? 0.3f : 0.9f));
            g.fillRect (r);
            continue;
        }

        // Bar shaded by loudness (a blob, thicker where the note is louder)
        ColourGradient grad (sel ? theme::pink : theme::accent, r.getX(), r.getY(),
                             sel ? theme::accent : theme::accentDeep, r.getX(), r.getBottom(), false);
        g.setGradientFill (grad);
        g.setOpacity (sel ? 0.95f : 0.78f);
        g.fillRoundedRectangle (r, 4.0f);
        g.setOpacity (1.0f);
        if (n.muted)
        {
            // Muted: dimmed, with a line through it
            g.setColour (theme::bg0.withAlpha (0.6f));
            g.fillRoundedRectangle (r, 4.0f);
            g.setColour (theme::textDim);
            g.drawLine (r.getX() + 3.0f, r.getCentreY(), r.getRight() - 3.0f, r.getCentreY(), 1.5f);
        }

        if (track != nullptr && r.getWidth() > 6.0f)
        {
            // Loudness envelope inside the bar
            float peak = 1.0e-4f;
            const int fa = track->frameOf (n.start), fb = track->frameOf (n.end - 1);
            for (int f = fa; f <= fb; ++f) peak = jmax (peak, track->rms[(size_t) f]);
            Path env;
            bool started = false;
            const float step = jmax (1.0f, (float) (fb - fa + 1) / jmax (4.0f, r.getWidth() / 2.0f));
            for (float ff = (float) fa; ff <= (float) fb; ff += step)
            {
                const int f = (int) ff;
                const float x = xOfSample ((double) f * track->hop + (double) n.timeOffset);
                const float h = jlimit (0.0f, 1.0f, track->rms[(size_t) f] / peak) * r.getHeight() * 0.42f;
                if (! started) { env.startNewSubPath (x, r.getCentreY() - h); started = true; }
                else env.lineTo (x, r.getCentreY() - h);
            }
            for (float ff = (float) fb; ff >= (float) fa; ff -= step)
            {
                const int f = (int) ff;
                const float x = xOfSample ((double) f * track->hop + (double) n.timeOffset);
                const float h = jlimit (0.0f, 1.0f, track->rms[(size_t) f] / peak) * r.getHeight() * 0.42f;
                env.lineTo (x, r.getCentreY() + h);
            }
            env.closeSubPath();
            g.setColour (Colours::white.withAlpha (sel ? 0.30f : 0.18f));
            g.fillPath (env);
        }

        g.setColour (sel ? Colours::white : theme::accentHi.withAlpha (0.8f));
        g.drawRoundedRectangle (r.reduced (0.5f), 4.0f, sel ? 1.6f : 1.0f);

        // Edit badges: drift/vibrato/formant/gain
        if (r.getWidth() > 34.0f && rowH >= 10.0f)
        {
            String label = noteName ((int) std::lround (n.targetPitch()));
            const float cents = (n.targetPitch() - std::round (n.targetPitch())) * 100.0f;
            if (std::abs (cents) >= 5.0f) label << (cents > 0 ? " +" : " ") << (int) std::lround (cents);
            g.setColour (Colours::white.withAlpha (0.92f));
            g.setFont (uiFont (jmin (11.0f, r.getHeight() - 1.0f), true));
            g.drawText (label, r.reduced (5.0f, 0.0f), Justification::centredLeft, false);
        }
        if (n.driftCorrection > 0.001f || n.vibratoCorrection > 0.001f || std::abs (n.formant) > 0.01f
            || std::abs (n.gainDb) > 0.01f)
        {
            g.setColour (theme::pink);
            g.fillEllipse (r.getRight() - 7.0f, r.getY() - 3.0f, 6.0f, 6.0f);
        }
    }
}

void NoteRoll::paintCurves (Graphics& g, Rectangle<float> roll)
{
    const auto track = ve.getTrack();
    if (track == nullptr || track->numFrames() == 0) return;

    // Only the part being redrawn (e.g. the thin playhead strip), and at most
    // about one point per pixel: the cost no longer grows with the take length.
    const auto area = g.getClipBounds().toFloat().getIntersection (roll).expanded (4.0f, 0.0f);
    if (area.isEmpty()) return;
    const double hop = (double) track->hop;
    const double s0 = sampleAtX (area.getX()) - hop, s1 = sampleAtX (area.getRight()) + hop;
    const int f0 = jmax (0, (int) (s0 / hop)), f1 = jmin (track->numFrames() - 1, (int) (s1 / hop) + 1);

    // Original detected pitch (dim)
    Path orig;
    bool penDown = false;
    float lastX = 0.0f;
    for (int f = f0; f <= f1; ++f)
    {
        if (! track->voiced[(size_t) f]) { penDown = false; continue; }
        const float x = xOfSample ((double) f * hop);
        if (penDown && x - lastX < 1.0f) continue;
        const float y = yOfMidi (track->midi[(size_t) f]);
        if (! penDown) { orig.startNewSubPath (x, y); penDown = true; }
        else orig.lineTo (x, y);
        lastX = x;
    }
    g.setColour (theme::textDim.withAlpha (0.55f));
    g.strokePath (orig, PathStrokeType (1.1f));

    // Edited output pitch per note (bright), following timing moves
    const bool hasCurves = (int) curves.correction.size() == track->numFrames();
    Path out;
    for (const auto& n : ve.getNotes())
    {
        // Frames of this note that land inside the redrawn area (notes can be moved in time)
        const double shift = (double) n.timeOffset;
        const int fa = jmax (track->frameOf (n.start), (int) ((s0 - shift) / hop));
        const int fb = jmin (track->frameOf (n.end - 1), (int) ((s1 - shift) / hop) + 1, track->numFrames() - 1);
        if (fa > fb) continue;
        penDown = false;
        for (int f = jmax (0, fa); f <= fb; ++f)
        {
            if (! track->voiced[(size_t) f]) { penDown = false; continue; }
            const float x = xOfSample ((double) f * hop + shift);
            if (penDown && x - lastX < 1.0f && f != fb) continue;
            const float corr = hasCurves ? curves.correction[(size_t) f] : 0.0f;
            const float y = yOfMidi (track->midi[(size_t) f] + corr);
            if (! penDown) { out.startNewSubPath (x, y); penDown = true; }
            else out.lineTo (x, y);
            lastX = x;
        }
    }
    g.setColour (theme::accentHi.withAlpha (0.25f));
    g.strokePath (out, PathStrokeType (3.5f, PathStrokeType::curved, PathStrokeType::rounded));
    g.setColour (Colours::white.withAlpha (0.9f));
    g.strokePath (out, PathStrokeType (1.4f, PathStrokeType::curved, PathStrokeType::rounded));
}

void NoteRoll::paintOverlay (Graphics& g, Rectangle<float> roll)
{
    const auto st = ve.getStatus();

    // Playhead (at the position updatePlayhead() last asked to be redrawn)
    if (playheadX >= 0.0f)
    {
        const float x = playheadX;
        g.setColour (theme::pink);
        g.drawLine (x, 0.0f, x, (float) getHeight(), 1.5f);
        Path tri;
        tri.addTriangle (x - 5.0f, 0.0f, x + 5.0f, 0.0f, x, 7.0f);
        g.fillPath (tri);
    }

    // While dragging pitch: target note + cents next to the first selected note
    if (drag == Drag::pitch && st == VocalEditor::Status::ready)
    {
        for (const auto& n : ve.getNotes())
        {
            if (! isSelected (n.id)) continue;
            const float target = n.targetPitch();
            const int nearest = (int) std::lround (target);
            const int cents = (int) std::lround ((target - (float) nearest) * 100.0f);
            String label = noteName (nearest);
            if (cents != 0) label << (cents > 0 ? "  +" : "  ") << cents << " c";

            const auto r = noteRect (n, false);
            const float w = GlyphArrangement::getStringWidth (uiFont (12.0f, true), label) + 16.0f;
            auto box = Rectangle<float> (r.getX(), r.getY() - 24.0f, w, 20.0f);
            if (box.getY() < roll.getY()) box.setY (r.getBottom() + 4.0f);
            box.setX (jlimit (roll.getX() + 2.0f, jmax (roll.getX() + 2.0f, roll.getRight() - w - 2.0f), box.getX()));
            g.setColour (theme::bg0.withAlpha (0.92f));
            g.fillRoundedRectangle (box, 5.0f);
            g.setColour (theme::pink);
            g.drawRoundedRectangle (box, 5.0f, 1.0f);
            g.setColour (theme::text);
            g.setFont (uiFont (12.0f, true));
            g.drawText (label, box, Justification::centred);
            break;
        }
    }

    if (st == VocalEditor::Status::ready) return;

    auto box = roll.withSizeKeepingCentre (jmin (520.0f, roll.getWidth() - 40.0f), 150.0f);
    g.setColour (theme::panel.withAlpha (0.94f));
    g.fillRoundedRectangle (box, 12.0f);
    g.setColour (theme::border);
    g.drawRoundedRectangle (box, 12.0f, 1.2f);
    auto inner = box.reduced (22.0f, 18.0f);

    String title, body;
    if (st == VocalEditor::Status::empty && ve.isAutoRecord())
    {
        title = "AUTO REC is waiting";
        body = "Start recording in FL Studio (Record + Play). The take is captured automatically "
               "and the notes appear here when you stop FL.\nOr press REC to record by hand.";
    }
    else if (st == VocalEditor::Status::empty)
    {
        title = "No take yet";
        body = "1. Press REC (or turn on AUTO REC and record in FL Studio)\n"
               "2. Play your song in FL Studio (the vocal clip under this plugin)\n"
               "3. Press STOP - the notes appear here, ready to edit";
    }
    else if (st == VocalEditor::Status::recording && ve.isAutoSession())
    {
        title = "Recording with FL Studio...";
        body = "The take follows FL's recording. Stop FL when you're done - the notes appear here.";
    }
    else if (st == VocalEditor::Status::recording)
    {
        title = "Recording...";
        body = "Play the vocal in FL Studio now. Press STOP when the part has played through.";
    }
    else
    {
        title = "Analysing notes...";
        body = "Finding pitch and splitting the take into notes.";
    }

    g.setColour (st == VocalEditor::Status::recording ? theme::pink : theme::accentHi);
    g.setFont (uiFont (20.0f, true));
    g.drawText (title, inner.removeFromTop (30.0f), Justification::centredLeft);
    g.setColour (theme::text);
    g.setFont (uiFont (13.0f));
    g.drawFittedText (body, inner.removeFromTop (64.0f).toNearestInt(), Justification::topLeft, 4);

    if (st == VocalEditor::Status::analysing)
    {
        auto bar = inner.removeFromBottom (8.0f);
        g.setColour (theme::track);
        g.fillRoundedRectangle (bar, 4.0f);
        g.setColour (theme::accent);
        g.fillRoundedRectangle (bar.withWidth (bar.getWidth() * jlimit (0.02f, 1.0f, ve.getProgress())), 4.0f);
    }
}

// ---------------------------------------------------------------- mouse
void NoteRoll::mouseDown (const MouseEvent& e)
{
    grabKeyboardFocus();

    // Piano keys: play a reference tone (works with or without a take)
    if (e.position.x < (float) kKeysW && e.position.y >= (float) kRulerH)
    {
        drag = Drag::keys;
        pressKey (keyAt (e.position));
        return;
    }

    if (! ve.hasTake() || e.position.x < (float) kKeysW || e.position.y < (float) kRulerH)
        return;

    downPos = e.position;
    const int id = hitNote (e.position);
    const bool additive = e.mods.isShiftDown() || e.mods.isCommandDown();

    if (id >= 0)
    {
        if (additive)
        {
            auto s = selection;
            if (isSelected (id)) s.erase (std::remove (s.begin(), s.end(), id), s.end());
            else s.push_back (id);
            setSelection (s);
            drag = Drag::none;
            return;
        }
        if (! isSelected (id))
            setSelection ({ id });
        drag = Drag::pending;
        dragStartNotes = ve.getNotes();
    }
    else
    {
        rubberBase = additive ? selection : std::vector<int> {};
        if (! additive) setSelection ({});
        drag = Drag::rubber;
        rubber = Rectangle<float> (e.position, e.position);
    }
}

void NoteRoll::mouseDrag (const MouseEvent& e)
{
    if (drag == Drag::keys)
    {
        // Slide along the keys to play other notes
        pressKey (keyAt ({ jlimit (0.0f, (float) kKeysW - 1.0f, e.position.x), jmax ((float) kRulerH, e.position.y) }));
        return;
    }

    if (drag == Drag::rubber)
    {
        rubber = Rectangle<float> (downPos, e.position);
        auto s = rubberBase;
        for (const auto& n : ve.getNotes())
            if (noteRect (n, false).intersects (rubber)) s.push_back (n.id);
        setSelection (s);
        repaint();
        return;
    }

    const auto d = e.position - downPos;
    if (drag == Drag::pending)
    {
        if (d.getDistanceFromOrigin() < 4.0f) return;
        drag = std::abs (d.x) > std::abs (d.y) ? Drag::time : Drag::pitch;
        ve.beginLiveEdit();
    }
    if (drag != Drag::pitch && drag != Drag::time)
        return;

    auto v = dragStartNotes;
    const int64_t len = ve.getTakeLength();
    const bool fine = e.mods.isAltDown();
    const float speed = fine ? 0.25f : 1.0f; // Alt: free (no snapping) and 4x slower, for precise moves
    for (auto& n : v)
    {
        if (! isSelected (n.id)) continue;
        if (drag == Drag::pitch)
        {
            const float semis = -d.y / rowH * speed;
            float target = n.targetPitch() + semis;
            if (! fine) target = std::round (target); // snap to semitones
            n.pitchOffset = jlimit (-24.0f, 24.0f, target - n.center);
        }
        else if (drag == Drag::time)
        {
            int64_t off = n.timeOffset + (int64_t) std::llround ((double) d.x * speed / pxPerSec * sr());
            off = std::clamp<int64_t> (off, -n.start, len - n.end); // stay inside the take
            n.timeOffset = off;
        }
    }
    ve.setNotesLive (std::move (v));
}

void NoteRoll::mouseUp (const MouseEvent&)
{
    if (drag == Drag::pitch) ve.endLiveEdit ("Move pitch");
    else if (drag == Drag::time) ve.endLiveEdit ("Move timing");
    else if (drag == Drag::rubber) repaint();
    else if (drag == Drag::keys) pressKey (-1);
    drag = Drag::none;
}

void NoteRoll::mouseDoubleClick (const MouseEvent& e)
{
    if (e.position.x < (float) kKeysW) return; // fast clicks on the keys aren't splits
    const int id = hitNote (e.position);
    const auto track = ve.getTrack();
    if (id < 0 || track == nullptr) return;

    for (const auto& n : ve.getNotes())
        if (n.id == id)
        {
            const auto at = (int64_t) std::llround (sampleAtX (e.position.x)) - n.timeOffset;
            auto v = ve.getNotes();
            if (edit::splitNote (v, id, at, *track, ve.nextIdRef(), (int64_t) (0.04 * sr())))
            {
                ve.applyEdit (std::move (v), "Split note");
                setSelection ({ id });
            }
            break;
        }
}

void NoteRoll::mouseMove (const MouseEvent& e)
{
    const bool onKeys = e.position.x < (float) kKeysW && e.position.y >= (float) kRulerH;
    setMouseCursor (onKeys ? MouseCursor::PointingHandCursor
                           : hitNote (e.position) >= 0 ? MouseCursor::DraggingHandCursor : MouseCursor::NormalCursor);
}

void NoteRoll::mouseWheelMove (const MouseEvent& e, const MouseWheelDetails& w)
{
    if (e.mods.isCommandDown() || e.mods.isCtrlDown())
        zoomTime (std::pow (2.0f, w.deltaY * 2.0f), e.position.x);
    else if (e.mods.isAltDown())
        zoomPitch (std::pow (2.0f, w.deltaY * 2.0f));
    else
    {
        const double visible = (double) (getWidth() - kKeysW) / pxPerSec;
        if (e.mods.isShiftDown())
            viewStart -= (double) w.deltaY * visible * 0.3;
        else
        {
            topMidi += w.deltaY * 10.0f;
            viewStart -= (double) w.deltaX * visible * 0.3;
        }
        clampView();
        repaint();
    }
}

// ================================================================= component
NoteEditorComponent::NoteEditorComponent (AmethystTuneProcessor& p)
    : proc (p), ve (p.getVocalEditor()), roll (p, p.getVocalEditor())
{
    setWantsKeyboardFocus (true);

    recBtn.onClick = [this]
    {
        if (ve.getStatus() == VocalEditor::Status::recording) { ve.stopRecording(); return; }
        if (ve.hasTake())
            confirm ("Record a new take?", "This replaces the current take and all of its edits.", "Record",
                     [this] { ve.startRecording(); });
        else
            ve.startRecording();
    };
    recBtn.setTooltip ("Record the vocal while FL Studio plays, then STOP to get the notes");

    autoRecBtn.setClickingTogglesState (false);
    autoRecBtn.onClick = [this] { ve.setAutoRecord (! ve.isAutoRecord()); };
    autoRecBtn.setTooltip ("On: every time you record in FL Studio, the take is recorded here too and lines up "
                           "with FL's clip. Each new recording replaces the current take and its edits.");

    editBtn.setClickingTogglesState (false);
    editBtn.onClick = [this] { ve.setActive (! ve.isActive()); };
    editBtn.setTooltip ("On: the plugin plays the edited take in place of the live autotune");

    undoBtn.onClick = [this] { ve.undo(); };
    redoBtn.onClick = [this] { ve.redo(); };
    snapBtn.onClick = [this]
    {
        ve.applyEdit (VocalEditor::snapToScale (ve.getNotes(), roll.getSelection(), currentKey(), currentMask()),
                      "Snap to scale");
    };
    snapBtn.setTooltip ("Move the selected notes (or all notes) to the nearest note of the Key/Scale");

    for (auto* s : { &corrPitch, &corrDrift })
    {
        s->setSliderStyle (Slider::LinearBar);
        s->setRange (0.0, 100.0, 1.0);
        s->setTextValueSuffix (" %");
        s->setColour (Slider::trackColourId, theme::accentDeep.withAlpha (0.8f));
        s->setColour (Slider::backgroundColourId, theme::track);
        s->setColour (Slider::textBoxTextColourId, theme::text);
        s->setColour (Slider::textBoxOutlineColourId, Colours::transparentBlack);
        addAndMakeVisible (s);
    }
    corrPitch.setValue (100.0, dontSendNotification);
    corrDrift.setValue (50.0, dontSendNotification);
    corrPitch.setTooltip ("Correct All: how far each note moves to the scale");
    corrDrift.setTooltip ("Correct All: how much slow pitch drift inside notes is flattened");
    correctBtn.onClick = [this]
    {
        ve.applyEdit (VocalEditor::correctAll (ve.getNotes(), currentKey(), currentMask(),
                                               (float) corrPitch.getValue() * 0.01f, (float) corrDrift.getValue() * 0.01f),
                      "Correct all");
    };

    clearBtn.onClick = [this]
    {
        if (ve.getStatus() == VocalEditor::Status::empty) return;
        confirm ("Clear the take?", "The recording and all edits are removed (this can't be undone).", "Clear",
                 [this] { ve.clearTake(); });
    };
    zoomInBtn.onClick  = [this] { roll.zoomTime (1.5f, (float) roll.getWidth() * 0.5f); };
    zoomOutBtn.onClick = [this] { roll.zoomTime (1.0f / 1.5f, (float) roll.getWidth() * 0.5f); };
    fitBtn.onClick     = [this] { roll.fitToTake(); };

    // Inspector
    struct Spec { double lo, hi, step; const char* suffix; };
    const Spec specs[kNumFields] = {
        { -12.0, 12.0, 0.01, " st" }, { 0.0, 100.0, 1.0, " %" }, { 0.0, 100.0, 1.0, " %" },
        { -12.0, 12.0, 0.1, " st" }, { -24.0, 12.0, 0.1, " dB" }, { -500.0, 500.0, 1.0, " ms" } };
    static const char* names[kNumFields] = { "Move pitch", "Drift", "Vibrato", "Formant", "Gain", "Timing" };

    for (int i = 0; i < kNumFields; ++i)
    {
        auto& s = fields[i];
        s.setSliderStyle (Slider::LinearBar);
        s.setRange (specs[i].lo, specs[i].hi, specs[i].step);
        s.setTextValueSuffix (specs[i].suffix);
        s.setDoubleClickReturnValue (true, 0.0);
        s.setColour (Slider::trackColourId, theme::accent.withAlpha (0.55f));
        s.setColour (Slider::backgroundColourId, theme::track);
        s.setColour (Slider::textBoxTextColourId, theme::text);
        s.setColour (Slider::textBoxOutlineColourId, Colours::transparentBlack);
        s.onDragStart = [this] { inspectorDragging = true; ve.beginLiveEdit(); };
        s.onDragEnd   = [this, i] { inspectorDragging = false; ve.endLiveEdit (names[i]); };
        s.onValueChange = [this, i]
        {
            const double v = fields[i].getValue();
            const double rate = ve.getTakeSampleRate() > 0.0 ? ve.getTakeSampleRate() : 48000.0;
            const int64_t len = ve.getTakeLength();
            auto notes = withSelected ([i, v, rate, len] (edit::Note& n)
            {
                switch (i)
                {
                    case fPitch:   n.pitchOffset = (float) v; break;
                    case fDrift:   n.driftCorrection = (float) v * 0.01f; break;
                    case fVibrato: n.vibratoCorrection = (float) v * 0.01f; break;
                    case fFormant: n.formant = (float) v; break;
                    case fGain:    n.gainDb = (float) v; break;
                    case fTime:
                        n.timeOffset = std::clamp<int64_t> ((int64_t) std::llround (v * 0.001 * rate), -n.start, len - n.end);
                        break;
                    default: break;
                }
            });
            if (inspectorDragging) ve.setNotesLive (std::move (notes));
            else ve.applyEdit (std::move (notes), names[i]);
        };
        addAndMakeVisible (s);
    }
    fields[fDrift].setTooltip ("Flatten slow pitch drift inside the note");
    fields[fVibrato].setTooltip ("Straighten vibrato / fast wobble inside the note");
    splitBtn.onClick = [this] { splitSelected(); };
    splitBtn.setTooltip ("Split the selected notes in the middle (or double-click a note to split it there)");
    muteBtn.onClick = [this] { toggleMuteSelected(); };
    muteBtn.setTooltip ("Silence the selected notes, e.g. a breath (click again to un-mute)");
    deleteBtn.onClick = [this] { deleteSelected(); };
    deleteBtn.setTooltip ("Remove the selected notes (Delete). That part then plays exactly as recorded, "
                          "with no tuning or edits");
    mergeBtn.onClick = [this] { mergeSelected(); };
    mergeBtn.setTooltip ("Merge the selected neighbouring notes into one (M). The merged note keeps the first note's pitch");
    resetBtn.onClick = [this]
    {
        editSelected ([] (edit::Note& n)
        {
            n.pitchOffset = n.driftCorrection = n.vibratoCorrection = n.formant = n.gainDb = 0.0f;
            n.timeOffset = 0;
            n.muted = false;
        }, "Reset notes");
    };

    for (Component* c : std::initializer_list<Component*> {
             &recBtn, &autoRecBtn, &editBtn, &undoBtn, &redoBtn, &snapBtn, &correctBtn, &clearBtn,
             &zoomInBtn, &zoomOutBtn, &fitBtn, &splitBtn, &mergeBtn, &muteBtn, &deleteBtn, &resetBtn, &roll })
        addAndMakeVisible (c);

    roll.onSelectionChanged = [this] { updateInspector(); };
    ve.addChangeListener (this);
    roll.refresh();
    updateButtons();
    updateInspector();
    startTimerHz (30);
}

NoteEditorComponent::~NoteEditorComponent()
{
    stopTimer();
    ve.removeChangeListener (this);
}

int NoteEditorComponent::currentKey() const
{
    return jlimit (0, 11, (int) proc.apvts.getRawParameterValue ("key")->load());
}

int NoteEditorComponent::currentMask() const
{
    return scales::kScales[jlimit (0, scales::kNumScales - 1, (int) proc.apvts.getRawParameterValue ("scale")->load())].mask;
}

std::vector<edit::Note> NoteEditorComponent::withSelected (const std::function<void (edit::Note&)>& fn) const
{
    auto v = ve.getNotes();
    for (auto& n : v)
        if (roll.isSelected (n.id)) fn (n);
    return v;
}

void NoteEditorComponent::editSelected (const std::function<void (edit::Note&)>& fn, const String& name)
{
    if (roll.getSelection().empty()) return;
    ve.applyEdit (withSelected (fn), name);
}

void NoteEditorComponent::splitSelected()
{
    const auto track = ve.getTrack();
    if (track == nullptr) return;
    auto v = ve.getNotes();
    const auto minLen = (int64_t) (0.04 * (ve.getTakeSampleRate() > 0.0 ? ve.getTakeSampleRate() : 48000.0));
    bool any = false;
    for (int id : roll.getSelection())
        for (const auto& n : std::vector<edit::Note> (v))
            if (n.id == id)
            {
                any |= edit::splitNote (v, id, n.start + n.length() / 2, *track, ve.nextIdRef(), minLen);
                break;
            }
    if (any) ve.applyEdit (std::move (v), "Split note");
}

void NoteEditorComponent::deleteSelected()
{
    const auto sel = roll.getSelection();
    if (sel.empty() || ! ve.hasTake()) return;
    auto v = ve.getNotes();
    const auto before = v.size();
    v.erase (std::remove_if (v.begin(), v.end(), [&] (const edit::Note& n)
             { return std::find (sel.begin(), sel.end(), n.id) != sel.end(); }), v.end());
    if (v.size() == before) return;
    roll.setSelection ({});
    ve.applyEdit (std::move (v), sel.size() == 1 ? "Delete note" : "Delete notes");
}

void NoteEditorComponent::toggleMuteSelected()
{
    if (roll.getSelection().empty()) return;
    bool allMuted = true;
    for (const auto& n : ve.getNotes())
        if (roll.isSelected (n.id) && ! n.muted) { allMuted = false; break; }
    const bool mute = ! allMuted;
    editSelected ([mute] (edit::Note& n) { n.muted = mute; }, mute ? "Mute notes" : "Unmute notes");
}

void NoteEditorComponent::mergeSelected()
{
    const auto track = ve.getTrack();
    const auto sel = roll.getSelection();
    if (track == nullptr || sel.size() < 2) return;
    auto v = ve.getNotes();
    if (edit::mergeNotes (v, sel, *track))
    {
        ve.applyEdit (std::move (v), "Merge notes");
        // The merged note keeps the first note's id; select it
        for (const auto& n : ve.getNotes())
            if (std::find (sel.begin(), sel.end(), n.id) != sel.end()) { roll.setSelection ({ n.id }); break; }
    }
    else
    {
        AlertWindow::showAsync (MessageBoxOptions::makeOptionsOk (
                                    MessageBoxIconType::InfoIcon, "Can't merge these notes",
                                    "Select two or more notes that are next to each other, with no other note in between.",
                                    "OK", this),
                                nullptr);
    }
}

void NoteEditorComponent::confirm (const String& title, const String& message, const String& okText,
                                   std::function<void()> onOk)
{
    auto options = MessageBoxOptions::makeOptionsOkCancel (MessageBoxIconType::WarningIcon, title, message,
                                                           okText, "Cancel", this);
    SafePointer<NoteEditorComponent> safe (this);
    AlertWindow::showAsync (options, [safe, onOk] (int result)
    {
        if (safe != nullptr && result == 1 && onOk) onOk();
    });
}

void NoteEditorComponent::changeListenerCallback (ChangeBroadcaster*)
{
    roll.refresh();
    updateButtons();
    if (! inspectorDragging) updateInspector();
}

void NoteEditorComponent::timerCallback()
{
    updateButtons();
    const auto st = ve.getStatus();
    if (st != VocalEditor::Status::ready)
    {
        roll.repaint(); // recording / analysing progress overlay
        repaint (statusArea);
    }
    else if (ve.isHostPlaying() || ve.isRenderPending())
    {
        repaint (statusArea);
    }
    roll.updatePlayhead(); // while playing, only the playhead strip is redrawn
}

String NoteEditorComponent::statusText() const
{
    switch (ve.getStatus())
    {
        case VocalEditor::Status::empty:     return ve.isAutoRecord() ? "AUTO REC waiting for FL to record"
                                                                      : "No take - press REC";
        case VocalEditor::Status::recording: return ve.isAutoSession() ? "Recording with FL - stop FL to finish"
                                                                        : "Recording - play the song in FL";
        case VocalEditor::Status::analysing: return "Analysing " + String (roundToInt (ve.getProgress() * 100.0f)) + " %";
        case VocalEditor::Status::ready:     break;
    }
    if (ve.sampleRateMismatch())
        return "Take is " + String (roundToInt (ve.getTakeSampleRate())) + " Hz - change FL back to it to hear edits";
    String s = String ((int) ve.getNotes().size()) + " notes";
    if (ve.isRenderPending()) s << "  -  rendering...";
    else if (! ve.isActive()) s << "  -  EDIT is off (live autotune)";
    if (ve.isAutoRecord()) s << "  -  AUTO REC on";
    return s;
}

void NoteEditorComponent::updateButtons()
{
    const auto st = ve.getStatus();
    const bool ready = st == VocalEditor::Status::ready;
    recBtn.setButtonText (st == VocalEditor::Status::recording ? "STOP" : "REC");
    recBtn.setToggleState (st == VocalEditor::Status::recording, dontSendNotification);
    recBtn.setEnabled (st != VocalEditor::Status::analysing);
    autoRecBtn.setToggleState (ve.isAutoRecord(), dontSendNotification);
    editBtn.setToggleState (ve.isActive(), dontSendNotification);
    editBtn.setEnabled (ready);
    undoBtn.setEnabled (ready && ve.canUndo());
    redoBtn.setEnabled (ready && ve.canRedo());
    for (auto* b : { &snapBtn, &correctBtn, &zoomInBtn, &zoomOutBtn, &fitBtn })
        b->setEnabled (ready);
    clearBtn.setEnabled (st != VocalEditor::Status::empty && st != VocalEditor::Status::recording);
}

void NoteEditorComponent::updateInspector()
{
    const edit::Note* first = nullptr;
    for (const auto& n : ve.getNotes())
        if (roll.isSelected (n.id)) { first = &n; break; }

    const bool on = first != nullptr && ve.hasTake();
    for (auto& s : fields) s.setEnabled (on);
    splitBtn.setEnabled (on);
    mergeBtn.setEnabled (on && roll.getSelection().size() >= 2);
    muteBtn.setEnabled (on);
    deleteBtn.setEnabled (on);
    {
        bool allMuted = on;
        for (const auto& n : ve.getNotes())
            if (roll.isSelected (n.id) && ! n.muted) { allMuted = false; break; }
        muteBtn.setButtonText (allMuted ? "UNMUTE" : "MUTE");
    }
    resetBtn.setEnabled (on);
    if (! on) { repaint (inspectorArea); return; }

    const double rate = ve.getTakeSampleRate() > 0.0 ? ve.getTakeSampleRate() : 48000.0;
    fields[fPitch].setValue (first->pitchOffset, dontSendNotification);
    fields[fDrift].setValue (first->driftCorrection * 100.0f, dontSendNotification);
    fields[fVibrato].setValue (first->vibratoCorrection * 100.0f, dontSendNotification);
    fields[fFormant].setValue (first->formant, dontSendNotification);
    fields[fGain].setValue (first->gainDb, dontSendNotification);
    fields[fTime].setValue ((double) first->timeOffset / rate * 1000.0, dontSendNotification);
    repaint (inspectorArea);
}

bool NoteEditorComponent::keyPressed (const KeyPress& k)
{
    const auto mods = k.getModifiers();
    const int code = k.getKeyCode();

    if (mods.isCommandDown() && (code == 'Z' || code == 'z'))
    {
        if (mods.isShiftDown()) ve.redo(); else ve.undo();
        return true;
    }
    if (mods.isCommandDown() && (code == 'Y' || code == 'y')) { ve.redo(); return true; }
    if (mods.isCommandDown() && (code == 'A' || code == 'a'))
    {
        std::vector<int> all;
        for (const auto& n : ve.getNotes()) all.push_back (n.id);
        roll.setSelection (all);
        return true;
    }
    if (! mods.isAnyModifierKeyDown() && (code == 'S' || code == 's')) { snapBtn.triggerClick(); return true; }
    if (! mods.isAnyModifierKeyDown() && (code == 'M' || code == 'm')) { mergeSelected(); return true; }
    if (code == KeyPress::escapeKey) { roll.setSelection ({}); return true; }
    if (code == KeyPress::backspaceKey || code == KeyPress::deleteKey) { deleteSelected(); return true; }
    if (! mods.isAnyModifierKeyDown() && (code == 'R' || code == 'r')) { resetBtn.triggerClick(); return true; }

    if (code == KeyPress::upKey || code == KeyPress::downKey)
    {
        const float step = (mods.isAltDown() ? 0.1f : 1.0f) * (code == KeyPress::upKey ? 1.0f : -1.0f);
        editSelected ([step] (edit::Note& n) { n.pitchOffset = jlimit (-24.0f, 24.0f, n.pitchOffset + step); },
                      "Nudge pitch");
        return true;
    }
    if (code == KeyPress::leftKey || code == KeyPress::rightKey)
    {
        const double rate = ve.getTakeSampleRate() > 0.0 ? ve.getTakeSampleRate() : 48000.0;
        const auto step = (int64_t) ((mods.isAltDown() ? 0.002 : 0.010) * rate) * (code == KeyPress::rightKey ? 1 : -1);
        const int64_t len = ve.getTakeLength();
        editSelected ([step, len] (edit::Note& n)
        { n.timeOffset = std::clamp<int64_t> (n.timeOffset + step, -n.start, len - n.end); }, "Nudge timing");
        return true;
    }
    return false;
}

void NoteEditorComponent::paint (Graphics& g)
{
    g.fillAll (theme::bg1);

    // Toolbar
    g.setColour (theme::panel);
    g.fillRect (toolbarArea);
    g.setColour (theme::border);
    g.drawHorizontalLine (toolbarArea.getBottom() - 1, 0.0f, (float) getWidth());

    g.setFont (uiFont (10.0f, true));
    g.setColour (theme::textDim);
    g.drawText ("PITCH", corrPitch.getBounds().translated (0, -14).withHeight (12), Justification::centredLeft);
    g.drawText ("DRIFT", corrDrift.getBounds().translated (0, -14).withHeight (12), Justification::centredLeft);

    // Status (recording blinks)
    const auto st = ve.getStatus();
    auto sa = statusArea.toFloat();
    if (st == VocalEditor::Status::recording)
    {
        const bool lit = (Time::getMillisecondCounter() / 400) % 2 == 0;
        g.setColour (lit ? Colour (0xffff4d8d) : Colour (0xff5a2340));
        g.fillEllipse (sa.removeFromLeft (14.0f).withSizeKeepingCentre (10.0f, 10.0f));
        sa.removeFromLeft (6.0f);
    }
    g.setColour (ve.sampleRateMismatch() ? theme::pink : theme::text);
    g.setFont (uiFont (12.5f, true));
    g.drawFittedText (statusText(), sa.toNearestInt(), Justification::centredLeft, 2);

    // Inspector
    g.setColour (theme::panel);
    g.fillRect (inspectorArea);
    g.setColour (theme::border);
    g.drawHorizontalLine (inspectorArea.getY(), 0.0f, (float) getWidth());

    static const char* labels[kNumFields] = { "PITCH", "DRIFT", "VIBRATO", "FORMANT", "GAIN", "TIMING" };
    g.setFont (uiFont (10.5f, true));
    for (int i = 0; i < kNumFields; ++i)
    {
        g.setColour (fields[i].isEnabled() ? theme::textDim : theme::textDim.withAlpha (0.4f));
        g.drawText (labels[i], fields[i].getBounds().translated (0, -16).withHeight (14), Justification::centredLeft);
    }

    const auto sel = roll.getSelection().size();
    g.setColour (theme::accentHi);
    g.setFont (uiFont (12.0f, true));
    auto title = inspectorArea.reduced (16, 10).removeFromLeft (150);
    g.drawText ("NOTE INSPECTOR", title.removeFromTop (18), Justification::centredLeft);
    g.setColour (theme::textDim);
    g.setFont (uiFont (11.5f));
    g.drawText (sel == 0 ? String ("select notes to edit")
                         : (sel == 1 ? String ("1 note selected") : String ((int) sel) + " notes selected"),
                title.removeFromTop (18), Justification::centredLeft);
}

void NoteEditorComponent::resized()
{
    auto area = getLocalBounds();
    toolbarArea = area.removeFromTop (56);
    inspectorArea = area.removeFromBottom (74);
    roll.setBounds (area);

    auto t = toolbarArea.reduced (12, 12);
    recBtn.setBounds (t.removeFromLeft (72));
    t.removeFromLeft (6);
    autoRecBtn.setBounds (t.removeFromLeft (92));
    t.removeFromLeft (6);
    editBtn.setBounds (t.removeFromLeft (84));
    t.removeFromLeft (14);
    undoBtn.setBounds (t.removeFromLeft (62));
    t.removeFromLeft (4);
    redoBtn.setBounds (t.removeFromLeft (62));
    t.removeFromLeft (14);
    snapBtn.setBounds (t.removeFromLeft (124));
    t.removeFromLeft (16);

    correctArea = t.removeFromLeft (300);
    {
        auto c = correctArea;
        corrPitch.setBounds (c.removeFromLeft (86).withTrimmedTop (8));
        c.removeFromLeft (6);
        corrDrift.setBounds (c.removeFromLeft (86).withTrimmedTop (8));
        c.removeFromLeft (8);
        correctBtn.setBounds (c);
    }

    clearBtn.setBounds (t.removeFromRight (62));
    t.removeFromRight (12);
    fitBtn.setBounds (t.removeFromRight (42));
    t.removeFromRight (4);
    zoomInBtn.setBounds (t.removeFromRight (30));
    t.removeFromRight (4);
    zoomOutBtn.setBounds (t.removeFromRight (30));
    t.removeFromRight (14);
    t.removeFromLeft (14);
    statusArea = t;

    auto ins = inspectorArea.reduced (16, 12).withTrimmedLeft (160);
    resetBtn.setBounds (ins.removeFromRight (70).withTrimmedTop (16));
    ins.removeFromRight (6);
    splitBtn.setBounds (ins.removeFromRight (70).withTrimmedTop (16));
    ins.removeFromRight (6);
    mergeBtn.setBounds (ins.removeFromRight (74).withTrimmedTop (16));
    ins.removeFromRight (6);
    muteBtn.setBounds (ins.removeFromRight (78).withTrimmedTop (16));
    ins.removeFromRight (6);
    deleteBtn.setBounds (ins.removeFromRight (74).withTrimmedTop (16));
    ins.removeFromRight (16);
    const int w = ins.getWidth() / kNumFields;
    for (auto& s : fields)
        s.setBounds (ins.removeFromLeft (w).withTrimmedTop (16).reduced (5, 2));
}

// ================================================================= window
NoteEditorWindow::NoteEditorWindow (AmethystTuneProcessor& p, LookAndFeel& lnf)
    : DocumentWindow ("WRPD Tune - Note Editor", theme::bg0, DocumentWindow::closeButton | DocumentWindow::minimiseButton)
{
    setLookAndFeel (&lnf);
    setUsingNativeTitleBar (true);
    setContentOwned (new NoteEditorComponent (p), false);
    setResizable (true, false);
    setResizeLimits (1100, 560, 4000, 3000);
    centreWithSize (1340, 800);
}

NoteEditorWindow::~NoteEditorWindow()
{
    clearContentComponent();
    setLookAndFeel (nullptr);
}
