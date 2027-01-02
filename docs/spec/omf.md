# OMF Interchange (ROADMAP 16.9)

Sources: the OMF Interchange Specification Version 2.1 (Avid Technology, 1997, published for anyone to implement; read
2027-01-02 from the copy the owner pointed to), and for the Bento container's layout, which that specification leaves
to Apple's Bento Specification 1.0d5 (not reachable from here), the facts as Deck2OMF's documentation names them
(David A. Gatwood, 2004, GPLv2: read for the format only, no code taken). Guide: Export As OMFI 1.0 and OMFI 2.0
(Editing Guide p.1173); OMF compositions imported as AAF ones are (p.547).

## What is read and written

OMF 2.0 and 2.1 compositions: composition, master and source mobs with their tracks and the segments in them. OMF files
are written as OMF 2.0, composition only: the mobs link to their media by their MobIDs and locators. Not done:

* OMF 1.0 files, read or written: their object model (TRAK and TRKG classes) is not in the 2.1 specification, which
  lists only what changed (Appendix D). Export As "OMFI 1.0" stays dimmed.
* Media data inside OMF files (MDAT objects with AIFC, WAVE, TIFF and JPEG data), and the Media Creation setting's OMF
  media (Media Type OMF, WAVE (OMF), AIFF-C (OMF)), which would need Media Composer's own OMF media conventions.
* Effect parameters (effect slots with non-negative ArgIDs, control and varying values): effects come with their
  kinds and inputs only, as the import notes.

## The container (`src/interop/bento.*`)

A Bento container ends with a 24-byte label: the magic bytes A4 43 4D A5 48 64 72 D7 (reversed in a little-endian
container), flags, the TOC's block size in KB, the version, and the table of contents' offset and size. The TOC is a
run of entries, a code byte and its fields, in blocks that no entry crosses: new object (object, property and type
IDs), new property, new type, a value at a 32- or 64-bit offset with its length, the same value going on at another
offset, a value of up to 4 bytes held in the entry, a value's reference list, end of block, and filler. Objects below
0x10000 are Bento's own: 1 is the TOC object (OMF writers keep the OMF header's properties on it), 23 and 24 the
objects naming types and properties (their value, of type 21, is the name), 31 and 32 reference lists (pairs of a
4-byte key and the object ID it stands for).

Written containers are big-endian with 1 KB blocks: the values over 4 bytes first, then the TOC (the TOC object's
seeds first), then the label. Reading takes either byte order and refuses TOCs and values outside the file.

## OMF's objects (`src/interop/omf.*`)

Each object's class is its OMFI:OOBJ:ObjClass (4 characters); `isA` follows the class hierarchy of the specification's
Appendix A and the file's Class Dictionary. Properties are named "OMFI:<class>:<name>", their types "omfi:<type>" with
the sizes of Appendix B (omfi:UID three Int32s, omfi:Rational two, omfi:TimeStamp an unsigned 32-bit count of seconds
since 1970 and a GMT flag, omfi:String NUL-terminated, omfi:ObjRef a reference key, omfi:ObjRefArray a 16-bit count and
the keys). Numbers are in the header's ByteOrder ('MM' big-endian, 'II' little-endian). `cutthulhu --dump-omf FILE`
lists every object.

## Through AAF (`src/interop/omf_interchange.*`)

AAF's object model grew out of OMF 2's, so the import turns an OMF file's mobs into the same mobs in an AAF file held in
memory (`aaf::Builder`) and reads that with the AAF import; the export writes the AAF export's file as OMF objects:

| OMF | AAF |
| --- | --- |
| CMOB, MMOB, SMOB | CompositionMob, MasterMob, SourceMob |
| MSLT with a TRKD (TrackID, TrackName, PhysicalTrack, Origin) | TimelineMobSlot (SlotID, SlotName, PhysicalTrackNumber, Origin) |
| SCLP, FILL, SEQU, TRAN, TCCP | SourceClip, Filler, Sequence, Transition, Timecode |
| EFFE (inputs: effect slots with ArgID -1, -2 ...) | OperationGroup (InputSegments) |
| NEST, SREF, SLCT, MGRP | NestedScope, ScopeReference, Selector, EssenceGroup |
| DDEF omfi:data:Picture, PictureWithMatte, Matte, Sound, StereoSound, Timecode, Edgecode | the DataDefinitions |
| EDEF omfi:effect:VideoDissolve, SimpleVideoDissolve / MonoAudioDissolve, SimpleMonoAudioDissolve, StereoAudioDissolve | VideoDissolve / the audio dissolve |
| MDTP, MDFM | TapeDescriptor, FilmDescriptor |
| WAVD, AIFD (the summary's channels, rate and bits) | PCMDescriptor |
| DIDD, CDCI, RGBA, TIFD | CDCIDescriptor |
| MDES (no file) | ImportDescriptor |
| NETL URLString; UNXL, DOSL, WINL, MACL paths | NetworkLocator (file URLs) |
| MOBJ:UserAttributes (ATTB string and integer attributes) | UserComments |

Other effects keep their names: ours are written as "cutthulhu:effect:<name>" with the name as EffectName. Pulldown
objects are read as their input, and objects of other classes (edge code, control and varying values) as filler of
their length; both are noted.

### Mob IDs (ours)

An OMF UID becomes the UMID 06 0A 2B 34 01 01 01 01 01 01 0F 00, 13 00 00 00, then the UID's three numbers big-endian
and "OMFI", so it comes back unchanged when written. A UMID of any other kind is written as the UID of the first 12
bytes of its SHA-1, and also whole in our private property CUTT:MOBJ:UMID (omfi:DataValue), which the import prefers, so
clips exported and imported again still find their managed media by MobID. Composition mobs keep AAF's UsageCode in
CUTT:MOBJ:UsageCode (subclips are composition mobs marked so). Readers skip properties they do not know.

## In the application

Import Media and the Source Browser import `.omf` and `.omfi` files as AAF files are imported (`MainWindow::importAaf`);
Export to File with Export As "OMFI 2.0" writes them, with the Export Methods done as for AAF; Embedded in AAF is not
done for OMF (noted). `cutthulhu --import-aaf` reads OMF files and `--export-aaf BIN --to X.omf` writes them.

Tests: `tst_omf` (the container and objects written and read back, 400 objects over many TOC blocks, a little-endian
container with a reference list laid out by hand, damaged files), `tst_aaf omfRoundTrip` (the export round trip's bin
through OMF, the file's classes, kinds and dissolve, MobIDs), `tst_aaf omfComposition` (an OMF composition with OMF
UIDs only: a tape with timecode, a WAVE file with a path locator, a master mob and a cut with a dissolve), ctest
`omf_round_trip` (every corpus AAF, Media Composer's among them, the same after a trip through OMF), `tst_managed_media
exportAndImportAaf` (Export As OMFI 2.0 and Import, the clip online by MobID), fuzz target `omf`. No OMF file written
by another application has been read yet: the check waits for one.
