#pragma once

// Inner header of the tables: the arrays of structs an extension gives.

#include <algorithm>
#include <cstddef>
#include <cstring>
#include <span>

namespace ExtensionTables {
    /// An element of an array whose elements are `step` bytes apart, as those of a longer struct are. What a shorter one lacks is 0.
    template <class Element>
    Element ElementAt(const Element* first, size_t step, size_t place) {
        Element element = {};
        memcpy(&element, std::as_bytes(std::span(first, 1)).data() + place * step, std::min(step, sizeof(element)));
        return element;
    }
}
