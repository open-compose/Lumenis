# BXF (ROADMAP 16.8)

Sources: Editing Guide "Working with BXF Files" (p.906-908); SMPTE ST 2021-1:2017 (the Broadcast Exchange Format) and
ST 2021-4:2023 (its schema documentation and the 2023 XML schemas, published free by SMPTE on pub.smpte.org under a BSD
licence; read 2027-01-02).

## The guide's workflow

"You can create a BXF Send To template, ingest the BXF file which automatically creates a sequence ... You can edit the
sequence and then export the BXF sequence with related essence files" (p.906):

* **Make New BXF Template** (File > Output > Send To): the Send To dialog with a BXF Filename box, Set, Include Media
  ("create media files based on the chosen or named export settings and your established primary track"), Reveal file and
  Options, saved as a .stt template (p.906-907).
* **Import** of the ".ssh" file through Import Media or the Source Browser: "A sequence with primary and non primary events
  with the same name as the .ssh file is created in the bin" (p.907).
* **Send To** with the BXF template: "Confirm your primary and non-primary tracks are properly selected ... Only tracks that
  contain BXF metadata are available ... You will see an export for each primary event covering the start and duration
  described by each primary event" (p.908).

## Reading and writing (`src/interop/bxf.*`)

A BxfMessage's BxfData holds a Schedule of ScheduledEvents. Of each event we keep what the workflow needs: EventData's
eventType (Primary or NonPrimary), its EventId, EventTitle, a NonPrimaryEvent's NonPrimaryEventName and PrimaryEventId,
StartDateTime's SmpteDateTime and LengthOption's Duration SmpteDuration (SMPTE timecode at their frameRate), and Content's
Name and ContentId's HouseNumber (`interop::bxf::Event`). The rest of a schedule is not kept. `isBxf` tells a BXF file by its
root element, so Import and bin drops take `.ssh` files and any other BXF XML.

Written schedules (`writeSchedule`) are a BxfMessage of type Information with one Schedule: each event's EventData (a
ProgramEvent with SegmentNumber 1 and ProgramName for primary events, a NonPrimaryEvent for the others), StartDateTime,
Duration, StartMode Follow, EndMode Duration, and its Content. IDs are the schema's `urn:uuid:` ones: a bare UUID takes
the prefix; another system's IDs get new UUIDs, the same for every reference to them, so a non-primary event keeps its
primary event. Checked with xmllint against the 2023 schemas (the ATSC PMCP types they import, which SMPTE does not ship,
stood in for by open types): valid.

## In the sequence (ours)

`scheduleSequence` makes the sequence at the schedule's rate starting at the first primary event's timecode, with V1, A1
and A2 for the picture and sound, then a track named "BXF Primary" (the track's custom name) with the primary events and
"BXF Non-Primary" tracks (numbered when events overlap) with the others. Each event is a piece of filler at its start and
duration carrying the event (`model::Segment::bxf`): such filler is never joined to its neighbours, and the Timeline draws
it as a box with its title (non-primary ones with their event name). A primary event without a start follows the one
before; a non-primary event without one starts with its primary event. `sequenceSchedule` reads the events back from the
chosen tracks where the sequence now has them.

## Send To (`src/ui/main_window_bxf.cpp`)

A BXF template (`SendToTemplate::bxf`, `includeMedia`, `bxfTracks`) shows BXF Filename, Include Media and the sequence's
event tracks to include. With Include Media, each primary event's part of the sequence is exported with the template's
Export values (a movie format: MOV, MP4, MXF OP1a, AVI, Windows Media) named after its house number, else its title, and
the event's house number becomes that name. The schedule is then written as "<BXF Filename>.xml" in the destination.

Tests: `tst_bxf` (a schedule read, made into a sequence with overlapping non-primary events, read back after an edit,
written and read again with urn:uuid IDs), `tst_send_to bxfSchedule` (Import, an overwrite on V1, Send To with the primary
track only: the schedule and the two movies of the right lengths).
