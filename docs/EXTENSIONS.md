# Extensions, licensed components and hooks

Many features depend on technology that is patented, licensed, or owned by
someone else: codecs, plug-in formats, speech recognition, storage clients. We
handle all of these the same way.

1. **Open source first.** Where a legal open-source implementation exists, we
   bundle it. Its licence must be compatible with GPLv3 and with commercial
   distribution.
2. **Then what the OS (or a driver) already licenses.** If the OS or a vendor
   driver ships a properly licensed implementation (VideoToolbox, Media
   Foundation, VA-API, a capture card driver), we call it. We do not
   redistribute it.
3. **Otherwise, a hook.** Anything that needs a licence or SDK we don't have
   yet gets an extension point now. Support can then be added later as a
   separately built module, if a deal is made, without changing the
   application.

## How the hooks work

* **Providers** (`src/ext/include/cutthulhu/ext/provider.h`). Every capability
  is an interface derived from `Provider`. Each provider declares:
  * its `Category`;
  * its `LicenseTier`: `OpenSource`, `OperatingSystem` or `ThirdParty`;
  * a runtime `probe()`, which reports whether the framework exists, the
    licence is active and the hardware is present;
  * a `priority`.

  The `ProviderRegistry` returns the usable providers for a job, best first.
  Users can switch individual providers off, for example to force software
  decoding.
* **Interfaces defined so far:**
  * `CodecProvider` (`codec.h`): decoders and encoders;
  * `TranscriptionProvider` (`transcription.h`): speech-to-text;
  * `PluginHostProvider` (`plugin_host.h`): OFX, AVX, CLAP, VST3 and AAX
    discovery.
    Audio plug-ins process through `media::AudioEffect`
    (`src/media/audio_fx.h`): a host registers its plug-ins with
    `media::registerAudioEffects`, and they appear with the built-in effects
    as Audio Track Effects (docs/spec/track-effects.md) and in the AudioSuite
    tool's Plug-In Selection menu, run offline (docs/spec/audiosuite.md). The
    CLAP host (`src/media/clap_host.*`, `org.cleveraudio.clap-host`) is built
    in (docs/spec/clap-host.md). Avid's own AudioSuite plug-ins (its AAX
    format) wait for the AAX bridge; the AudioSuite tool offers our own
    processes meanwhile.
    Video plug-ins: the OpenFX host (`src/media/ofx_host.*`,
    `org.openeffects.ofx-host`) is built in (docs/spec/ofx-host.md). Its
    plug-ins join the Effect Palette in their vendor's category.

  Video I/O devices and shared storage are reserved as categories. They get
  interfaces in their phases.
* **Modules** (`module_abi.h`, `module_loader.h`). A module is a shared library
  that exports `lumenis_module_info` and `lumenis_module_register`. The loader:
  * checks the module's ABI version and C++ toolchain before calling into it;
  * refuses duplicates;
  * never unloads a module, because providers it created may still be in use;
  * reports every failure. `cutthulhu --list-providers` shows the reasons.

  Module authors compile against the `lumenis::module_sdk` CMake target only.
  `tests/ext/test_module.cpp` is a complete example, and the tests prove it
  loads and works across the library boundary on every platform.
* **Search paths.** Modules are found in `CUTTHULHU_MODULE_PATH`, the
  application's own `modules` directory and the per-user `modules` directory.
  See [INSTALL.md](../INSTALL.md).

## Capability matrix

This table is the plan of record for each patent- or licence-sensitive
capability. Entries marked † must be reviewed by counsel before they ship in
an official build.

