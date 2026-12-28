#pragma once

#include <cstdint>

/// The rows of StringLookups the client asks for.
enum STRINGLOOKUP : int32_t {
    SLOOKUP_INVENTORYICONPATH = 3,
};

/// The text of a row; null when there is no such row.
const char* StringLookup(STRINGLOOKUP lookup);
