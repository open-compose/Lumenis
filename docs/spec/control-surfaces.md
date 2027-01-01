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

## Still to come

16.6b, Mackie Control over MIDI as a provider of ours, needs the protocol's public description (the Logic Control
manual's MIDI implementation, Apple's Control Surfaces Support guide) and a MIDI layer on each system.

Test: `tst_control_surface` (a fake surface: the menus, opening on its port, faders, pans, solo and mute both ways, a
mapped button, the jog wheel, banks, None closing it).
