# The compositor (Phase 6.1)

Pages are the FX Guide's unless marked "Editing Guide".

Code: `media::composeFrame`, `composeImage`, `trackFrame`, `Picture` and the blends `mix`, `over`,
`faded`, `filmMix` (`src/media/compositor.*`); `MainWindow::shownVideoTracks` and the Composer's
picture resolver in `MainWindow::createPanels`. Test: `tst_compositor`.

## Making a sequence frame

* Effects are transition effects at a cut, or segment effects on a segment, single-layer or
  multilayer (p.33). A sequence frame is made from its video tracks bottom to top: each track gives
  the picture of its segment at that frame, through the segment's effect, or within a transition the
  blend of the outgoing and incoming segments; each track's picture goes over the ones below.
* Pictures are red, green, blue and alpha in floating point, premultiplied. Filler is transparent, so
  lower tracks show through it; where no track has a picture the frame is black. A clip's frame is
  fitted inside the frame, keeping its shape.
* Which tracks: "When there are multiple video tracks, all tracks below the monitored track are active
  during playback" and "Unmonitored tracks are not included in playback" (Editing Guide p.627). The
  Record monitor shows the video tracks up to the top monitored one, leaving out unmonitored ones; the
  Source monitor shows every video track.
* Effects processing: after each effect the picture is rounded to 8 or 16 bits a channel, or kept in
  32-bit floating point (p.151; the Render settings' Effects Processing, 2026.8). The monitors use 16
  bits until the setting comes with rendering (6.4).
* When the top track with a picture shows one plain segment (no effect, no transition), the clip's frame
  is shown as it is, without compositing (ours, for speed).
* Offline media shows the monitors' Media Offline; a clip that never had media is black.

## Transitions

* A transition lies on the cut where its segment starts (`model::Segment::transition`), `before()`
  frames on the outgoing side and `after()` on the incoming; the outgoing segment's frames past its end
  and the incoming one's before its start are the handles (p.48).
* Ours: the progress at a frame is (frames into the transition + 1) / (its length + 1), so that neither
  end frame shows only one side.
* Dissolve "blends images from the outgoing video with the incoming video over time"; Fade to Color
  "fades from the outgoing video to any color"; Fade from Color "fades from any color to incoming
  video"; Dip to Color "fades from the outgoing video to any color and then fades up to the incoming
  video" (p.457), through the colour at the middle. The colour is the Background Color parameter, black
  by default.
* Film Dissolve and Film Fade "emulate film's response to light" (p.462). Ours: the blend is done in
  density (log10 of the light), which darkens the middle of a dissolve between bright pictures as film
  does; black ends stay black.
* Swap Sources "Swaps the image source for the foreground and background layers of the effect" (p.495).
* The 2D transitions (Box Wipe to Squeeze) are in docs/spec/wipes.md, the geometric image effects
  (Picture-in-Picture, Resize, masks, Reformat) in docs/spec/image-effects.md, the keys in
  docs/spec/keys.md. A transition effect not built
  yet is a cut at the cut point until its step.

## Segment effects

* Superimpose "Blends the image from the top video track (where you apply the effect) with the image from
  the bottom video track ... When Level=100, only the top image is visible, and when Level=0, only the
  bottom image is visible" (p.458). Ours: 50 until a level is set; keyframed levels come in 6.2.
* Other segment effects leave the picture as it is until their step.

## Effect Apertures

* "In Media Composer, the Effect Aperture setting lets you control the number of horizontal lines of an image that are
  used to create an effect ... The Effect Aperture feature applies only to NTSC projects ... For DV media, Media Composer
  uses 240 lines for the image and adds two black lines above the image and one black line below the image" (FX Guide
  p.41-43; the General setting, Editing Guide p.1224). ITU 601 (720 x 486), the default, uses all the lines; DV25 (720 x
  480) takes the pictures of segments with an effect, and both sides of a transition, from the frame's 5th to 484th
  lines, stretched over the frame (`Composition::dv25Aperture`, `effectAperture` in compositor.cpp). Only with a 720 x
  486 raster; a cut keeps its lines (ours). Test: `tst_compositor effectApertures`.

## Real-time streams

* The Video Display setting's Maximum Real Time Streams, "the number of video streams Media Composer uses during
  playback", and Ignore Real Time Stream Counts, "if you do not want to be limited to the stream limit when playing back"
  (Editing Guide p.1224); "you can improve system performance by decreasing the number of real-time streams that Media
  Composer uses during playback" (FX Guide p.138-139, where it is the Stream Limit).
* Ours, as neither guide says how streams are counted or what playback does past the limit: a video track with media at
  the frame is one stream, a transition two, a render below them one (`Composition::streamLimit`). While the monitors
  play, the tracks past the limit, counting up from V1, are left out of the frame, and the Console says so when play
  stops. Parked frames, renders and exports show every track; Ignore Real Time Stream Counts lifts the limit. Test:
  `tst_compositor realTimeStreams`.

## Not built yet

* Keyframed parameters, the Fade Effect button (p.46) and Reverse Animation (6.2).
* Gate 1's comparison with Media Composer's frames (M).
