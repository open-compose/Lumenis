# Custom Media Paths (15.6)

Media Composer 2026.12's Custom Media Paths: "2026.12 guide p.N" is the 2026.12 Editing Guide, "What's New p.N" Media
Composer 2026.12's What's New.

Code:
* `src/media/custom_media_paths.*`: `media::CustomMediaPath`, `customPathStatus`, `customPathRefusal`, the process-wide
  list (`setCustomMediaPaths`) that `media::mediaDrives()` adds, `searchedMediaDrives`, and the removed folders
  (`setWithdrawnMediaFolders`, `isWithdrawnMedia`) that `FrameCache::isOnline` reports offline.
* `src/ui/custom_media_paths_dialog.*`: the window.
* `src/ui/main_window_media_paths.cpp`: `MainWindow::setCustomMediaPaths`, `applyCustomMediaPaths`,
  `storeCustomMediaPaths`.
* Test: `tst_managed_media customMediaPaths`.

## What it does

* "Custom Media Paths allow you to specify additional folders that Media Composer searches for Avid MediaFiles. Custom
  Media Paths also appear as available destinations in Media Creation Settings for supported operations such as
  importing, transcoding, rendering, and creating mixdowns" (2026.12 guide p.135).
  * Each Online folder is a media drive named after the folder, so every drive menu offers it (Media Creation, Import,
    Transcode, Render, the mixdowns, titles and motion effects) and media is made in its "Avid MediaFiles" folder.
  * File > Media > Load Media Database and Refresh Media Directories search the drives and the Online (read only)
    folders (`searchedMediaDrives`).
* Opening it: "With a project open, choose File > Media > Set Custom Media Paths... Or open the Media Creation settings and
  click Set Custom Media Paths..." (What's New p.8); the menu picture on 2026.12 guide p.136 puts it after Load Media
  Database. Ours: the button is on the Media Creation setting's Drive Filtering & Indexing tab (the guide does not say
  which tab). "You must have a project open to set custom media paths" (What's New p.9): without one, a message.
* The window (the picture on What's New p.8): its text, the Name, Folder and Status columns, Add..., Remove, Rescan,
  Rescan All Drives and Close. Each change is kept at once (ours: the window has no OK). Name is the folder's own name.
* "The Status column shows one of the following: Online — The folder is available and you can write to it. Online (read
  only) — The folder is available, but you cannot write to it. Media Composer still searches it for Avid MediaFiles.
  Offline — The folder is not currently available. Offline (other platform) — The path was added on the other operating
  system (macOS or Windows) and is not available on this system" (What's New p.8). Each path keeps the system it was
  added on (Linux too, ours), so one project's list can hold folders of each.
* "Click Rescan to rescan the selected folder, or Rescan All Drives to rescan all media locations": Rescan updates the
  row's status; Rescan All Drives every status, then loads the media database again.
* "To remove a custom media path ... Media stored in the folder goes offline in the project. No files are deleted from
  the folder" (What's New p.8). The removed folder is kept in the setting (`withdrawnMediaPaths`); managed clips whose
  media is in it are offline in this project until the folder is added again (ours: how long it stays offline is not
  said).
* "The list of custom media paths is saved with the project via the Media Creation settings" (What's New p.9): the
  project's Media Creation setting holds it (`customMediaPaths`), so Site settings can carry it too, as the 2026.12
  guide p.135 says ("can be shared through Site settings").
* "A custom media path must be a folder on a local drive or a mounted network volume ... You cannot add the root of a
  drive, a folder inside an Avid MediaFiles folder, a folder that is nested inside or contains another custom media path,
  or a volume that is linked through AMA" (What's New p.9). Each refusal says which rule. There is no volume linking
  here (linked files are linked one by one or as image sequences), so the last rule has nothing to refuse.
* "If multiple users are working in a shared project, all users should have access to the same custom media paths.
  Media stored in a custom media path that is unavailable on another workstation can appear offline" (p.137): a path
  that is not there shows Offline and is not a drive.

## Not done

* "Do not remove a custom media path while a capture, render, or transcode is in progress": not checked.
* "Custom Media Paths is not available on Media Composer systems connected to a MediaCentral Production Management
  workgroup": there is no such workgroup here.
* "Offline (other platform)" with one project used on Windows and the Mac is for the owner to check.
