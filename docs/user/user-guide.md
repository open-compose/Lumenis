# Cutthulhu for Media Composer editors

This guide is for editors who already know Avid Media Composer. Cutthulhu works the way Media Composer's public guides
describe, so most of what you know carries over unchanged. This guide covers only what is different, and what you can
set up yourself: where files go, which settings to change, and what to install.

Settings are opened with **File > Settings**. In this guide, "Settings > Transcript > Transcription Model" means the
Transcript setting's Transcription Model option. Some settings belong to the project and some to you as a user; the
Settings window lists them together.

Cutthulhu is not made, sponsored or endorsed by Avid Technology, Inc., and is not affiliated with it. Avid's product and
feature names appear in this guide only to identify them, so that you can find their counterparts in Cutthulhu. They
are trademarks of Avid Technology, Inc.; the Trademarks section at the end lists them, with the other companies' marks
this guide mentions.

## 1. Versions and updates

* Versions are numbered by year and release: 2026.1, 2026.2, and so on. Help > About shows yours.
* **Help > Check for Updates...** tells you when a newer version is out and links to it. Cutthulhu never downloads or
  installs anything itself. It also checks once at start-up unless you turn off **Settings > Interface > General >
  Check for Updates at Startup**.
* This guide is installed with Cutthulhu, and **Help > User Guide** opens it. It is also beside the program: in the
  Start menu's Cutthulhu folder on Windows, on the disk image next to the application on macOS, and in the
  applications menu next to Cutthulhu on Linux (and in Cutthulhu's own right-click menu there).
* Releases are on the project's GitHub Releases page, with a checksum for every file (`SHA256SUMS.txt`). The packages
  are not signed; INSTALL.md, beside each release, says how to let each operating system open them.

## 2. Names that differ

Cutthulhu uses its own names for features whose Media Composer names are trademarks. The features work as Media
Composer's guides describe them. Every name in the Media Composer column is a trademark of Avid Technology, Inc.

| Media Composer | Cutthulhu |
| --- | --- |
| ScriptSync, ScriptSync AI | Script Alignment |
| PhraseFind, PhraseFind AI | Phrase Search |
| AutoCut | Speaker Cut |
| AutoSync | Sync Clips |
| Titler+ | Title Designer |
| AudioSuite | Audio Processing |
| SubCap | Subtitles |
| FrameFlex | Framing |
| MultiRez | Multi-Resolution |
| MultiGroup | Group of Groups |
| ExpertRender | Smart Render |
| FluidMotion, FluidBlur, FluidColorMap, FluidMorph, FluidFilm | Flow Motion, Flow Blur, Flow Color Map, Flow Morph, Flow Film |
| Illusion FX | Image FX |
| Intraframe | Frame Paint |
| AniMatte | Animated Matte |
| SpectraMatte, SpectraGraph | Spectral Key, Key Graph |
| PlasmaWipe | Gradient Wipe |
| Avid Pan & Zoom | Pan & Zoom |
| Interplay Transfer | Asset Transfer |
| AVX plug-ins | OpenFX (OFX) plug-ins (section 8) |
| AAX plug-ins | CLAP plug-ins (section 8) |

Cutthulhu is one product: the features Media Composer's guides mark "Symphony Option" are included, among them
the full colour correction (relationship corrections, Secondary and Channels groups, shapes, Spot Color Correction)
and Universal Mastering. What is still missing needs hardware: control surfaces (section 11).

**Help > Find Command...** finds any command by name, and the Command Palette works as in Media Composer.

## 3. Your folders

Cutthulhu keeps your own files in two folders. In this guide they are called your **local data folder** and your
**roaming data folder**. On macOS and Linux they are the same folder.

| | Local data folder | Roaming data folder |
| --- | --- | --- |
| macOS | `~/Library/Application Support/Open Compose/cutthulhu` | the same |
| Windows | `%LOCALAPPDATA%\Open Compose\cutthulhu` | `%APPDATA%\Open Compose\cutthulhu` |
| Linux | `~/.local/share/Open Compose/cutthulhu` | the same |

On macOS, `~/Library` is hidden: in the Finder, choose Go > Go to Folder and type the path. On Windows, type the path
into File Explorer's address bar.

What goes where:

| Folder | What it holds |
| --- | --- |
| Local data folder `\Whisper` | Speech-to-text models you add (section 4) |
| Local data folder `\Transcripts` | Every clip's transcript (kept outside the projects) |
| Local data folder `\Crash Reports` | Reports written when Cutthulhu closes unexpectedly (section 12) |
| Roaming data folder `\modules` | Optional modules (section 8) |
| Roaming data folder `\ColorManagement\LUTs` | LUTs shared by all your projects (section 10) |

**Projects and users** are kept where Media Composer keeps them, under Cutthulhu's own name:

| | Private projects | Shared projects | Users |
| --- | --- | --- | --- |
| macOS | `~/Documents/Cutthulhu Projects` | `/Users/Shared/Cutthulhu/Shared Cutthulhu Projects` | `/Users/Shared/Cutthulhu/Users` |
| Windows | `Documents\Cutthulhu Projects` | `C:\Users\Public\Documents\Shared Cutthulhu Projects` | `C:\Users\Public\Documents\Cutthulhu\Users` |
| Linux | `~/Documents/Cutthulhu Projects` | `/srv/Cutthulhu/Shared Cutthulhu Projects` | local data folder `/Users` |

Each user has a folder of their own in Users. It holds that user's settings and, as in Media Composer, their
`Title_Templates` folder for the classic Title Tool.

**Media** is kept in `Avid MediaFiles/MXF/<n>` on each media drive, the same layout Media Composer uses. To use folders
that are not at the top of a drive, add them in **Settings > Media Creation > Drive Filtering & Indexing > Set Custom
Media Paths...**.

## 4. Transcription (speech to text)

Transcripts, Phrase Search, Script Alignment, Create Script from Clip and Speaker Cut all use one speech-to-text
engine: whisper.cpp, an open-source program. Everything runs on your own computer; no sound is sent anywhere.

**What comes with Cutthulhu.** Every package carries whisper.cpp's program and its `base` model, so transcription works
without installing anything. It uses your graphics card where it can: through Metal on Apple silicon Macs, and through
Vulkan on Windows and Linux (NVIDIA, AMD and Intel drivers include Vulkan). Without a suitable card it uses the
processor.

**Larger models are more accurate.** The `base` model is small and fast. A larger model hears more words correctly,
especially with accents, noise or several people talking, but it takes longer.

| Model file | Size on disk | Speed | Accuracy |
| --- | --- | --- | --- |
| `ggml-tiny.bin` | 75 MB | fastest | lowest |
| `ggml-base.bin` (included) | 142 MB | very fast | fair |
| `ggml-small.bin` | 466 MB | fast | good |
| `ggml-medium.bin` | 1.5 GB | slower | very good |
| `ggml-large-v3-turbo.bin` | 1.5 GB | fast for its size | very good |
| `ggml-large-v3.bin` | 2.9 GB | slowest | best |

Models whose names end in `-q5_0` or `-q8_0` are compressed ("quantised") copies: smaller and faster, and very nearly as
accurate. Models with `.en` in their names understand English only.

### Adding a model

1. Download a model from **https://huggingface.co/ggerganov/whisper.cpp/tree/main**. Click the file's name, then
   "download". Choose a file whose name starts with `ggml-` and ends in `.bin`.
2. Put the file in the **Whisper** folder inside your local data folder (the table below). Make the folder if it is not
   there yet. Keep the file's name as it was downloaded: Cutthulhu reads the model's size from its name.
3. Start Cutthulhu again. Models added while Cutthulhu is running are found the next time it starts.

| | Whisper folder |
| --- | --- |
| macOS | `~/Library/Application Support/Open Compose/cutthulhu/Whisper` |
| Windows | `%LOCALAPPDATA%\Open Compose\cutthulhu\Whisper` |
| Linux | `~/.local/share/Open Compose/cutthulhu/Whisper` |

### Which model is used

Unless you choose one, Cutthulhu uses **the largest model it finds**, in the Whisper folder and among the models that
came with it:

* a bigger model before a smaller one (large, then medium, small, base, tiny);
* a full-size model before a compressed (`-q`) one;
* a model before its faster `turbo` version (so `large-v3` before `large-v3-turbo`);
* a newer large model before an older one (`large-v3` before `large-v2`).

### Choosing a specific model

To use a particular model instead of the largest, for example the faster `large-v3-turbo` when `large-v3` is also
there, open **Settings > Transcript > Transcription Model** and choose it. The menu lists every model found when
Cutthulhu started. **Largest Found**, the default, always follows the order above, so a model you add later is used
automatically. This is a project setting: each project can use a different model.

### Other transcription settings

* **Settings > Transcript > Language Hint**: the language spoken in the project's clips. "Multilingual" lets the model
  detect it. A new project's Language Hint can also be set in the Select Project window's New Project tab.
* **Settings > Transcript > Include all new bins in transcription** and **Pause background transcription while
  editing**: bins included in transcription are transcribed in the background while you are not editing.
* Progress is shown in **Tools > Background Queue Window**.

### Good to know

* Songs transcribe less well than speech: the models learn from speech, so sung words are often missed or written as
  "[Music]". A larger model helps.
* A model whose name ends in `-tdrz.bin` also marks where the speaker changes.
* If you build whisper.cpp's `whisper-cli` program yourself (for example, for a newer version or another graphics
  card), put it in the Whisper folder too. It is used instead of the one that came with Cutthulhu.
