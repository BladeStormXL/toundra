#pragma once

#include <cstdint>
#include <string>
#include <string_view>
#include "engine/programs/ProgramList.h"
#include "engine/programs/Signature.h"

namespace Programs {

/** What this computer knows of a server that gives programs: the key the player accepted, and the last set that was installed from it. */
struct ServerRecord {
    static constexpr size_t MOST_BYTES = 1024;

    /// The fingerprint of the key.
    Digest key;
    /// 0 before the first set.
    uint64_t number = 0;
    /// Of the text of its list.
    Digest list;

    std::string Text() const;
    /// False for a text that is not exactly one.
    static bool Parse(std::string_view text, ServerRecord& record);
};

/** Whether the key of a set may be used. */
enum class KeyVerdict : uint8_t {
    Known, ///< the player accepted it
    Ask, ///< nobody has accepted a key of this server yet, or the player has written down another one since
    Other, ///< it is not the one the player wrote down, or accepted
};

/**
 * @param key     the fingerprint of the key that signed the set
 * @param record  null when nothing is known of the server
 * @param given   the one written beside the address of the server, null for none: it goes before the accepted one
 */
KeyVerdict JudgeKey(const Digest& key, const ServerRecord* record, const Digest* given);

/// Whether a set is older than the last one of this server, or another one under the same number.
bool IsOld(const ProgramList& list, const Digest& listDigest, const ServerRecord* record);

} // namespace Programs