| Capability | Bundled open source | OS / driver provided | Third-party hook (needs a deal) |
|---|---|---|---|
| H.264 / AVC | — † (FFmpeg can decode it; patent pool) | VideoToolbox, Media Foundation, VA-API / Vulkan Video; or a system FFmpeg the user installed | Licensed codec pack |
| HEVC / H.265 | — | VideoToolbox, Media Foundation (HEVC extension), VA-API | Licensed codec pack |
| ProRes | Decode via FFmpeg † | VideoToolbox (Apple-licensed encode + decode on macOS) | Apple ProRes licence for Windows/Linux encode |
| ProRes RAW, BRAW, R3D, ARRIRAW | — | Vendor runtime installed by the user (Blackmagic RAW, RED SDK, ARRI) where the vendor's terms allow dynamic loading | Vendor SDK modules |
| DNxHD / DNxHR (SMPTE VC-3) | FFmpeg encode + decode (allowed in releases: the owner's decision, 2026-11-15) | — | — |
| XDCAM / IMX (MPEG-2), DV, MJPEG | FFmpeg (MPEG-2 patents have expired) | — | — |
| AVC-Intra, XAVC | — † (H.264 profiles) | As H.264 | As H.264 |
| JPEG 2000 | OpenJPEG (BSD) | — | Kakadu (commercial, faster) |
| AV1, VP9 | dav1d, libaom, libvpx (BSD) | Hardware via OS | — |
| CineForm | GoPro CineForm SDK (open source) | — | — |
| PCM, MP3, FLAC | Built in / FFmpeg (MP3 patents have expired) | — | — |
| AAC | — † | AudioToolbox, Media Foundation | fdk-aac or a licensed encoder |
| AC-3 / E-AC-3 / Atmos | AC-3 decode via FFmpeg (patents have expired) † | OS decoders | Dolby licence |
| MXF OP-Atom / OP1a | bmx (BSD-3) + our own code | — | — |
| QuickTime / MP4 | FFmpeg libavformat (LGPL) | — | — |
| AAF | Our own implementation, modelled on pyaaf2 (MIT) | — | — |
| ScriptSync / PhraseFind equivalent | whisper.cpp (MIT) with Whisper models (MIT), plus our own transcript / phonetic index | Apple Speech framework, Windows speech | Commercial engines or cloud ASR |
| Transcripts' Speaker IDs (who spoke when, Phase 14) | sherpa-onnx (Apache-2.0) with pyannote's segmentation (MIT) and 3D-Speaker's CAM++ (Apache-2.0) models, through our `lumenis-diarize` (`media::SherpaDiarizer`) | — | Other engines through `ext::DiarizationProvider` (lumenis/ext/diarization.h), such as a licensed one the user installs |
| Effect plug-ins | OpenFX host (BSD) | — | AVX bridge (Avid SDK) |
| Audio plug-ins | CLAP host (MIT; built in since 5.5b); VST3 host (check the SDK licence when we start, since Steinberg has moved it to an open licence) | Audio Units (macOS) | AAX bridge (Avid SDK) |
| Pro Tools Session export (.ptx, Editing Guide p.872-878) | AAF for Pro Tools (p.871-872) | — | Avid's unpublished .ptx format, through a provider |
| Colour management | OpenColorIO (BSD), ACES; optional, for OFX plug-ins since 6.11c3 (docs/spec/ofx-host.md) | — | — |
| Export to Device (XDCAM disks, P2 cards; p.883-884, p.901) | XDCAM disks seen as folders (`media::XdcamDiskProvider`, 7.2b) | A drive or deck the OS mounts | P2 cards and networked decks through `ext::ExportDeviceProvider` (lumenis/ext/export_device.h): the P2 clip metadata is Panasonic's, not published |
| Audio CD tracks (p.215, p.1198) | — | macOS's AIFF tracks (cddafs), gvfs's WAV tracks on Linux, Windows' CD-ROM driver for ".cda" tracks (`media::audio_cd`, 9.2d) | Other drives or disc images through `ext::AudioCdProvider` (lumenis/ext/audio_cd.h) |
| Newsroom systems (the NRCS tool, p.1002-1034) | The MOS Protocol, our own (`interop::mos`, `ui::MosServer`, 16.7) | — | Systems with unpublished protocols through `ext::NrcsProvider` (lumenis/ext/nrcs.h) |
| Record decks (Digital Cut, p.926-938) | Tapes kept in folders (`media::FolderTapeDeckProvider`, 7.3a) | — | RS-422 decks and decks behind AJA or Blackmagic hardware through `ext::DeckProvider` (lumenis/ext/deck.h) |
| Video I/O hardware (the Video Output tool through `ext::VideoOutputProvider`, lumenis/ext/video_output.h) | AJA NTV2 SDK (MIT) | Blackmagic Desktop Video driver (installed by the user) | Other vendors' SDKs |
| Control surfaces (Avid Artist Color and Artist Mix, FX Guide ch.25; Command\|8 and MCS-3000X, Editing Guide p.699) | Mackie Control over MIDI, our own (`media::MackieControlProvider`, 16.6b) | MIDI and HID through the OS | `ext::ControlSurfaceProvider` (lumenis/ext/control_surface.h, 16.6; docs/spec/control-surfaces.md): the 002, Command\|8 and EUCON protocols are Avid's, so those come as vendor modules |
| Shared storage | Bin locking on any NAS/SAN; Copy Media to any drive or folder (8.7a2) | — | NEXIS client, MediaCentral: workspaces and Distributed Processing proxy jobs through `ext::SharedStorageProvider` (lumenis/ext/shared_storage.h) |

FFmpeg rules:
* The build option `LUMENIS_PATENT_CODECS` decides whether the dagger codecs
  are used (`src/media`, `isPatentCodec`). It is on for development and test
  builds (the owner's decision, 2026-10-17) and off for official releases
  until counsel signs off. When it is off, FFmpeg's own implementations of
  them are not used: the operating system's or a driver's codecs decode and
  encode those streams where there are some (hardware decoders through
  FFmpeg's hwaccels, VideoToolbox, AudioToolbox, Media Foundation), and the
  rest are probed but not decoded or encoded (the owner's decision,
  2026-11-15; docs/spec/release-codecs.md). `LUMENIS_PATENT_CODECS_OFF=1`
  gives that policy at run time.
* Official builds link FFmpeg dynamically.
* FFmpeg is configured LGPL-only (`--disable-gpl --disable-nonfree`), with the
  encoders marked † left out until counsel signs off. The † decoders stay
  compiled in, because FFmpeg's hardware decoding (VideoToolbox, D3D11VA,
  VA-API) goes through them, and the policy refuses their software decoding
  (docs/spec/release-codecs.md, "Watch").
* A `system-ffmpeg` provider can load a libavcodec the user installed
  themselves, as Linux distributions and RPM Fusion ship it. That user's
  rights then cover the codecs it contains.

## Licensing of third-party modules

The application is GPLv3. Under the FSF's reading, a proprietary module
loaded into the same process and sharing C++ objects with the application
forms a combined work. That is a problem for modules built on proprietary
SDKs, such as AAX or AVX bridges. OS frameworks are not affected, because
GPLv3's System Library exception covers them. There are two ways to make
proprietary modules possible:

1. **A GPLv3 section 7 additional permission (a "module exception").** It lets
   modules that use only the module ABI be distributed under any licence.
   Only the copyright holders can add it, so it must be added before outside
   contributions arrive, or be covered by a CLA.
2. **Out-of-process bridges.** The proprietary code runs in a separate helper
   process and talks to a small open-source module over IPC. Avid's own AAX
   hosting rules may require this kind of sandboxing anyway.

The module ABI supports both. Choosing between them is a project-owner
decision; see ROADMAP §2.2.