* If transcription cannot run, the message says what is missing and where it should be.

## 5. Speaker identification

Transcripts can say who is speaking. Cutthulhu finds the speakers with a second engine, sherpa-onnx, which comes in
every package with its models; there is nothing to install. It runs on your own computer, as transcription does.

* **Settings > Transcript > Identify Speakers** turns it on or off (on by default).
* **Settings > Transcript > Number of Speakers**: "Automatic", or the number of people you know are speaking (2 to 10).
  Giving the number makes the result much more reliable.
* **Settings > Transcript > Speaker Separation (Automatic)**: used when the number is Automatic. Lower values find more
  speakers; raise it if one person is being split into two, lower it if two people are being merged into one. The
  default is 50.
* To run it again on a clip with different settings, use **Identify Speakers Again** in the Transcript Tool's Fast menu.
  Names you have already given to speakers, and lines whose speaker you set by hand, are kept.
* Name speakers in the Transcript Tool, and manage the names for the whole project with **Settings > Transcript >
  Manage Speakers**.
* **Speaker Cut** (Media Composer's AutoCut) uses the speakers to cut between the camera angles of a group clip. Assign
  each speaker to a camera angle in the Transcript Tool first.

## 6. Codecs and media

Cutthulhu's packages follow US patent rules: they include no codec that needs a patent licence, and use your operating
system's codecs instead.

* **DNxHD and DNxHR**, the codecs of managed media, are in every package.
* **H.264, HEVC, ProRes and AAC** are decoded by your computer's hardware (VideoToolbox on macOS, Direct3D 11 on
  Windows, VA-API on Linux), and encoded by the system's encoders on macOS and Windows.
  * A computer without a hardware decoder for a clip shows the clip but cannot play it, and says why. Transcoding the
    clip on another computer, or to DNxHD, solves this.
  * The Linux packages cannot export H.264 or HEVC. MP4 files exported on Linux carry Opus sound where the system has no
    AAC encoder.
