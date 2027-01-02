// The OMF fuzz target (fuzz_targets.h): omf::File on arbitrary bytes (the Bento container's label, table of contents,
// values and reference lists), every object's properties read as each type, the file dumped as `cutthulhu --dump-omf`
// dumps it, and the mobs imported into bin items through AAF as File > Import does (docs/spec/omf.md).
#include "fuzz_targets.h"

#include "lumenis/interop/omf.h"
#include "lumenis/interop/omf_interchange.h"

#include <stdexcept>

namespace lumenis::fuzz {

namespace omf = interop::omf;

int fuzzOmf(const std::uint8_t* data, std::size_t size) {
    omf::File file;
    if (!file.openData(view(data, size))) return 0;
    for (const std::uint32_t id : file.objectIds()) {
        (void)file.classOf(id);
        (void)file.isA(id, QStringLiteral("SEGM"));
        for (const QString& name : file.propertyNames(id)) {
            (void)file.integer(id, name);
            (void)file.string(id, name);
            (void)file.rational(id, name);
            (void)file.uid(id, name);
            (void)file.timeStamp(id, name);
            (void)file.object(id, name);
            (void)file.objects(id, name);
        }
    }
    (void)file.dump();
    QStringList warnings;
    const auto bytes = omf::toAaf(file, &warnings, nullptr);
    if (!bytes) return 0;
    interop::aaf::File aafFile;
    if (!aafFile.openData(*bytes)) return 0;
    try {
        (void)interop::aaf::importMobs(aafFile, {});
    } catch (const std::overflow_error&) {
        // Rates or lengths too large for a Rational: importFile() reports these as a damaged file.
    }
    return 0;
}

} // namespace lumenis::fuzz
