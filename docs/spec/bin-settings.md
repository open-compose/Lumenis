# The last Bin settings (UI completion pass U3h) and the 2026.12 bin options (15.1)

Pages are the Editing Guide's.

Code: `BinAppearance::frameBorders`, `frameIcons`, `localMediaIcons`, `typeColor` and `mediaTint`
(`src/ui/bin_view.*`, drawn by the Frame view's delegate and the icon column);
`media::MediaDatabase::hasMixedResolution`; `WorkspaceManager::setExtras` (`src/ui/workspace.*`) with
MainWindow's single floating Bin Containers. Test: `tst_bin_settings`.

## Frame View (p.1154)

* "Show Border Colors: Use color based on object type displays a colored border around the following:
  Blue - Precomputes and source side motion effects; Green - Master clips; Dark Green - Subclips and Group
  clips; Red - Sequences; Purple - Media files in the Media Tool." Ours: motion and rendered effects blue,
  master and audio clips green, subclips and groups dark green, sequences red; other objects have no
  border. The Media Tool has no Frame view, so purple is not used.
* "Show Border Colors: Use clip color, assigns the same colors you assigned to clips in Text View to items
  in Frame View": the clip colour (p.264); none without one.
* "Show icons displays the applicable bin item icon": ours, in the corner of a frame with a picture, and in
  the middle of a frame without one. Off, frames without a picture are plain black.

## Show local media icons (p.1154)

* "Clip icons will appear blue to indicate the media is local or pink to indicate mixed resolution." The
  clip's icon in the Text view. Ours: local means every one of the clip's media files is there and none is
  on shared storage (`model::isSharedLocation`, docs/spec/bin-locking.md); mixed resolution means the media
  database holds video media of the clip's MobID at more than one resolution, which takes precedence.

## Save single floating Bin Containers in Workspaces (p.1153)

* "Select this option if you want a floating Bin Container that is not tabbed or paneled with other tools
  or Bin Containers to be saved into a workspace": a floating Bin Container holding one bin is kept with
  the workspace's layout (saved and last known), with its bin and place, and floats again when the layout
  is applied. Floating Bin Containers with several bins, and bins not in the layout, are left as they are
  (ours). Off, workspaces keep no Bin Containers.

## Bin Left Lock (2026.12 guide p.272-273; 15.1a)

Code: `BinDisplay::leftLock`/`leftLockAfter` (`src/model/bin.*`), `BinView::LeftLock` (`src/ui/bin_left_lock.*`),
`BinView::leftLockShown`/`setLeftLockShown`/`setLeftLockAfter`/`lockedTable`, `BinAppearance::leftLock`, the Bin
menu's `bin.left_lock` through `MainWindow::toggleBinOption` (`src/ui/main_window_bin_options.cpp`). Test:
`tst_bin_settings leftLock`.

* "Use the Bin Left Lock to lock the columns when performing horizontal scrolling. Move the Bin Left Lock to the
  column location you want to lock in place. When you use the horizontal scroll bar ... the columns to the left of
  the Bin Left Lock remain in place" (p.272): the columns up to the lock stay at the bin's left while the others
  scroll under them. Ours: Qt's table has no frozen columns, so a second table with the same model, selection and
  delegate lies over the locked columns (as Qt's own "frozen column" example), its widths and rows kept in step;
  its clicks, keys, double-clicks and right-click menus are the bin table's. Its headings are not moved by dragging
  (the bin's own header moves them), so the two cannot fall out of step.
  The second table costs: it takes its row height before the model and is changed only for what differs (opening a
  bin of 10,000 clips, `lumenis_bench bin_show_10k`, rose by half with 15.1 until then).
* "In the example above, the Bin Left Lock is at the Track Formats column ... the Name and Track Formats columns
  remain locked": the bin keeps the heading the lock follows (`leftLockAfter`, Name to start with); a heading the
  bin no longer shows falls back to Name. The lock's handle, a bar in the highlight colour at the locked columns'
  right edge, is dragged to another column's right edge (ours: the guide shows the lock but not how it is drawn;
  the edges are taken as the columns lie with no scrolling, and the locked columns never take the whole width).
* "With the bin active in Text View, choose Bin > Show Left Lock (or Hide Left Lock)", or from the bin's right-click
  or Fast menu (p.273; What's New 2026.12 p.11): one Bin menu item whose text follows the active bin, dimmed when
  that bin is not in Text view; "The Left Lock is available only in Text View." Kept in the bin, which reopens with
  it; bins saved before 15.1 show it, as new ones do by default.
* The Interface setting's Bins tab: "Show Bin Left Lock by default for new Bins" (selected by default) and "Override
  Left Lock for all Bins to be" Visible or Hidden (not selected). "If the Override option is enabled, Show Left Lock
  and Hide Left Lock in individual bins might not have an effect" and "Media Composer displays a warning" (p.273;
  What's New 2026.12 p.12): with the override on, the item leaves the bin as it is and says why through
  `reportFailure`.

## Audio waveform thumbnails (2026.12 guide p.252-255; 15.1b)

Code: `BinDisplay::waveformThumbnails`, `media::waveformThumbnail` (`src/media/waveform.*`),
`BinAppearance::waveformPicture` and `waveformThumbnails`, `BinView::waveformThumbnailsShown`/
`setWaveformThumbnailsShown`/`waveformsReady`, `MainWindow::binWaveformPicture` with its own `media::WaveformCache` in
the project's WaveformCache folder. Tests: `tst_waveform thumbnail`, `tst_bin_settings waveformThumbnails`.

* "Audio-only clips can display an audio waveform thumbnail instead of a representative video frame" in Frame view
  (p.252), and "in place of a representative video frame" in Script view (p.255): master clips, subclips and audio
  clips whose media has sound and no picture. Ours: the whole clip, each column of the picture from the middle up and
  down to the loudest of the clip's channels there, in blue on black, as the What's New's picture shows (p.9).
* "Select Bin > Show Audio Waveform Thumbnails (or Hide Audio Waveform Thumbnails)", or from the bin's right-click or
  Fast menu (p.253; What's New 2026.12 p.10): kept in the bin like the Left Lock, one Bin menu item following the
  active bin.
* "While a waveform thumbnail is being generated, a grayscale placeholder is displayed. If media is offline, the
  thumbnail displays "Audio Offline."" (p.253); "the thumbnail is displayed in gray with the label "Audio Offline""
  (What's New 2026.12 p.10). The waveforms are worked out on the cache's thread and kept in the WaveformCache folder
  as the Timeline's are (docs/spec/waveforms.md), so a clip seen in the Timeline is drawn at once. A sound that
  cannot be read stays grey.
* The Interface setting's Bins tab: "Show audio waveform by default for new Bins" (selected by default) and
  "Override audio waveform for all Bins to be" Visible or Hidden (not selected), with the same warning as the Left
  Lock's (What's New 2026.12 p.10). The 2026.12 guide does not list these four options in its settings tables.