* **XAVC Intra and DNxUncompressed** cannot be chosen for managed media (there is no open-source encoder for them).
* **Long-GOP files** (most camera H.264 and HEVC) play slowly when edited directly. When you link them, Cutthulhu
  offers to transcode them to managed media; accepting gives smooth playback.
* If you build Cutthulhu yourself, it can use FFmpeg's own H.264, HEVC and ProRes where your local law allows. See
  BUILDING.md.

## 7. Projects, bins and moving work to and from Media Composer

Cutthulhu's projects, bins and settings are its own files. It cannot open Media Composer's `.avp` project files or
`.avs` settings files. To move work between the two programs:

| What | Into Cutthulhu | Out of Cutthulhu |
| --- | --- | --- |
| Media Composer bins (`.avb`) | **File > Open Bin**: opens a copy listed under Other Bins | Export to File, "Media Composer Bin" |
| AAF sequences and clips | Import through the Source Browser | File > Output > Export to File |
| EDL, ALE | Import EDL; shot logs through Import | List Tool; Export Bin |
| OpenTimelineIO, Final Cut Pro 7 XML | Import Media, or drop the file on a bin | Export to File |
| OMF 2.0 compositions (`.omf`) | Import through the Source Browser | Export to File, "OMFI 2.0" |
| BXF schedules (`.ssh`) | Import Media, or drop the file on a bin | File > Output > Send To, a BXF template |

