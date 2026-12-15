# Timeline Clip Notes (UI completion pass U1c2; 15.3)

Notes on the clips of a sequence: Add Timeline Clip Note, Clip Text > Timeline Clip Notes, and the
Timeline Clip Notes window (Tools > Timeline Clip Notes). Pages without an edition are the 2025.12 Editing Guide's;
"2026.12 guide p.N" and "What's New 2026.12 p.N" are Media Composer 2026.12's (the note fields, 15.3).

Code:
* `model::Segment::note`, `noteId`, `noteType`, `noteColor` and `model::ClipNote` in `src/model/sequence.*`.
* `Timeline::setClipNote`, `setClipNoteField`, `removeClipNotes` and `addClipNote` in `src/ui/timeline.cpp`.
* `ClipNoteDialog` and `ClipNotesWindow` in `src/ui/clip_notes.*`.

## Adding notes (p.483)

* "Click one of the Segment buttons ... and highlight the clip to which you want to add a note in the
  Timeline. Right click and select Add Timeline Clip Note. The Timeline Clip Note dialog box opens.
  Type your notes in the text box, and click OK" (p.483).
  * The note goes on the selected segments, or on the one right-clicked when none is selected (ours).
    It is one undo step.
  * The dialog starts with the first segment's note, so the same item also changes a note (ours).
  * Filler takes no note.
* The note is kept on the segment in the sequence (`note` in the composition). A segment cut in two
  keeps it on both parts (ours).
* "You must enable the Timeline Fast menu > Clip Text > Timeline Clip Notes to display the notes in the
  Timeline" (p.483). The note is drawn after the other Clip Text, in the menu's order.

## The Timeline Clip Notes window (p.484-486)

* "Select Tools > Timeline Clip Notes. All the Timeline notes for the selected sequence appear in the
  window" (p.484): the Record monitor's sequence, a row for each clip with a note.
* **Columns** (the picture on p.484): Clip Name, Start, Track, End, Duration and Timeline Clip Note.
  * Start and End are record timecodes. End is the clip's last frame: in the picture, Start plus
    Duration less a frame.
  * "Choose Columns" chooses which show (p.484). Frame, "A representative frame of the clip" (p.485),
    is one of them and starts hidden.
  * "You can choose to display the Duration column information as either Timecode or Frames"
    (p.484): Show as Frames and Show as Timecode.
  * "Click the column heading. To reverse the order, click the column heading again"; "Click the column
    heading and drag it to the desired location" (p.485).
    * Ours: the rows start sorted by Start.
    * Timecodes and durations sort by frame.
* **Editing.** "Double-click the note you want to edit in the Timeline Clip Note column, type new text
  and press Enter. The clip note is updated in the Timeline Clip Notes window and in the sequence"
  (p.484). Only that column can be edited.
* **Deleting.** "Right-click the note and select Delete. Or, click to highlight the note and press
  Delete" (p.484). Backspace too (ours).
* **Gang Mode.** "Click the Gang button at the bottom of the window. It will highlight green when in
  gang mode. Select and multi-select items ... The corresponding clips are highlighted and selected
  in the Timeline ... If one clip note is selected, the blue bar will move to the beginning of that
  clip" (p.485).
* **Export to Text** writes a tab-delimited .txt of the shown rows and columns in their order on
  screen (p.485). Ours: a row of headings first; the Frame column is left out.
* **The Frame column's size:** Enlarge Frame and Reduce Frame from the right-click menu, Ctrl+L and
  Ctrl+K (Edit > Enlarge/Reduce Frame while the window is active) (p.485-486).
  * Ours: 36 pixels high to start, doubling or halving, from 18 to 144.
* **Quick Find:** "The window displays any clips that include the text entered in the find field in any
  column" (p.486).
* **Set Font:** "Right click in the Timeline Clip Notes window and select Set Font", or from the
  window's Fast menu (p.486). Windows > Set Font comes with U3.
