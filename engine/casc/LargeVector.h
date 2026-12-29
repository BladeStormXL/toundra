#pragma once

#include <cstddef>
#include <cstdlib>
#include <new>
#include <vector>

namespace Casc {

/** Tells its caller that memory lacks, by std::bad_alloc: the operator new of the client ends the program instead. */
template <class T>
struct LargeAllocator {
    using value_type = T;

    LargeAllocator() = default;
    template <class Other>
    LargeAllocator(const LargeAllocator<Other>&) {}

    T* allocate(size_t count) {
        void* const memory = count <= SIZE_MAX / sizeof(T) ? malloc(count * sizeof(T)) : nullptr;

        if (!memory) {
            throw std::bad_alloc();
        }

        return static_cast<T*>(memory);
    }

    void deallocate(T* memory, size_t) { free(memory); }
    bool operator==(const LargeAllocator&) const { return true; }
};

/// What grows with what a storage says of itself.
template <class T>
using LargeVector = std::vector<T, LargeAllocator<T>>;

} // namespace Casc
