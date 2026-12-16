# Multichannel audio tracks (Phase 5.6a)

Stereo, 5.1 and 7.1 tracks carry several channels in one track (Editing
Guide p.624, p.670). 5.6a makes them work in clips and sequences. 5.6b
adds surround mixing (docs/spec/surround.md): the Sequence Mix Format and
Monitor Mix Format buttons, panning, and 5.1/7.1 mixdown (p.685-689).

## Clips (`src/model/multichannel.*`)

* **Channels and formats.** A clip's audio channels are its Tracks
  column's audio tracks, A1 to An. Its **Track Formats** column groups
  consecutive channels into multichannel tracks. The guide's form is
  "Stereo A1A2" (p.671); several groups are separated by "; " (ours), as in
  "Stereo A1A2; 5.1 A3A4A5A6A7A8". Mono channels are not listed.
* **Set Multichannel Audio** (Clip > Modify > Modify Clip, p.279-281,
  p.671-672; `ui::ModifyDialog`):
  * The Modify Options menu lists the twelve options of the table on
    p.280-281. Set Multichannel Audio is the one made so far; the others
    are dimmed.
  * The dialog shows the selected clips' tracks, A1 to An, with a Format
    button beneath each pair. A click takes the next format that fits:
    Mono tracks, Stereo tracks, 5.1, 7.1. A 5.1 group takes three pairs and
    a 7.1 group four; their other buttons are dimmed. The button's menu
    picks one directly.
  * With several clips that differ on a pair, its button starts as Mixed
    tracks, which leaves that pair as each clip has it (p.672).
  * Stereo groups start on odd tracks, under the pairs (ours, from the
    buttons' placement).
  * "You can modify audio formats for master clips only" (p.670): master
    clips and audio clips. Sequences, subclips and group clips are left
    out; their names, and clips the formats do not fit, go to the Console
    and a message.
* **Source tracks.** A clip offers its groups and its ungrouped channels as
  source tracks, numbered in order. With "Stereo A1A2" on four channels,
  A1 is the stereo pair, A2 the third channel and A3 the fourth. The guide
  does not say how the source side numbers them; this is ours.

## Sequences

* **Segments.** A segment on a multichannel track names its first channel
  (`Segment::sourceTrack`, "A1"); the track's format says how many follow.
  Changing a clip's formats later leaves its segments as they are ("This
  does not cause a problem with editing, playback, or any other
  operation", p.671).
* **Patching and editing.** "You can only patch multichannel audio tracks
  to multichannel audio tracks, or mono tracks to mono tracks" (p.629).
  * Timeline::patchTracks refuses a patch to an existing record track of
    another format.
  * An edit whose pairs do not match is refused with the reason
    (`model::editFormatMismatch`).
  * A record track the edit adds takes the source track's format.
  * Segments move only between tracks of the same format ("you can move
    stereo audio tracks only to stereo tracks", p.610-611;
    `model::moveSegments`). A track a move adds takes the source track's
    format.
  * The Track Selector does not dim incompatible buttons yet (p.629).
* **Playback** (`media::audioPieces`). Each channel of a segment on a
  multichannel track is a piece of its own.
  * Channel order is Pro Tools order: L C R Ls Rs Lfe for 5.1, L C R Lss
    Rss Lsr Rsr Lfe for 7.1. The guide gives it as the default for surround
    (p.685).
  * On stereo speakers the channels go where the guide's table puts them
    (p.687-688): a stereo track's channels left and right (p.627); a
    surround track's L and R to their sides, C and LFE in the centre, the
    surround channels to their sides 3 dB down.
  * In a 5.1 or 7.1 sequence each channel plays on its own speaker
    instead, and the mix is folded into the speakers listening
    (docs/spec/surround.md).
  * The segment's pan moves every channel toward one side (ours). Its
    volume automation applies to every channel; its pan automation is not
    used on multichannel tracks.
  * Audio Track Effects run on each channel through a copy of their own
    (`media::channelTrackKey`), so a stereo track stays stereo through its
    inserts.
  * AudioSuite effects are not set on multichannel tracks yet.
* **Split Track to Mono** (p.734-736; `model::splitToMono`,
  `Timeline::splitTracksToMono`):
  * From the track button's menu.
  * Split All Tracks to Mono from the Timeline's right-click menu (p.637),
    Timeline > Split All Tracks, Clip > Split All Tracks and Clip > Audio >
    Split All Tracks.
  * The track keeps its first channel and becomes mono. A mono track for
    each other channel goes below it, and the tracks after it are
    renumbered.
  * As the guide lists (p.735):
    * the track's Audio Track Effects are removed;
    * AudioSuite effects stay but lose their renders;
    * volume automation stays;
    * tracks are panned odd left, even right. Their pan automation is
      dropped (ours: the guide says pan automation is applied to the new
      tracks, but not how).
  * A copy of the sequence as it was goes into its bin as
    "<name>.Copy.<n>" (p.735).
  * The guide's limits (24 tracks, and keeping left and right on odd and
    even numbers) are ours to come: we stop at 99 tracks and do not move
    tracks to keep left channels on odd numbers.