* **Fast menu** (the picture on p.484, bottom left).
  * Ours: Choose Columns, Show as Frames, Show as Timecode, Enlarge Frame, Reduce Frame, Export to
    Text and Set Font.
  * The right-click menu is the same with Delete first.
* The window follows the record sequence. Only a change of its contents refills the rows, which keep
  their selection; moving the position does not refill them.

## Note ID, Note Type and Note Color (2026.12 guide p.482-484; What's New 2026.12 p.16-17; 15.3)

* "Timeline Clip Notes can include Note ID, Note Type, and Note Color fields in addition to the note text. Note ID
  identifies an individual note. Note Type categorizes notes according to workflow or purpose. Note Color provides a
  visual indicator that can be used to distinguish different note categories" (p.482). Kept on the segment as
  `noteId`, `noteType` and `noteColor` ("#rrggbb"), each only when set.
* **The Edit Timeline Clip Note dialog** (the picture on p.482): Note ID, Note Type, Note Color, the note, and Remove,
  Cancel and OK.
  * Note Color: None and the clip colour palette (`model::clipColors`, as Set Local Clip Color's; ours: the guide shows
    only "Green"), and a note's own colour from outside it.
  * "To remove a note, open the dialog again and click Remove" (What's New p.16). Remove is dimmed for a clip without
    a note (ours).
  * A note is any field set: a note of a colour alone is a note (ours).
* "The Timeline displays the note as "Note ID - Note Type - Timeline Note". Empty fields are omitted" (What's New
  p.16): Clip Text > Timeline Clip Notes shows that label; the Timeline's Quick Find and the Find window search it.
  Note Color: ours, a square of the colour before the clip text while Clip Text > Timeline Clip Notes is on.
* "Clip Notes are stored as clip-based metadata and remain associated with the clip when it is moved, copied, or
  repositioned in the Timeline": the fields are the segment's, so moves, copies and splits keep them.
* "Timeline Clip Notes created in earlier versions of Media Composer appear with empty Note ID, Note Type, and Note
  Color fields. Removing a note clears all of its fields." Delete in the window clears them too.
* **The window** (What's New p.16-17):
  * "New columns — Note Color, Note ID, and Note Type, along with Track, Start, End, Duration, Timeline Note, Frame, and
    Clip Name." The note column is headed "Timeline Note", as in the picture on p.17. The three new columns start
    hidden, as in that picture (ours); Choose Columns shows them. Note Color shows the colour's name with a swatch.
  * "In-place editing — Edit Note ID, Note Type, and Timeline Note directly in the table cells."
  * "Edit multiple clips — Right-click and choose Set [column] column for selected clips... to apply a value to all
    selected notes, or choose a color from the Note Color submenu": Set Note ID, Set Note Type and Set Timeline Note
    column for selected clips (a box asking for the value, starting from the first selected row's), and the submenu.
    Each is one undo step.
  * "Saved layout — Column order, visibility, and width, sort column and direction, timecode or frame display, and
    window position are saved": as JSON under the Timeline setting's `clipNotesWindow`, half a second after a change.
  * "Export to Text — Exported text includes the new fields" when their columns show.
  * "The Duration column now matches the span between Start and End, including transitions": ours always did (the
    segment's length).

## Later

* Notes nested below effects: "Additional Notes may be present in nest below" (p.484) comes with
  nesting.
* Notes in EDLs and cut lists (p.483) and in the Timecode Burn-In effect (FX guide).

## Tests

* `tst_clip_notes`:
  * the JSON;
  * Add Timeline Clip Note, with undo, Cancel and filler;
  * Clip Text;
  * the window: columns, timecodes, Show as Frames, sorting, editing, Quick Find, Export to Text,
    Gang mode, frames, Delete;
  * Tools > Timeline Clip Notes.
  * the note fields: the composition, the label, the dialog and Remove, the window's columns, in-place editing, Set
    [column] column for selected clips, Export to Text, the saved layout (`noteFields`, `toolsMenu`).
* Scenarios `20-clip-notes.json` and `56-clip-note-fields.json`.
