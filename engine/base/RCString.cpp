#include "engine/base/RCString.h"
#include <cstring>
#include <functional>
#include <memory_resource>
#include <string_view>
#include <unordered_set>

namespace {

/// One copy of each text, kept until the end of the program: equal texts have equal addresses. The main thread only.
class KeptTexts {
    public:
    const char* Keep(std::string_view text) {
        if (const auto kept = this->m_texts.find(text); kept != this->m_texts.end()) {
            return kept->data();
        }

        char* const copy = static_cast<char*>(this->m_memory.allocate(text.size() + 1, 1));
        memcpy(copy, text.data(), text.size());
        copy[text.size()] = '\0';
        this->m_texts.emplace(copy, text.size());

        return copy;
    }

    private:
    std::pmr::monotonic_buffer_resource m_memory{ 0x10000 };
    std::pmr::unordered_set<std::string_view> m_texts{ &m_memory };
};

KeptTexts& Kept() {
    // Never destroyed: a setting or a frame that ends with the program still points at its texts.
    static KeptTexts& texts = *new KeptTexts;
    return texts;
}

} // namespace

RCString::RCString() {
    this->Copy(nullptr);
}

RCString::~RCString() = default;

void RCString::Copy(const RCString& source) {
    this->m_str = source.m_str;
}

void RCString::Copy(const char* source) {
    this->m_str = source ? Kept().Keep(source) : nullptr;
}
