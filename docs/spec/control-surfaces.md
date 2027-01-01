# Control surfaces (ROADMAP 16.6)

Sources: Editing Guide ch.22 "Using External Audio Devices" (p.757-766), Live Mix mode with a controller (p.723-724); FX
Guide ch.25 (Avid Artist Color).

## The hook (`ext::ControlSurfaceProvider`, 16.6a)

`src/ext/include/lumenis/ext/control_surface.h`. The guide's controllers, the 002 and Command|8 (p.757, p.762), and
Avid's Artist series (EUCON) speak protocols that are not published, so they can only come as vendor modules through this
hook. A provider lists its surfaces (`ControlSurfaceInfo`: name, ports, strips, function buttons) and opens a session on a
port. The session sends `ControlSurfaceEvent`s (Fader in dB, FaderTouch, Pan -100 to 100, Solo, Mute, Select, Transport
"play" "stop" "rewind" "fastForward" "record", Button by name, Jog in frames, Bank in strips) from any thread, and takes
`setFader`, `setPan`, `setLight`, `setText` (the scribble strip) and `setMeter`. The provider category is
`ControlSurface` ("control-surface").

## The Controller setting (p.763-765)

A User setting, "Controller": **Controller** (None or a provider's surface, listed when the Settings window opens through
`setDynamicChoices("controlSurfaces", ...)`), **Port** and **Gain Controller Port** (the surfaces' ports) and **Edit
Settings**, which opens "<name> Controller Settings": a command for each of the surface's function buttons and Record,
kept in the setting's `buttons` ("you can map buttons and menu items to the different buttons on the control surface",
p.757). Ours: the commands are picked from a list rather than by the Command palette's Menu to Button Reassignment, and
the Gain Controller Port is kept for a provider that separates the two (both open the one session here).

## Driving the application (`src/ui/main_window_surface.cpp`)

`MainWindow::applyControllerSetting` opens the chosen surface whenever the settings change and closes it for None. Events
are queued to the user interface thread (`controlSurfaceEvent`):

* the strips are a bank of the Audio Mixer's tracks from `surfaceBank_`; Bank moves it;
* a fader moves the strip as the mouse does (`AudioMixer::moveFader`: ganged tracks, the mixer's Clip, Auto or Live mode,
  automation recording), writing when released while it is touched ("touch-sensitive flying faders", p.757);
* a pan knob moves the strip's pan (`movePan`); Solo and Mute toggle the track's;
* Play, Stop, Rewind and Fast Forward run Play, Pause, Play Reverse and Play Forward; Record runs the command mapped to it
  (by default none: "By default, the system assigns the foot pedal to the Record button on the Audio Punch-In tool", p.766);
* function buttons run their mapped commands; the jog wheel steps a frame at a time.

The mixer's values, the track names, solo and mute and the play state go back (`refreshControlSurface`, on
`AudioMixer::valuesShown`, `soloMuteChanged` and play starting and stopping); a fader being held is left where the hand
has it.

## MIDI (`src/media/midi.*`, 16.6b)

A port of ours is a MIDI input and output of one name (`media::midiPorts`, `openMidiPort`), through each system's own API,
so nothing is bundled: Linux's ALSA raw MIDI device files (`/dev/snd/midiC<card>D<device>`, named from
`/proc/asound/card<N>/id`) read on a thread of ours, macOS's CoreMIDI, Windows' multimedia MIDI API (winmm) with System
Exclusive into driver buffers. `media::MidiParser` splits the bytes into whole messages (running status, SysEx, Real-Time
bytes anywhere). Tests add virtual ports (`setVirtualMidiPort`), listed first.

## Mackie Control (`src/media/mackie_control.*`, 16.6b)

`media::MackieControlProvider` offers "Mackie Control" on every MIDI port. The protocol is the one the Logic Control owner's
manual publishes (Appendix B "Logic Control—MIDI Implementation", p.169-179, and Appendix C "Control Surface Layout and
IDs", p.181-183; Logic Control and Mackie Control share it):

* the header F0 00 00 66 <model>; on opening we send Device Query, and a Host Connection Query (01, serial number,
  challenge) gets the Host Connection Reply (02, the serial number, the manual's response code, `mackieResponse`) in the
  surface's own model;
* faders are pitch bend on channels 0-7, the 10-bit position in the high bits (E<i> ll hh), both ways. The scale is ours:
  the silk screen's marks (+6, +3, 0, -5 ... -50, -60 dB, -inf) evenly spaced and linear between them
  (`mackieFaderDb`/`mackieFaderPosition`), as the manual gives the marks but not the law;
* switches and LEDs are note messages by ID (90 <id> 7F/00): SOLO 08-0F, MUTE 10-17, SELECT 18-1F, fader touch 68-6F,
  BANK 2E/2F (8 strips), CHANNEL 30/31 (one strip), F1-F8 36-3D, REWIND 5B, FAST FWD 5C, STOP 5D, PLAY 5E, RECORD 5F;
  the other switches (Marker, Nudge, Cycle, Save, Undo, the cursor keys, Zoom, Scrub, User Switch A/B ...) are function
  buttons by name, for Edit Settings to map;
* V-Pots (B0 1<i> with a signed tick count) turn the pan, two steps a tick (ours), and their LED rings show it (B0 3<i>,
  mode 0, positions 1-11); the jog wheel (B0 3C) steps frames;
* the scribble strip is the LCD's upper line, 7 characters a strip with the first six used ("use only the first six
  characters per channel", p.176); meters are D0 with levels 0-C (ours: -60 to 0 dBFS).

Ours: the Logic Control modes the manual describes for Logic (views, assignments, automation modes) are not taken up; the
Time Code display is left as it is. HUI is not offered: no maker's description of it is published.

Tests: `tst_mackie` (the parser, the fader scale, the handshake and a session on a virtual port, each message both ways),
`tst_control_surface` (a fake surface: the menus, opening on its port, faders, pans, solo and mute both ways, a
mapped button, the jog wheel, banks, None closing it).