## Adaptive tracks (15.7a; 2026.12 guide p.672-675, What's New 2026.12 p.2-6)

15.7 brings Media Composer 2026.12's Adaptive audio tracks in four parts (ROADMAP); 15.7a is the track and its clips.
Code: `AudioFormat::Adaptive`, `Segment::channels`, `kMaxAdaptiveChannels` (`sequence.h`); `ChannelGroup::count`,
`segmentChannels`, `trackChannels`, `sourceChannelCount`, `formatsFit` (`multichannel.*`); `Sequence::insertTrack`;
`Timeline::insertTrack`/`askInsertTrack` and `InsertTrackDialog` (`src/ui/insert_track_dialog.*`); the Adaptive pieces in
`multichannelPieces` (`src/media/playback.cpp`).

* "Adaptive audio tracks allow a single Timeline audio track to contain clips with channel counts ranging from mono
  through 16 channels" (p.672); "containers of discrete mono channels. Unlike formats such as stereo, 5.1, or 7.1,
  Adaptive Audio Tracks do not represent speaker-mapped audio" (What's New p.3).
  * Each segment on an Adaptive track keeps how many channels it holds (`channels`, 1 to 16), from its `sourceTrack`
    on, so one track holds a stereo pair, a mono channel and an eight-channel recording side by side.
* "To create an Adaptive track: Choose Timeline > New > Audio Track > Adaptive. Right-click in the Timeline and choose
  New > Audio Track > Adaptive. A new Adaptive track is added to the sequence. The track initially appears as a
  single-channel track and displays the channel configuration of the clips edited onto it" (p.673):
  `channelCount(Adaptive)` is 1; the segments say the rest.
* "To insert an Adaptive track at a specific position: Choose Timeline > New > Insert Track. In the Insert Track dialog
  box, choose Adaptive from the Track Type menu. Choose a track number from the Track Num menu" (p.673).
  * Ours, where the guide is silent: Insert Track is a command of its own on Timeline > New and the Timeline's New menu;
    its Track Type menu lists every kind New adds (Video, Mono, Stereo, 5.1 Surround, 7.1 Surround, Adaptive, Data),
    Adaptive first chosen; Track Num runs from 1 to the next free number, that one chosen. The tracks of that kind from
    the number on move down one (A2 becomes A3), one undo step. The Track Selector's choices go by name, so after an
    insert they stay with the numbers, not the tracks (ours).
* "Adaptive tracks do not require clips to match a fixed track format" (p.673): any source track, of any format, is
  patched and edited onto an Adaptive track, each segment holding that track's channels (`formatsFit`).
  * A clip's channels can be one Adaptive group, "Adaptive A1A2...A8" in its Track Formats column (1 to 16 channels):
    one source track carrying them all. Set Multichannel Audio offers it with 15.7d; the column takes it now.
  * An Adaptive source track goes onto Adaptive tracks only (ours: as multichannel tracks patch only to their own
    format, p.629). Patched to a track that does not exist yet, it makes an Adaptive track.
  * Segments move only between tracks of one format, as before (ours: the guide does not say whether a stereo segment
    may be dragged onto an Adaptive track).
* Playback: each channel of a segment plays as a mono track would, in the middle (ours: the channels have no speaker
  layout), the clip's gain and pan on all of them; in a 5.1 or 7.1 sequence, where a mono track's surround pan puts it.
  Inserts run on each channel (15.7c limits them to mono effects).
* The composition writes the track's format as "adaptive" and each segment's "channels". A build from before 15.7 reads
  an Adaptive track as a mono track playing each segment's first channel (ours: "read by older projects as plain tracks").
* Not yet: the channels under the clip and Step In (15.7b), the per channel controls and meters (15.7c), Set Multichannel
  Audio's Adaptive and Adaptive mixdowns and exports (15.7d). Until then mixdowns take an Adaptive track as mono, and
  exports write its segments' first channel.

## Later

* Track Formats when linking and importing (Set Multichannel Audio in the
  Link and Import settings, p.214, p.330).
* Split Track to Mono on clips in bins.
* Multichannel tracks in AAF, OTIO and `.avb` exports; they are written as
  their first channel.
* Waveforms of every channel (p.677) and the Audio Mixer's channel meters
  (p.687).

## Tests

* `tst_multichannel` (model): formats, source tracks, editing onto tracks
  of their format, Split Track to Mono and Split All.
* `tst_multichannel_audio` (media): stereo and surround channels on stereo
  speakers, and inserts per channel.
* `tst_multichannel_ui`: the Modify dialog, Modify Clip on a bin's
  selection, and the copy Split All leaves.
* Scenario `12-multichannel.json`.
* Adaptive tracks: `tst_multichannel adaptive` (groups, edits, channel counts, the composition, Insert Track),
  `tst_multichannel_audio adaptive` (each channel to the mix, inserts per channel), `tst_multichannel_ui adaptiveTracks`
  (the commands, the Insert Track dialog, the New menu), scenario `57-adaptive-track.json`.