OMF files are read and written as compositions that link to their media: media stored inside an OMF file is not read,
and OMF 1.0 files are not read.

Bins on shared storage (a NAS through SMB, NFS or AFP) are locked as Media Composer describes, so two Cutthulhu editors
cannot change the same bin at once. The locks are Cutthulhu's own: Media Composer does not see them, so do not edit
the same bins in both programs at once. Avid NEXIS is not supported.

## 8. Plug-ins and modules

**Video effects: OpenFX (OFX)**, in place of Media Composer's AVX. Install OFX plug-ins as their makers say; Cutthulhu
looks in the standard folders:

| | OFX plug-ins |
| --- | --- |
| macOS | `/Library/OFX/Plugins` |
| Windows | `C:\Program Files\Common Files\OFX\Plugins` |
| Linux | `/usr/OFX/Plugins` |

Other folders can be listed in the environment variable `OFX_PLUGIN_PATH`. Plug-ins appear in the Effect Palette under
their maker's name. A sequence that uses a plug-in that is not installed shows a blank effect icon, and the Console
(Tools > Console) says which plug-in is missing.

**Audio effects: CLAP**, in place of AAX. Cutthulhu looks in the standard CLAP folders:

| | CLAP plug-ins |
| --- | --- |
| macOS | `~/Library/Audio/Plug-Ins/CLAP` and `/Library/Audio/Plug-Ins/CLAP` |
| Windows | `%LOCALAPPDATA%\Programs\Common\CLAP` and `C:\Program Files\Common Files\CLAP` |
| Linux | `~/.clap` and `/usr/lib/clap` |

Other folders can be listed in `CLAP_PATH`. CLAP plug-ins work as track effects and in Audio Processing.

**Modules** add codecs and other services. Put module files in the **modules** folder in your roaming data folder, or
in the application's own `modules` folder (`Cutthulhu.app/Contents/PlugIns/modules` on macOS,
`C:\Program Files\Cutthulhu\bin\modules` on Windows, `/usr/lib/cutthulhu/modules` on Linux). Run
`cutthulhu --list-providers` to see what loaded, and why anything did not.

## 9. Optional tools you install yourself

A few exports use free tools that do not come with Cutthulhu. Without them the export says what is missing.

| Export | Tool needed | Where to get it |
| --- | --- | --- |
| AS-11 export, and AS-02 Export Volumes | `bmxtranswrap`, from bmx | https://github.com/bbc/bmx |
| IMF packages with sound | `raw2bmx`, from bmx | https://github.com/bbc/bmx |
| DCP (digital cinema) | `asdcp-wrap`, from asdcplib | https://github.com/cinecert/asdcplib |

Both projects are built from source; BUILDING.md gives the commands. Cutthulhu finds each tool if it is:

1. named in an environment variable: `LUMENIS_BMXTRANSWRAP`, `LUMENIS_RAW2BMX` or `LUMENIS_ASDCP_WRAP`;
2. in the same folder as the Cutthulhu program; or
3. on the system's PATH.

**OpenColorIO** is not in the packages either. Without it, OFX plug-ins work in the project's colour space, and LUTs in
CLF format cannot be installed. Cutthulhu built yourself with OpenColorIO installed (BUILDING.md) has both.

## 10. Effects and colour

* **LUTs.** **Settings > Color Management > Select LUT file** installs a LUT (`.cube`, `.3dl`, Autodesk and others).
  **Installed LUTs** chooses whether the project's own LUTs, your shared LUTs, or both are offered. A project's LUTs are
  kept in its `LUTs` folder; shared ones in your roaming data folder's `ColorManagement\LUTs`. Installed LUTs are listed
  with the word "External" before their names.
* **Gradient Wipe** (PlasmaWipe) comes with its own gradients. To add your own greyscale images, as Media Composer's
  PlasmaWipe folders hold, list their folders in the environment variable `LUMENIS_PLASMAWIPES`.
* **Lottie animations.** The Lottie Effect is in the Effect Palette's **Generator** category. Apply it to a clip, or to
  filler on an empty track above your picture, then click **Select Lottie File** in the Effect Editor. **Edit Lottie**
  changes the animation's text, fonts and speed. Fonts come from the fonts installed on your computer.
* **The graphics card.** Effects and the monitors' pictures use the graphics card where it is faster than the
  processor; this needs no setting. If pictures look wrong, try:
  * **Settings > Render > Disable GPU effects**, which does all effect work on the processor; or
  * **Settings > Video Display > Open GL Hardware Preview DVE effects with > Software OpenGL**.

## 11. Hardware

* **Video input and output cards** (AJA, Blackmagic Design) and tape decks are not supported yet: they need their
  makers' development kits, and will come as modules. Until then the Digital Cut tool records onto, and the Capture
  tool (File > Input > Tape Capture) captures and logs from, "tapes" kept in folders: list the folders in the
  `LUMENIS_TAPE_DECKS` environment variable, separated as in `PATH`. Clip > Batch Capture and Clip > Decompose work with
  the clips logged or captured from them.
* **Newsroom systems**: the NRCS tool (Tools > NRCS Tool) takes running orders and stories from a newsroom system that
  speaks the MOS Protocol: register this computer as a MOS device on the newsroom system (its MOS ID is the computer's
  name unless Settings > User > NRCS says otherwise) pointing at port 10541, then click Connect. Other newsroom systems
  need a plug-in module.
* **Audio Punch-In** records from your computer's sound input. macOS asks for permission the first time.
* **Control surfaces**: a surface that speaks Mackie Control over MIDI works directly: in Settings > User > Controller
  choose Mackie Control and the MIDI port it is on, then Edit Settings maps its function buttons to commands. Its faders,
  knobs, solo and mute buttons move the Audio Mixer, and its transport buttons and jog wheel play and step. Avid's own
  controllers (such as Avid Artist Color) use protocols Avid does not publish, so they need a plug-in module.

## 12. When something goes wrong

* **Messages and the Console.** A command that cannot run says why in a message, and the same line goes to the
  Console (Tools > Console, Ctrl+6; Command+6 on macOS).
* **Crash reports.** If Cutthulhu closes unexpectedly, it writes a report in the **Crash Reports** folder in your local
  data folder. The next time it starts it says so, with **Show Folder** and **Report on GitHub...**, which opens a
  filled-in issue you can read before sending. Nothing is sent unless you send it.
* **Language.** **Settings > Interface > General > Language** changes the interface language the next time Cutthulhu
  starts. German, French, Italian and Irish are drafts waiting for review by native speakers; please report wording
  that is wrong.

### Environment variables

Environment variables are for diagnosing problems and for unusual setups. Most people never need them.

