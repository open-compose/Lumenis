# Capture from tape (ROADMAP 16.5)

Sources: Editing Guide ch.7 "Preparing for Capture" (p.131-167) and ch.8 "Capturing Media" (p.168-199); the Media
Creation setting's Capture tab (p.1207).

## Decks

Capture plays a tape through a **play deck**, `ext::CaptureDeckProvider` (`src/ext/include/lumenis/ext/capture_deck.h`).
It stands beside the Digital Cut's record decks (`ext::DeckProvider`, 7.3a) instead of adding to them, so modules built
against that interface keep working. A deck gives its tape's name, rate, timecode span, picture size and sound channels
(`ext::DeckTape`) and reads any frame with its sound (`ext::DeckPlayback::read`); blank tape reads as black and silence.

Built in: the folder tapes of 7.3a as play decks (`media::FolderTapeCaptureProvider`, `LUMENIS_TAPE_DECKS`): what the
Digital Cut recorded onto a folder plays back from it, and tape.json's `"name"` is the tape's name (`media::tapeName`,
`setTapeName`; the folder's name without one). Real decks under RS-422 with a capture card come from the AJA and
Blackmagic modules (7.3c).

## Capturing (`media::captureClip`, `src/media/capture.*`)

The frames between the marks (the OUT included, p.170) are read from the deck and written to a movie of our own (FFV1
pictures, 24-bit PCM, the tape's name and start timecode in it) in the temporary folder, then linked and transcoded, so
capture makes its media as Import does: the Capture tab's resolution on its drives, each track a file of its own. The clip
has the tape's name in its Tape column and a tape source, its Start at the tape timecode, the Comments typed. The movie
goes afterwards. A `progress` callback that returns false stops the capture; with `keepOnCancel` the clip ends where it
stopped (capturing on the fly, p.172), otherwise nothing is kept. `CaptureRequest::master` gives the media a logged clip's
MobID (Batch Capture).

## The Capture tool (`src/ui/capture_tool.*`, the "Capture" panel)

File > Input > Tape Capture and Bin > Go To Capture Mode (p.146) open it (`MainWindow::openCaptureTool`). Its parts follow
the pictures on p.145:

* the **Capture/Log Mode** button; the **track buttons** V and A1-A8, those the tape lacks dimmed (p.147-148);
* the **Record** button (F4, p.171), bright red while capturing; Record again or Escape stops a capture without an OUT;
* the **message bar**; the **Client monitor**'s picture of the tape where the deck is (p.144);
* **Name** and **Cmnt** (p.169-170): the clip's name (without one, the tape's name numbered .01, .02 ...) and Comments;
* the **Resolution** menu, the **Single/Dual Drive Mode** button and the **Target Drive** menus with the time remaining
  (at Avid DNx HQ's rate), from the Capture tab (p.150, p.1207);
* the **deck controls**: rewind, step back, stop, play, step forward, fast forward and the deck's timecode;
* **Mark IN** and **Mark OUT** with their timecode boxes, **Go to IN**, **Clear IN/OUT** and the **Duration** box: typing
  a duration sets the other mark (p.171);
* the **Deck Selection** menu (decks, offline ones in italics, No Deck, Check Decks, p.146) and the **Source Tape Display**
  button opening **Select Tape** with the project's tapes and New (p.147).

Record captures the marks into the active bin (a new bin without one, p.226): both marks, IN only (to the end of the tape
or until stopped), or neither (from where the deck is). In **Log mode** the button logs: a logged clip
(`model::loggedClip`: offline, its Start, End, Tracks, Tape and Comments, a tape source) of the marks (p.168).

Ours: the Select Tape dialog lists the tapes the open bins' clips name (Show other projects and Scan for tapes need the
project list); Adjust Deck, Auto-configure, preroll, the Video and Audio Input menus, Audio Channel Grouping, Edit to
Timeline, subclips and markers while capturing, the Trash and Passthrough Mix wait for real decks and cards.

## Batch Capture (p.179-181)

Clip > Batch Capture (`MainWindow::batchCapture`, `runBatchCapture`) opens its dialog: **Offline media only** (on),
**All clips in a group edit** (the groups' angles' clips, whose copies in the group follow), **Handle Length** (shown when
the selection holds a sequence) and **Extend handles beyond master clip edges**. Sequences are decomposed first (captured
clips, "creates new master clips based on the length of edited clips"). The clips are captured tape by tape, in start
timecode order, from a deck holding their tape; while none does, "Load the tape ... into a deck" asks **Mounted**,
**Skip This Tape** or Cancel. Each clip keeps its id, name, MobID and typed columns, and links to the new media; a clip
that had media has its old files deleted ("Media Composer deletes the media files and recaptures", p.181).

## Decompose (p.183-186)

Clip > Decompose (`MainWindow::decomposeSelection`, `model::decompose` in `src/model/capture_log.*`) of the selected
sequences: **Offline media only**, **Captured clips only / Imported clips only / Captured and imported clips**, **Handle
Length**, **Extend handles beyond master clip edges** and **Create New Sequence** ("<name>.Decomposed.<nn>", the original
unchanged). For each clip the sequence uses, one offline master clip "<clip>.new.<nn>" covers what the sequence uses plus
the handles (inside the clip unless extending), keeping the clip's columns but not its media's; the segments move onto it.
A clip imported from a file keeps its file as the source, for Batch Import.

Ours: Expert Decompose (target formats, p.184-187) and All clips in a group edit in Decompose (new clips for a group's
angles need new groups) are left for later.

## The Deck Controller (p.94-95, p.194; 16.5b)

Tools > New Deck Controller opens a Deck Controller window (`src/ui/deck_controller.*`, `MainWindow::newDeckController`),
as many as asked for: the timecode display ("NO DECK" without a deck, "NO TAPE" after Eject), the timecode indicator lit
green while the tape plays, rewind, step backward, stop, pause, play, step forward, fast forward and Eject, and the Deck menu
with Check Decks. J-K-L control the deck there and in the Capture tool (p.194): L plays and again plays faster, J plays
backward, K stops. Ours: no "Power Off" or "Local" (the folder tapes have neither).

## Modify Pulldown Phase (p.126-127, p.209-210; 16.5b)

Clip > Modify > Modify Pulldown Phase asks for "the correct pulldown phase for timecodes ending in 0 or 5" and sets each
selected clip's Pullin from its start (`model::setPulldownPhase`): the phases run A B X C D over five video frames
(`model::pulldownPhaseAt`) from the chosen one at frames ending in 0 or 5, read from the timecode's last digits (so drop
frame works too). The clip's TC 30 column is used when it has one, else Start for a clip at 29.97 or 30 fps. Clips with
media are refused ("you must first unlink the clips", p.127), as is a clip starting on an X frame (p.210). We have no Film
and 24p setting, so the dialog starts at A.

