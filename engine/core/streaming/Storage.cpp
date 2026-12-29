#include <cstdint>
#include "engine/core/streaming/Storage.h"
#include "engine/core/text/String.h"
#include "engine/core/system/Using.h"

static Toundra::Using::Use s_useFile("Toundra::File");

int32_t Toundra::Storage::s_variantIndex;

char Toundra::Storage::s_variantName[260];

void Toundra::Storage::BuildVariantFileName(char* dest, uint32_t size, const char* name, const char* extension) {
    if (s_variantName[0]) {
        Toundra::String::Format(dest, size, "%s.%s", name, s_variantName);
    } else {
        Toundra::String::Copy(dest, name, size);
    }

    if (s_variantIndex > 0) {
        Toundra::String::Format(dest, size, "%s.%d", dest, s_variantIndex);
    }

    if (*extension) {
        Toundra::String::Format(dest, size, "%s.%s", dest, extension);
    }
}
