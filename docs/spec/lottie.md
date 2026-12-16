# Lottie graphics (Phase 15.8)

Media Composer 2026.12 plays Lottie animations through a Lottie effect (2026.12 FX Guide p.219-220; What's New 2026.12
p.19-20): "Lottie animations can be imported and edited using the Lottie Effect. Lottie animations use .json files to
store animation data and can include editable text and animation parameters." 15.8 is in three parts (ROADMAP): the
renderer (15.8a), the effect and its Select Lottie Animation window (15.8b), and the Lottie Editor (15.8c).

## The renderer (15.8a)

Code: ThorVG 1.1.4 in `third_party/thorvg` (target `lumenis::thorvg`; its README lists the subset), `src/media/lottie.*`.

* ThorVG (MIT) draws Lottie's JSON with its CPU renderer. We build its Lottie loader, fonts (for text layers) and the
  PNG, JPEG and raw image loaders (for images inside animations), without its JavaScript engine for Lottie expressions:
  an animation with expressions plays them as their values without the expression (ours).
* `media::lottieInfo` reads an animation's size, frame rate, length in frames, duration and name; `lottieFrame` draws a
  frame at any size, premultiplied ARGB on transparency. "Because Lottie graphics are resolution independent, they can be
  scaled and reused across different project formats while maintaining image quality" (What's New p.20): the effect
  draws each frame at the project's raster (15.8b), not a picture of the animation's own size scaled.
* The last four animations stay loaded, each with a canvas of its own (ThorVG keeps a picture's render state with the
  canvas it was first drawn on); calls are made one at a time under one lock.
* Fuzz target `lottie` (`fuzz/target_lottie.cpp`): `lottieInfo` on arbitrary bytes, and an animation that reads must
  draw; text layers are read and changed (no system fonts looked at); its seeds are our own small animations, one with a
  text layer.

## The effect (15.8b)

Code: `src/model/lottie_effect.*`, `src/media/lottie_effect.cpp` (`media::lottiePicture` from the compositor),
`src/ui/lottie_dialogs.*` (`LottieBrowser`), the Effect Editor's Lottie buttons, `MainWindow::lottieAction`.

* "Apply the Lottie Effect to a clip in the Timeline. Open the Effect Editor. Click Select Lottie File ... Click Load. The
  Lottie animation is loaded into the effect and appears in the sequence" (2026.12 FX Guide p.219). The effect is in the
  Effect Palette's Generator category (ours: the guide does not name one), with the categories pictured on What's New
  p.19: Lottie Effect (Select Lottie File), Lottie Animation (Start Frame, Playback Speed (%), Repeat Count, Edit Lottie),
  Transform (Position X/Y, Center X/Y, Scale X/Y, Uniform Scale, Rotation), Blend Mode and Opacity. The ranges the
  picture does not show are ours (`"ours"` in effect_parameters.json).
* The animation's JSON is kept in the effect (`model::kLottieDataKey`) with its file and name, so a sequence plays it
  wherever the file goes; loading it is one undo step (`EffectEditor::setLottieAnimation`). The file's name is shown
  beside Select Lottie File; Edit Lottie is dimmed until an animation is loaded.
* Timing (ours: the guide names the controls only): `model::lottieFrameAt` starts at Start Frame, plays at Playback Speed
  (%) of the animation's own rate against the sequence's (`Composition::rate`), Repeat Count times, then holds its last
  frame.
* The picture: the animation is fitted inside the frame at the project's raster, then moved (Position as a percentage
  of the frame, Y up), turned about Center (clockwise), scaled, and laid over the clip with the Blend Mode (Normal,
  Multiply, Screen, Overlay, Darken, Lighten, Add) at Opacity. Everything but the menus keyframes, so renders and exports
  take it as any effect.
* The Select Lottie Animation window (What's New p.19's picture): Search, Path and Browse, a thumbnail of each animation
  in the folder with "6.00s · 180 fr · 30 fps", Size, Scrub, Play, Refresh, Load and Cancel. Files that do not read as
  Lottie are left out; a double-click loads; the folder is remembered for the session.

## The Lottie Editor (15.8c)

Code: `src/media/lottie_text.cpp` (`media::lottieTextLayers`, `withLottieText`, `lottieKeyframeTimes`, `lottieFonts`),
`LottieEditor` in `src/ui/lottie_dialogs.*`, `EffectEditor::lottieShown`/`applyLottieEdit`, `MainWindow::lottieAction`.

* "Select Edit Lottie. The Lottie Editor opens. Modify the available text, font, and animation parameters. Preview the
  changes. Click Apply. The changes are applied to the Lottie animation in the sequence" (2026.12 FX Guide p.219-220).
  "Text editing capabilities depend on how the original Lottie animation was authored. Some Lottie animations might not
  include editable text layers" (p.220): one without them shows "No text layers to edit", as pictured (What's New p.20).
* The window as pictured: the Viewer; "TC1 ... Frame ... Lottie TC ... Lottie Frame" and "Lottie Duration ... Frame ...
  Effect Duration ... Frame"; go to start, play, go to end, -10, -1, +1, +10; Speed with its slider and percentage, Fill,
  Loop; a position bar with dots; Text Layers with Select All; Search fonts, the fonts and their styles; Size; Reset,
  Save As..., Cancel and Apply.
* Ours where the picture says no more:
  * Each text layer ("ty": 5, in the animation or a precomposition) is a row with its name and its text, edited in
    place; a change goes into every text keyframe of the layer. The font and Size apply to the selected layers (Select
    All selects them all) and show the first one's; the line height follows the size. A font the animation's fonts list
    does not name is added to it.
  * Speed is the effect's Playback Speed (%) and Loop the times it plays again (Repeat Count less one); Apply keeps
    both with the animation as one undo step ("Lottie Effect"). Keyframes on them stay as they are.
  * Fill fills the Viewer with the frame (cropping) rather than fitting it. The bar spans the animation's frames, its
    dots the frames where any property has a keyframe; a click goes to the first time the effect shows that frame.
  * Reset goes back to the animation as the editor opened; Save As... writes the changed animation to a .json file for
    other projects, and the effect then names that file.
* Fonts: Lottie names a text layer's font ("fName", usually the PostScript name, with "fFamily" and "fStyle"). ThorVG
  draws TrueType and OpenType (CFF) outlines, so the fonts offered are the .ttf and .otf files in the system's font
  folders, named from their own name tables. Before an animation is drawn, each font it asks for is loaded into ThorVG
  under that name: found by PostScript name, family and style, or family, else a plain sans font so the text still
  shows. Fonts embedded in the animation or given by path ThorVG loads itself.

## Tests

* `tst_lottie`: the information of our own animation (`tests/data/lottie/box.json`, a red square crossing a 200 x 100
  frame in 50 frames), its frames at its size and twice it, frames out of range, data that is not Lottie.
* `tst_lottie frameTiming`/`effectPicture`: `lottieFrameAt` and the effect's picture (position, opacity, blends).
* `tst_lottie_ui`: the effect from the palette, the editor's buttons, Load as one undo step, the Select Lottie Animation
  window's list, search, thumbnails and scrubbing.
* `tst_lottie textLayers`: text layers read and changed, fonts added to the list, keyframe times, fonts found in a
  folder and text drawn with them.
* `tst_lottie_ui lottieEditor`/`applyEdits`: the editor's rows, transport and labels, Speed and Loop, fonts and Size,
  Save As..., Reset, "No text layers to edit", and Apply into the effect as one undo step.
* `fuzz_replay` with the `lottie` seeds.
