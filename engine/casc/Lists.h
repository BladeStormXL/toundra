#pragma once

#include <cstdint>
#include <string>
#include <vector>
#include "engine/casc/Bytes.h"

/**
 * The lists a storage is described by, read whole. Each function fills `out` and returns true, or refuses the file with the
 * reason; every size and count in it is checked before it is used.
 */
namespace Casc {

/** The root file: a content for a number, and for a name when there is one. */
struct RootEntry {
    Key content;
    uint64_t name; ///< 0: none
    uint32_t number;
    uint32_t languages;
};
bool ReadRoot(Bytes file, std::vector<RootEntry>& out, std::string& error);

/** The encoding file: the stored file of a content. A content stored several times has a row for each. */
struct EncodingEntry {
    Key content;
    Key stored;
    uint64_t size; ///< of the content
};
bool ReadEncoding(Bytes file, std::vector<EncodingEntry>& out, std::string& error);

/** The index of an archive, or the one of the files that stand alone (their offset is 0). */
struct IndexEntry {
    Key stored;
    uint32_t packedSize;
    uint32_t offset;
};
/// @param name   what the index is called after: the MD5 of its end
/// @param alone  whether its files stand alone
bool ReadIndex(Bytes file, const Key& name, std::vector<IndexEntry>& out, bool& alone, std::string& error);

} // namespace Casc
