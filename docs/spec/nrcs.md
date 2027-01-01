# The NRCS tool (ROADMAP 16.7)

Sources: Editing Guide ch.28 "Using the NRCS Tool" (p.1002-1034) and "NRCS Settings" (p.1211-1212); the MOS Protocol
version 2.8.5 (mosprotocol.com, published by the MOS Group; read 2027-01-01).

## Newsroom systems

The guide's NRCS tool talks to two newsroom systems. One speaks the MOS Protocol, which its group publishes, so it is built
in: the editing system is a MOS device the newsroom system (the NCS) sends running orders and stories to. The other's
protocol is its maker's and unpublished; it, and any other system, can come as a module through `ext::NrcsProvider`
(`src/ext/include/lumenis/ext/nrcs.h`: a session lists directories and stories and gives a story's text, items, tape
time, video ID and read rate). Neither system is named in our interface: the NRCS setting's Server menu reads MOS, or the
module's own name.

## MOS (`src/interop/mos.*`, `src/ui/mos_server.*`)

* **Transport** ("Message Transport"): the NCS connects to the MOS device's Upper Port, 10541 by default, the Running
  Order port; messages are answered on the same socket. Ours: the NRCS setting's Running Order port (10541) and
  `MosServer` on it while the tool is connected; the Lower Port (object updates from the MOS device) is not used, as we
  send none.
* **Encoding**: "Unicode, high-order byte first, also known as big endian" (UCS-2); `mos::decode`/`encode`, with an odd
  byte kept for the next read. `mos::takeMessages` takes whole `<mos>` documents from the stream.
* **Profile 0**: heartbeat answered with a heartbeat; reqMachInfo with listMachInfo (Cutthulhu, MOS 2.8.5, profiles 0, 2
  and 4).
* **Profile 2**: roCreate and roReplace (the whole running order; bodies already sent stay with their stories),
  roDelete, roMetadataReplace, roElementAction (INSERT, REPLACE, MOVE, DELETE and SWAP of stories; INSERT, REPLACE and
  DELETE of items within a story), each answered with roAck (OK, or what was unknown); other running order messages are
  acknowledged.
* **Profile 4**: roStorySend, the story's body: presenters (storyPresenter) with their read rates (storyPresenterRR),
  paragraphs (`<p>`, inline markup kept as text, presenter instructions `<pi>` and packages `<pkg>` left out of the text
  read), and the MOS items among them (storyItem).

Ours where MOS leaves it open: an item's editorial duration is in samples of its object's time base ("For PAL Video this
would be 50. For NTSC it would be 59.94"), which running orders do not carry, so it is taken at the project's video field
rate (twice the frame rate up to 30 fps, the frame rate above); a read rate's unit is not given, so one of 60 or more is
taken as words per minute and others are ignored.

## The tool (`src/ui/nrcs_tool.*`, the "NRCS" panel; `src/ui/main_window_nrcs.cpp`)

Tools > NRCS Tool. Its parts follow the guide's picture for an MOS server (p.1008):

* **Connect/Disconnect** with the green light that flashes as messages come (p.1010);
* the **Directory panel**: running orders (with their editorial start when Show running order start date/time is on) and
  their stories (with their page numbers when Show story page number is on), gray until their text has come (p.1010);
  double-click or Enter opens a story; the right-click menu has Build Sequence from Story;
* the **Production panel**: the story's MOS items, with the MOS ID below them when Show MOS ID is on, and the first frame
  of the clip an item names (by clip name or Tape ID) at the HeadFrames size;
* the **Story panel** (read only, as for ENPS stories, p.1002);
* the **Read Time** display: the selected text's words at the presenter's rate, 180 words per minute by default (p.1016);
  its tooltip gives the rate (p.1017);
* **Mark IN/OUT** (p.1019-1020): IN and OUT in the Timeline at the read time of the text before the selection and to its
  end;
* **Build Sequence** (p.1017-1018): a sequence named after the story in the open bin (a new bin with Shift), as long as
  the story's first MOS item ("(ENPS) The first MOS media item in the story determines the sequence duration"), else the
  NRCS setting's Default Duration, held by filler on V1, with the item's object ID in Tape ID and the story in NrcsID;
  loaded into the Timeline;
* **Find Sequence** (p.1022): the open bins' sequence with the story's NrcsID or Tape ID, loaded into the Timeline;
* **Associate with current NRCS story** (p.1020) in the bin's right-click menu and the Bin menu: the selected sequence
  takes the story's NrcsID and Tape ID; another sequence associated before loses it ("You can associate only one
  sequence with a story");
* **Edit > Enlarge HeadFrames / Reduce HeadFrames** (p.1016): three sizes of the Production panel's pictures.

The NRCS setting (User, p.1211-1212): Server (MOS or a module's), Server name and Default User Name (for modules, which
log in with the password asked for), MOS Identification (Use Computer Name or Other with the MOS ID), NCS ID, the list
format options, Default Duration, Show MOS ID and the Running Order port (ours).

Not yet: Logout when NRCS Tool is closed (panels do not say when they are closed), Post to Web, NRCS mail, editing story
text and loaded cues (the other system's, p.1012-1016), Time Pad cues.

Tests: `tst_mos` (UCS-2, the stream, Profile 0, MOS 2.8.5's roCreate and roStorySend examples, element actions,
roReplace and roDelete), `tst_nrcs` (a newsroom system over TCP: the tool's story, read time, Build Sequence, Mark
IN/OUT, Associate and Find Sequence, HeadFrames, a move shown at once, Disconnect).
