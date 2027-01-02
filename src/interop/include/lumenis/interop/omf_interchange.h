#pragma once

#include "lumenis/core/mob_id.h"
#include "lumenis/interop/aaf.h"
#include "lumenis/interop/aaf_export.h"
#include "lumenis/interop/aaf_import.h"
#include "lumenis/interop/omf.h"

#include <QByteArray>
#include <QString>
#include <QStringList>

#include <optional>

// OMF Interchange compositions in and out (ROADMAP 16.9; docs/spec/omf.md "Through AAF"): AAF's object model grew out
// of OMF 2's, so an OMF file's mobs are turned into the same mobs in an AAF file held in memory, which the AAF import
// reads into bins (aaf_import.h); and the AAF export's file (aaf_export.h) is turned into OMF 2.0 objects. Media data
// embedded in OMF files is not read or written: compositions link to their media by MobID and by their locators.
namespace lumenis::interop::omf {

// Whether the file is an OMF file: a Bento container whose objects have OMF classes.
bool isOmfFile(const QString& path);

// Our MobIDs and OMF's UIDs (ours, docs/spec/omf.md "Mob IDs"): a UID becomes a UMID whose material number holds it
// with "OMFI" after, so it comes back unchanged; a UMID of any other kind gives the UID of the first 12 bytes of its
// SHA-1. Mobs we write also keep their UMID in the private property CUTT:MOBJ:UMID, which the import prefers.
MobId mobIdOf(const Uid& uid);
Uid uidOf(const MobId& mob);

// The file's mobs as an AAF file (its bytes), with what was left out in `warnings`; nothing, with `error` set, for
// files that cannot be read (OMF 1.0 files among them). `folder` is the OMF file's: locators that name only a file
// (as Mac locators do) name it there, or in its "Audio Files" folder.
std::optional<QByteArray> toAaf(const File& file, QStringList* warnings, QString* error, const QString& folder = {});
// The AAF file's mobs into `out` (an OMF 2.0 file), with what was left out in `warnings`.
bool fromAaf(const aaf::File& file, Builder& out, QStringList* warnings, QString* error);

// Opens an OMF file and imports its mobs into bin items as the AAF import does.
std::optional<aaf::ImportResult> importFile(const QString& path, const aaf::ImportOptions& options = {}, QString* error = nullptr);
// Writes `items` to an OMF 2.0 file as the AAF export lays them out (embedded media is not written).
aaf::ExportResult exportItems(const QList<model::BinItem>& items, const QString& path, const aaf::ExportOptions& options = {});

} // namespace lumenis::interop::omf
