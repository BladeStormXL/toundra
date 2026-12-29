#pragma once

#include <cstdint>
#include <string_view>

namespace Casc {

/**
 * The number a file is found by in the root file when only its name is known: lookup3 (Bob Jenkins, public domain) of the
 * path in upper case with backslashes, the first result in the high half. Only the letters a to z change.
 */
uint64_t NameHash(std::string_view name);

} // namespace Casc
