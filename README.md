# WRPD Tune

A real-time vocal pitch-correction plugin with a dark purple UI and rap/trap vocal presets.
It builds as **AU + VST3** for macOS (Apple Silicon and Intel), so it works in FL Studio for Mac.

## Features
- **Pitch correction**: YIN pitch detection with formant-preserving PSOLA pitch shifting
- **Key + Scale**: 28 scales: Chromatic, Major, Minor, Harmonic/Melodic Minor, Pentatonics, Blues, Major Blues, all modes,
  Phrygian Dominant, Hungarian Minor, Double Harmonic, Japanese, Hirajoshi, Whole Tone, Diminished, triads, Root + 5th and more
- **Retune Speed**: 0 ms is the hard robotic snap; higher values sound more natural
- **Humanize**: slows correction on held notes so they keep natural movement
- **Flex**: leaves the voice alone while it slides, scoops or bends between notes, so it stays natural.
  Steady notes are always moved to the key, also notes that are not in the scale
  (0% = always correct, higher = more natural)
- **Consonant Protect**: S/SH/T/F sounds and breaths skip pitch correction and pass through clean,
  so you don't get the "warbly S" artifact. The light under the note readout shows when it's active.
  It turns off automatically when Pitch is shifted (adlib presets).
- **Auto Key**: listens to your beat on the sidechain input and sets **Key** + **Scale** for you.
  - **AUTO** (default) keeps detecting and updates the key on its own. **MANUAL** keeps your own key.
    Changing Key or Scale by hand switches to Manual automatically, so detection never overrides you.
  - **RE-DETECT** forgets what it heard and starts over.
  - In Auto the panel shows the detected key, confidence %, status (Listening... / Detected), the
    runner-up key ("alt", often the relative major/minor; click it to use that key) and a light showing whether the sidechain has signal.
    In Manual it shows your own Key + Scale, plus a "beat:" button with the key it hears in the beat (click to use it).
    With no beat on the sidechain it analyses the vocal instead ("VOCAL IN").
  - The detected key and mode are saved with your project.
- **Hover help**: hover over any knob, its name or a box in the main window to see what it does
- **Amount, Formant, Pitch (±12 st), Mix, Output**. With Pitch at 0, Mix scales the correction (no gurgly
  dry/wet phasing); with Pitch shifted it layers the shifted voice over the dry one
- **Safety guard**: bad input (NaN/Inf) is cleaned, and if the output ever runs away the plugin mutes,
  resets and fades back in instead of producing loud noise
- **Vocal FX**: Doubler, Drive (saturation), tempo-synced ping-pong Delay, Reverb
- Live pitch graph (input vs. tuned) and a note/cents readout
- **Note editor** (EDIT NOTES button): record the vocal once, then fix it note by note in a piano roll (see below)
- **LOW LATENCY** button: cuts the latency from ~50 ms to ~28 ms for recording through the plugin live.
  The pitch tracker then goes down to 80 Hz instead of 70 Hz (very deep voices may track less reliably)

## Presets
Natural Polish · Travis Scott Style · Lil Uzi Vert Style · Playboi Carti Style (Baby) · Future Style ·
Young Thug Style · Don Toliver Style · Gunna Style · Lil Baby Style · Juice WRLD Style · Yeat Style ·
Ken Carson Style · 21 Savage Style · 808s Robot · Pitched-Down Adlib · Chipmunk Adlib

Everyday: Transparent Fix · Rap Verse (Subtle) · Pop Lead · R&B Smooth · Melodic Rap · Trap Hook (Hard) · Drill ·
Rage / Emo · Afrobeats · Backing Vocals (Wide) · Vocal Stack / Double · Octave Up Layer · Octave Down Layer ·
Demon Voice · Whisper / Breathy

Presets don't change **Key/Scale**. Set those to match your beat. The artist presets are "in the style of"
starting points. They aren't official settings and aren't affiliated with any artist.

