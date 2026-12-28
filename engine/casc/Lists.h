#pragma once

#include <cstdint>
#include <string>
#include "engine/casc/Bytes.h"
#include "engine/casc/LargeVector.h"

/**
 * The lists a storage is described by, read whole. Each function fills `out` and returns true, or refuses the file with the
 * reason; every size and count in it is checked before it is used.
 */
namespace Casc {

/// The files of one build, or its contents: the largest builds there are have about three million. More is refused before any memory is
/// taken for them, since a list of the same bytes over and over is small in a storage.
constexpr uint32_t MOST_FILES = 8'000'000;

/** The root file: a content for a number, and for a name when there is one. */
struct RootEntry {
    Key content;
    uint64_t name; ///< 0: none
    uint32_t number;
    uint32_t languages;
};
bool ReadRoot(Bytes file, LargeVector<RootEntry>& out, std::string& error);

/** The encoding file: the stored file of a content. A content stored several times has a row for each. */
struct EncodingEntry {
    Key content;
    Key stored;
    uint64_t size; ///< of the content
};
bool ReadEncoding(Bytes file, LargeVector<EncodingEntry>& out, std::string& error);

/** The index of an archive, or the one of the files that stand alone (their offset is 0). */
struct IndexEntry {
    Key stored;
    uint32_t packedSize;
    uint32_t offset;
};
/// @param name   what the index is called after: the MD5 of its end
/// @param alone  whether its files stand alone
bool ReadIndex(Bytes file, const Key& name, LargeVector<IndexEntry>& out, bool& alone, std::string& error);

} // namespace Casc