| Variable | What it does |
| --- | --- |
| `LUMENIS_NO_GPU=1` | Never use the graphics card |
| `LUMENIS_NO_OFX=1` | Do not load OFX plug-ins (for a plug-in that crashes on loading) |
| `LUMENIS_NO_CLAP=1` | Do not load CLAP plug-ins |
| `LUMENIS_NO_OCIO=1` | Do not use OpenColorIO |
| `LUMENIS_NO_UPDATE_CHECK=1` | Do not check for updates at start-up |
| `LUMENIS_WHISPER` | The `whisper-cli` program to use |
| `LUMENIS_WHISPER_MODEL` | The model file to use, overriding **Settings > Transcript > Transcription Model** |
| `LUMENIS_DIARIZE` | The speaker identification program to use, in a folder with its models |
| `LUMENIS_TRANSCRIPTS` | Where transcripts are kept |
| `LUMENIS_CRASH_DIR` | Where crash reports are written |
| `LUMENIS_SHARED_LUTS` | Where shared LUTs are kept |
| `LUMENIS_PLASMAWIPES` | Folders of Gradient Wipe images |
| `LUMENIS_MEDIA_DRIVES` | Extra folders to use as media drives |
| `LUMENIS_SHARED_BINS` | `all` to lock every bin as if on shared storage; `none` never to |
| `LUMENIS_BMXTRANSWRAP`, `LUMENIS_RAW2BMX`, `LUMENIS_ASDCP_WRAP` | The tools in section 9 |
| `OFX_PLUGIN_PATH`, `CLAP_PATH` | More plug-in folders (section 8) |
| `CUTTHULHU_MODULE_PATH` | More module folders (section 8) |

Separate several folders with `:` on macOS and Linux, and `;` on Windows. On Windows, set variables in System
Properties > Environment Variables. On macOS, a program opened from the Finder does not see variables set in a
Terminal; start Cutthulhu from the Terminal (`open -a Cutthulhu`) after setting them, or use `launchctl setenv`.

## Trademarks

Cutthulhu is not made, sponsored or endorsed by Avid Technology, Inc., or by any other company named here, and is not
affiliated with them. Their names appear in this guide only to identify their products, features and formats.

Avid, Media Composer, Symphony, Interplay, Avid NEXIS, Avid Artist, Avid DNxHD, Avid DNxHR, AVX, AAX,
AudioSuite, AutoCut, AutoSync, AniMatte, ExpertRender, FluidMotion, FluidBlur, FluidColorMap, FluidMorph, FluidFilm,
FrameFlex, Illusion FX, Intraframe, MultiGroup, MultiRez, OMF, Avid Pan & Zoom, PhraseFind, PlasmaWipe, ScriptSync,
SpectraGraph, SpectraMatte, SubCap and Titler+ are trademarks or registered trademarks of Avid Technology, Inc. or its
subsidiaries in the United States and/or other countries.

Apple, macOS, Finder, Final Cut Pro, ProRes, VideoToolbox and Metal are trademarks of Apple Inc., registered in the U.S. and other
countries. Microsoft, Windows, File Explorer and Direct3D are trademarks of the Microsoft group of companies. Linux is
the registered trademark of Linus Torvalds in the U.S. and other countries. GitHub is a trademark of GitHub, Inc.
AJA is a trademark of AJA Video Systems, Inc. Blackmagic Design is a trademark of Blackmagic Design Pty. Ltd. XAVC is a
trademark of Sony Group Corporation. Vulkan is a registered trademark of the Khronos Group Inc. OpenGL is a registered
trademark of Hewlett Packard Enterprise, used under license by the Khronos Group Inc. NVIDIA is a trademark of NVIDIA
Corporation. AMD is a trademark of Advanced Micro Devices, Inc. Intel is a trademark of Intel Corporation or its
subsidiaries. Mackie and Mackie Control are trademarks of LOUD Audio, LLC. Other names are trademarks of their respective
owners.