## Video Input (p.161-167, p.1225; 16.5c)

Tools > Video Input Tool and the Capture tool's Video Input button open the Video Input tool (`src/ui/video_input_tool.*`,
the "VideoInput" panel; `MainWindow::openVideoInputTool`): the **Input** menu (Composite, Component, S-Video, SDI for SD
projects, HD-SDI for HD), the **Waveform** and **Vectorscope** monitors of the Capture tool's picture as the levels make
it, with the **Line** slider choosing the Waveform's line (p.164), the **sliders** with their **preset buttons**, **100%
Bars**, **SignalLock** (Professional or Consumer) and the **Settings** menu's Save for Tape. The sliders (`model::
videoInputSliders`): Black (IRE), Gain, Sat and Hue for Composite and S-Video (no Hue for PAL, p.164), Black, Y Gain, RY
Gain and BY Gain for Component, none for SDI and HD-SDI ("you cannot adjust levels", p.161). A preset button is lit at the
factory level; moving the slider puts it out; clicking an unlit one brings the factory level, clicking a lit one the last
manual value (p.162).

The levels (`model::VideoInputLevels`) are kept per tape in the project's `VideoInput.json` and brought back when the tape
is chosen in Select Tape ("Saved settings are restored each time you select the same tape", p.166); the input is the
project's and is not restored with them. A capture card module applies them itself through `ext::VideoInputProvider`
(`src/ext/include/lumenis/ext/video_input.h`); without one they are applied to each captured frame in software
(`media::applyVideoInput`: luma by Gain and Black, chroma by Sat or the component gains, turned by Hue), and the Capture
tool's picture shows them. Batch Capture uses each tape's saved levels.

## The client monitor (16.5c)

The frame the monitors show goes to the video output device (the Video Output tool's, 7.3b), as the Client monitor
(`MainWindow::sendClientMonitor`, on every change of the Composer): the active monitor's picture at the project's raster.
In MultiCamera mode the Composer setting's **MultiCam Mode Client Monitor** (p.1161) decides: Off sends nothing while
playing, Quad or Nine Split the split, Linecut the Record monitor's sequence. With the General setting's **Generate LTC on
Playback** (p.1192) a device that embeds ancillary data (`ext::VideoOutputAncillary`, a separate interface so earlier
modules still load) gets the Record monitor's sequence timecode with each frame, and none for the Source monitor. The Video
Display setting's **Enable Confidence View** (p.1224) shows the tape in the Capture tool and on the device while capturing;
off, neither is updated, "for better performance". Use Enhanced Precision in Viewer Calculations stays dimmed: it acts only
at Full Quality 10-bit, which needs input/output hardware (p.404).

## Not yet

Deck Configuration (p.141-143), Autocapture,
Frame Chase, Alternate Source Capture, Quick Record, scheduled captures and capture to the Timeline (their own decks and
services). Insert Edit Export is in docs/spec/movie-export.md.

Tests: `tst_capture` (the folder tape read back, black where blank, a capture's frames, channel, Start and Tape, stopping
on the fly), `tst_capture_ui` (the tool's deck, tape, marks and duration, a capture and a logged clip into the bin, Batch
Capture from two decks with Mounted, Offline media only, Decompose with handles into a new sequence and Batch Capture of its
clip, the Deck Controller and J-K-L, the Video Input tool's presets, levels on a capture and per tape, Modify Pulldown
Phase), `tst_capture pulldownPhase`/`videoInputLevels`, `tst_video_output clientMonitor`.
