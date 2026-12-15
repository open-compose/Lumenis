# AutoSequence and Spot to Timecode (U2d; 15.2)

Bin > AutoSequence and Clip > AutoSequence; Bin > Spot to Timecode and Clip > Spot to Timecode. Pages without an
edition are the 2025.12 Editing Guide's; "2026.12 guide p.N" and "What's New 2026.12 p.N" are Media Composer 2026.12's.

Code:
* `model::autoSequence`, `model::spotToTimecode` (`src/model/auto_sequence.*`).
* The dialogs `AutoSequenceDialog` and `SpotToTimecodeDialog` (`src/ui/autosequence_dialogs.*`).
* `MainWindow::autoSequence`, `spotToTimecode`, `runAutoSequence`, `runSpotToTimecode` (`src/ui/main_window_autosequence.cpp`);
  `Timeline::spotClips`.
* Test: `tst_autosequence`.

## What it does (p.499-500)

* "To establish sync with the original videotape, use filler to add where gaps in audio or video exist
  in the sequence."
  * The active bin's selected clips are placed whole, each at its Start timecode less the earliest
    one's, with filler between.
  * The sequence starts at the earliest clip's timecode.
  * Each clip's tracks go to the tracks of the same name.
* "Press and hold the Alt ... key while you select Bin > AutoSequence to build a sequence without
  filler. The system creates a sequence without gaps by placing the clips in ascending timecode order."
* "Use only master clips, subclips, autosynced subclips, and/or group clips."
  * Ours: master clips, subclips and audio clips; others are left out. A selection with none of them is
    refused.
* "If you select two unrelated clips with overlapping timecodes, a message box indicates you cannot do
  this operation. If the clips are related (for example, one clip is a subclip of the other master
  clip), then one of the clips is selected automatically."
  * Ours: the master; of two subclips of one master, the longer.
* "The system removes and ignores points in the clips": whole clips are used.
  * Ours: there is no question first, because our bin clips carry no marks.
* "Synchronized sequences are named from the Tape Name column for tape-based media and the Source File
  column for file-based media", "with a .xx (.01, .02, .03) extension" (p.500).
  * Ours: the clip's name when it has neither. The number is the first one free in the bin.
* "The new sequence appears in the Record monitor and in the Timeline. The sequence also appears in the
  bin."
* "Both AutoSequence and Spot to Timecode can use the Camera column in a bin to distinguish between
  different sources and automatically place the corresponding clips on separate tracks."
  * Ours: clips without a Camera value come first. Each further Camera value, in sort order, gets
    video and audio tracks after those of the groups before it.
* Not yet: group clips.

## The AutoSequence dialog (2026.12 guide p.499; What's New 2026.12 p.14-15)

* "When you use the AutoSequence command, the AutoSequence dialog box opens." "Sequence Clips Using":
  * Start Timecode: as above.
  * Other TC: "Auxiliary TC1 through Auxiliary TC5, Aux TC24, Film TC, and Sound TC", the bin columns of those names,
    read at the clip's edit rate (ours).
  * Sequenced: "Places clips one after another, in the order you choose from the menu: Current sort order, Name
    Ascending, or Name Descending." Overlaps do not matter there (ours).
  * "When you choose Sequenced, the sequence starts at 00:00:00:00. Otherwise, the sequence starts at the timecode of
    the first clip."
* Separate by Camera: Camera groups on their own tracks, as above; off, every clip goes on the same tracks. On by
  default (ours: the guide gives Spot to Timecode's default only).
* "If some of the selected clips do not have the timecode you choose, Media Composer displays a message (for example,
  "Some clips selected don't have a valid Film TC. Those clips will be ignored.") and skips those clips" (What's New
  p.15). Ours: the message names the clips; a missing Start counts as 00:00:00:00, as before.
* Right-click the clips and choose AutoSequence (What's New p.14).
* Alt: the 2026.12 guide keeps "Press and hold the Alt ... key ... to build a sequence without filler" (p.499 step 7);
  What's New p.15 says Alt "bypass[es] the dialog. Media Composer then uses the values in your Timeline settings."
  Ours does both: no dialog, the Timeline setting's choices, no filler.

## Spot to Timecode (2026.12 guide p.497-498; What's New 2026.12 p.15)

* "The ability to add clips at their source timecode to the sequence currently loaded in the Record monitor." A clip
  goes at its timecode less the sequence's Start, overwriting what is there (an Overwrite edit through
  `model::applyEdit`, one undo step). Without a sequence in the Record monitor it is refused.
* "Spot to Timecode works with both clips and sequences, and functions from both the bin and Source monitor. It can be
  accessed by right-clicking in a bin or the Source monitor, or by choosing Clip > Spot to Timecode." What's New p.15
  names Bin > Spot to Timecode and "right-click in the Record Monitor": ours has all of them. The Record monitor's takes
  the bin's selection.
* "Spot to Timecode takes track selection into consideration when adding clips to the Timeline. If there are not
  enough tracks, new tracks will be created as necessary." Ours: each kind's source tracks go, in order, to the selected
  unlocked record tracks of that kind, then to new tracks after the last. An audio track of another format takes a new
  track (multichannel tracks patch only to their own format, p.629).
* "When holding the ... Alt (Windows) modifier key while using Spot to Timecode, track selection is avoided and
  material is always added to new tracks." With What's New p.15: Alt also bypasses the dialog and takes the Timeline
  setting's choices.
* "When using Spot to Timecode from the bin, Source In and Out Marks will be ignored, but will be respected when using
  Spot to Timecode from the Source monitor." The marked frames go where their own timecode puts them.
* "Marks on the Record side will be taken into consideration." Ours: only what lies between the record marks is added
  (an IN alone from it on, an OUT alone up to it); material before the sequence's start is left out too. A clip with
  nothing left is told.
* The dialog: "Spot Clips Using" Start Timecode or Other TC (the same menu as AutoSequence's), Separate by Camera, Create
  New Tracks. "By default, Start Timecode and Separate by Camera are selected. Create New Tracks is not selected."
* Separate by Camera: each Camera value's clips on tracks of their own. Ours: clips of one group that overlap in time
  take further tracks, the earliest first, so nothing spotted overwrites another spotted clip.
* Clips without the chosen timecode are skipped with the message, as AutoSequence's.

## The Timeline setting

What's New p.15: Alt uses "the values in your Timeline settings". The guide lists no such options, so ours are on the
Timeline setting's Edit tab: AutoSequence's Sequence Clips Using, Other TC, Sequenced order and Separate by Camera, and
Spot to Timecode's Spot Clips Using, Other TC, Separate by Camera and Create New Tracks. Each dialog starts from them
and OK keeps its choices there.
