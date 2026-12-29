#pragma once

#include <cstddef>
#include <cstdint>

namespace Toundra {
namespace Util {
template <class T, int N>
struct BufferData {
    uint32_t m_elements;
    T* m_data;
    T m_local [N];
};
}
}

namespace Toundra {
namespace Util {
template <int N, class T>
struct Buffer {
    Toundra::Util::BufferData<T, N> unused_0000;
};
}
}
