# Pop-up monitors and Resize Monitor to Image

Editing Guide 2025.12: p.379, p.381, p.383, p.393-395, p.400, p.480, p.495, p.1153, p.1161. Code:
`src/ui/popup_monitor.*` (the window), `src/ui/main_window_popup.cpp` (opening, picture, sound, Gang),
`Composer::setResizeToImage`. Test: `tst_popup_monitor`.

## Pop-up monitors

* "You can load several clips into pop-up monitors to view and mark clips in smaller, movable windows" (p.379). Each is
  a floating window of its own (`PopUpMonitor`), with its own monitor state: the Clip Name menu (the loaded clips, in
  load order with Alt, Clear Monitor and Clear Menu, p.394-395), a Master timecode tracking display (ours), the
  picture, a position bar and a row of buttons.
* Opening (p.394, p.1153): "Alt+double-click ... By default, the material opens in a pop-up monitor. If you have the
  'Double-click loads clip in' option in the Bin Settings dialog box set to 'New Pop-up Monitor,' the material opens in
  the Source or Record monitor", and a plain double-click the other way round. Each opens a new pop-up monitor (ours: a
  little below and right of the last one).
* The buttons (ours: the guide does not list a pop-up monitor's buttons): Step Backward One Frame, Play, Step Forward
  One Frame, Mark IN, Mark OUT, Clear Both Marks and Gang. They are user-selectable buttons (p.96-97: "Open a clip in a
  pop-up monitor" to map them); a mapped command the pop-up monitor does not carry out goes to the menus' handler.
  Mappings are not kept when the window closes (ours).
* Keys: the Keyboard setting's keys act on the pop-up monitor that has the keyboard: Play, J-K-L at 1, 2, 3, 5 and 8
  times (p.400), Play IN to OUT, the steps (10 frames, or 8 in 24-frame formats, p.398), Go to Start/End and the marks.
* Picture and sound, as the Source monitor's: a clip's frame through its adapters, a sequence composited from all its
  video tracks. One sound output: a pop-up monitor playing stops the Composer and the other pop-up monitors, and the
  Composer playing stops them. At normal speed forward the sound paces the picture.
* "Popup monitors always resize to the image size" (p.381): after a resize the window's height follows its width so
  the picture fills it.
* "Popup monitor timelines will also be green" with Show Source/Record colors in Composer (p.383): the position bar.
* Gang (p.495): "You can gang the Source monitor and any number of pop-up monitors with the Record monitor ... As you
  move through footage in one monitor, the footage in all other monitors freezes. The footage is updated when the play
  stops." A ganged pop-up monitor follows the Record monitor's moves (not a different sequence loaded), and its own
  moves (or what it played, at the stop) move the Record monitor, a ganged Source monitor and the other ganged pop-up
  monitors by as many frames. "Ganged" shows beside its Clip Name menu (ours).
* Tools > Clipboard Monitor (p.480): "Open the Clipboard as a pop-up monitor"; an empty Clipboard says so.
* Windows > Close All But Active (p.296): "To close all but active bins, scripts, and pop-up monitors": the pop-up
  monitors close, but one that is the active window.
* Not done: editing from a pop-up monitor (the guide describes none), Hide Video and other right-click commands in a
  pop-up monitor.

## Resize Monitor to Image

* "From the Composer menu, select Resize Monitor to Image. Right click in the Composer monitor and select Resize Monitor
  to Image. Select File > Settings ... Composer ... Viewer tab and select Resize Monitor to Image" (p.381); "When
  selected, the window size of the popup monitors or Composer window will be adjusted to exactly fit the aspect ratio of
  the project. If this option is not selected, the window size of the monitors can be any size, and the pillar boxing or
  letter boxing will be added around the image as needed" (p.1161).
* The three are one: the Composer setting's `resizeToImage`, shown checked in the Composer menu and the right-click
  menu. Ours: a floating Composer's window is fitted after each resize, taking off the width beside (or height above
  and below) its pictures; a docked Composer keeps the size its panel gives it.
