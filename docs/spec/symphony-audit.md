# Symphony Option items in the guides (8.7d)

Media Composer's guides mark features of the Symphony Option "(Symphony Option)" or "(Media Composer | Symphony
Option)". We build one product, so each is either built, planned or decided against. The audit (2026-11-10) went
through every mention in the 2025.12 Editing Guide (36 lines) and FX Guide (216).

## Editing Guide

| Item | Page | Status |
| --- | --- | --- |
| Popup Report on AAF Import, Report As Comma Separated (CSV) | p.237-238 | Phase 9: the Import setting's popup report is not built yet, CSV with it. |
| Changing a Frame view's represented frame by jogging or shuttling with the mouse (Home/End too) | p.251 | Built (8.7d3, with K+L, K+J, Home and End; docs/spec/ui-inventory.md section 9). |
| Smooth audio scrubbing with the mouse: Mouse Jog and Mouse Shuttle on the Play tab ("You can also use the mouse to perform smooth audio scrubbing of selected tracks") | p.402-403, p.675 | Built (8.7d2, docs/spec/composer-display.md). |
| Command\|8 and MCS-3000X with separate solo and mute buttons | p.699 | Control surfaces: `ext::ControlSurfaceProvider` and the Controller setting (16.6a, docs/spec/control-surfaces.md); the devices' protocols are Avid's, so they come as vendor modules. |
| "All output options for PAL and NTSC are available to you" in the Digital Cut tool | p.933 | Ours: Media Composer's rule, the project's own family only (8.7c2b, watch list). |
| Conversion between video formats, title resizing included, "handled automatically by your Avid input/output hardware" | p.933 | Hardware modules (7.3c). |
| Preparing titles for the online session in more than one aspect ratio | p.989 | Done (9.5): the Save Title dialog's 16:9 and 4:3, a clip for each (docs/spec/title-tool.md). |
| Conforming: secondary colour correction, SpectraMatte, Symphony's colour corrections opened on Media Composer | p.995-996 | Ours has one colour correction with all of Symphony's groups (6.10), so a sequence keeps every correction. |
| Font replacement ("Redefining a Font Replacement") | p.993-994 | Built (8.7d1, docs/spec/title-tool.md "Font replacement"). |
| Reinserting pulldown for NTSC on 23.976 projects | p.1287 | The Digital Cut's output formats (8.7c2b). |
| HD Universal Mastering (converting 24p NTSC to 1080p/23.976, remastered audio, digital cuts at another rate) | p.1294-1299 | Built (8.7c1a, 8.7c2a, 8.7c2b). |

## FX Guide

Every Symphony mention is colour correction: relationship corrections and the Correction Type menu, the Luma Ranges
and Levels and Secondary groups, Channel Blending, the Tab buttons, Automatic Effect Templates, the Timeline's colour
correction display and indicator lines, Managing Color-Corrected Sequences, shape-based correction, Spot Color
Correction, NaturalMatch and the Color Match control, the Correction settings marked Symphony. All are built (6.10a to
6.10e). Avid Artist Color's controls (ch.25, p.744 on) can come through the control surface hook (16.6a) as a vendor module: EUCON is Avid's.