## Build on your Mac
1. Install the Xcode command line tools: `xcode-select --install`
2. Install CMake: `brew install cmake` (get Homebrew from https://brew.sh)
3. In this folder, run:
   ```bash
   chmod +x build-mac.sh
   ./build-mac.sh
   ```
   The first build downloads JUCE and takes a few minutes. The plugins install automatically to
   `~/Library/Audio/Plug-Ins/VST3` and `~/Library/Audio/Plug-Ins/Components`.

### Or build in the cloud (no Mac setup)
Push this folder to a GitHub repo. The workflow in `.github/workflows/build-mac.yml` builds the plugin.
Download `WRPD-Tune-mac.zip` from the run's **Artifacts**, unzip it, and copy:
- `WRPD Tune.vst3` to `~/Library/Audio/Plug-Ins/VST3/`
- `WRPD Tune.component` to `~/Library/Audio/Plug-Ins/Components/`

macOS quarantines downloaded plugins. Run this once in Terminal after copying:
```bash
xattr -dr com.apple.quarantine ~/Library/Audio/Plug-Ins/VST3/"WRPD Tune.vst3" ~/Library/Audio/Plug-Ins/Components/"WRPD Tune.component"
```

## Route the beat to the sidechain in FL Studio (for Auto Key)
1. Put the vocal on its own mixer track (for example Insert 1) with WRPD Tune on it, and the beat on
   another mixer track (for example Insert 2).
2. Select the **beat** track in the mixer. On the **vocal** track, right-click the routing arrow at the bottom
   and choose **Sidechain to this track**. The beat still plays to the Master as normal.
3. Open WRPD Tune and click the plugin wrapper's **gear icon**, then the **Processing** tab. Under
   **Connections**, the plugin's **Sidechain** input (inputs 3-4) is listed. Set its input port to the beat
   track (Insert 2).
4. Press play. The SIDECHAIN light in the Auto Key panel turns on, and after about one loop the key is set.

If the sidechain isn't routed (or is silent for over 2 s), the plugin analyses the vocal instead.
Use the VST3 version for sidechain in FL Studio.

## Note editor (EDIT NOTES)
A separate, resizable window for careful note-by-note editing, in the plugin's own purple look.
It works by **recording** the vocal once (capture/transfer), so it works in FL Studio on Mac without
any special host support.

1. Put WRPD Tune on the vocal mixer track and click **EDIT NOTES**.
2. Press **REC**, then play the song in FL from just before the vocal starts. Let the part play through.
   Or turn on **AUTO REC**: every time you record in FL (Record + Play), the take is recorded here too,
   lines up with FL's new clip, and is finished when you stop FL. Each new recording replaces the take.
3. Press **STOP**. The take is analysed (a few seconds) and the notes appear as purple bars, with the
   sung pitch drawn as a dim line and the edited pitch as a bright line.
4. Edit, with **EDIT ON** lit. When you play the song, the plugin plays the edited vocal in place of the
   live autotune, in sync with the timeline. Turn EDIT ON off to compare with the live autotune.

| Tool | How |
|------|-----|
| Move pitch | Drag a note up/down (snaps to semitones; hold **Alt** for free, 4x slower movement), or the arrow keys. A label shows the target note and cents while dragging |
| Hear a note | Click a piano key on the left (or drag along the keys) to hear a reference tone |
| Snap to scale | **SNAP TO SCALE** or **S** - uses Key + Scale (including Auto Key). Selected notes, or all |
| Correct All | Pitch % (how far notes move to the scale) + Drift %, then **CORRECT ALL** |
| Drift / Vibrato | Inspector: flatten slow pitch drift, straighten vibrato (0-100 %) per note |
| Split | Double-click a note where you want the cut, or **SPLIT** (cuts selected notes in the middle) |
| Merge | Select neighbouring notes, then **MERGE** or **M**. The merged note keeps the first note's pitch |
| Mute / Delete | **MUTE** silences the selected notes (click again to unmute). **DELETE**, Delete or Backspace removes the note box, so that part plays exactly as recorded |
| Timing | Drag a note left/right, the left/right arrows, or the Timing field |
| Formant / Gain | Inspector, per note |
| Undo / Redo | **UNDO**/**REDO**, Cmd+Z / Shift+Cmd+Z. A whole drag is one step |
| Select | Click, Shift-click, drag a box, Cmd+A. Esc deselects, **R** or **RESET** resets the selected notes |
| Navigate | Wheel scrolls pitch, Shift+wheel scrolls time, Cmd/Ctrl+wheel zooms time, Alt+wheel or the **+ / -** buttons above the keys zoom pitch (taller rows), **FIT** |

- Edits are rendered offline at full quality (PSOLA pitch/formant). Unedited parts stay bit-identical to
  what you sang.
- The take (as FLAC, mono) and all edits are **saved with the FL project**. One take per plugin instance,
  up to 6 minutes. REC again to replace it, CLEAR to remove it.
- Keep the project at the same sample rate as when you recorded; otherwise the editor shows a warning
  and plays the live autotune until you switch back.
- Outside the recorded take, the plugin keeps working as a normal live autotune. The Vocal FX section is
  applied to the edited vocal too.
- The playhead and recording need the host transport (FL Studio), not the standalone app.

## Use it in FL Studio
1. **Options → Manage plugins → Find more plugins**, then mark **WRPD Tune** as a favorite.
2. Put it on your vocal mixer track as an effect.
3. Set **Key** and **Scale** to match your beat, then pick a preset.
4. Use a mono or stereo vocal. The plugin reports ~50 ms latency (~28 ms with LOW LATENCY), and FL compensates for it automatically.
   For recording through it live, keep FL's buffer low. Turn on **LOW LATENCY** to make the delay smaller.
