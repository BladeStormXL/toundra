#include "engine/base/Regex.h"
#include <cstring>
#include <vector>
#include <pcre2.h>

namespace {
    // The most memory a search may take, in KiB. The longest text of the chat, 3000 bytes, needs far less with any pattern of the tables.
    constexpr uint32_t HEAP_KIB = 32 * 1024;

    // Letters that PCRE2 gave a meaning to after a backslash, and that were only themselves before.
    constexpr char NEWER_ESCAPES[] = "HKRVghkov";

    /** What each search needs beside the pattern, kept from one to the next. */
    struct Search {
        std::vector<PCRE2_UCHAR> text;
        pcre2_match_context* context = pcre2_match_context_create(nullptr);
        pcre2_match_data* data = pcre2_match_data_create(1, nullptr);

        Search() {
            if (this->context) {
                pcre2_set_heap_limit(this->context, HEAP_KIB);
            }
        }

        ~Search() {
            pcre2_match_data_free(this->data);
            pcre2_match_context_free(this->context);
        }

        Search(const Search&) = delete;
        Search& operator=(const Search&) = delete;
    };

    std::vector<PCRE2_UCHAR> WithoutNewerEscapes(const char* pattern) {
        std::vector<PCRE2_UCHAR> text;

        for (const char* c = pattern; *c; c++) {
            if (*c == '\\' && c[1]) {
                if (!strchr(NEWER_ESCAPES, c[1])) {
                    text.push_back(static_cast<PCRE2_UCHAR>(*c));
                }

                c++;
            }

            text.push_back(static_cast<PCRE2_UCHAR>(*c));
        }

        return text;
    }
}

void Regex::Free::operator()(pcre2_real_code_8* code) const {
    pcre2_code_free(code);
}

Regex::Regex(pcre2_real_code_8* code) : m_code(code) {
}

std::optional<Regex> Regex::Compile(const char* pattern) {
    const std::unique_ptr<pcre2_compile_context, decltype(&pcre2_compile_context_free)> context(pcre2_compile_context_create(nullptr), pcre2_compile_context_free);

    if (!context) {
        return std::nullopt;
    }

    // A letter of the English alphabet has no other form outside of it, such as the sign of the kelvin for a k.
    pcre2_set_compile_extra_options(context.get(), PCRE2_EXTRA_BAD_ESCAPE_IS_LITERAL | PCRE2_EXTRA_CASELESS_RESTRICT);

    const std::vector<PCRE2_UCHAR> text = WithoutNewerEscapes(pattern);
    int error;
    PCRE2_SIZE offset;
    pcre2_code* code = pcre2_compile(text.data(), text.size(), PCRE2_CASELESS | PCRE2_UTF | PCRE2_MATCH_INVALID_UTF | PCRE2_NEVER_BACKSLASH_C, &error, &offset, context.get());

    if (!code) {
        return std::nullopt;
    }

    return Regex(code);
}

std::optional<Regex::Range> Regex::Find(const char* text) const {
    static thread_local Search t_search;
    const size_t length = strlen(text);
    t_search.text.resize(length + 1);
    memcpy(t_search.text.data(), text, length + 1);

    if (!t_search.data || pcre2_match(this->m_code.get(), t_search.text.data(), length, 0, 0, t_search.data, t_search.context) < 0) {
        return std::nullopt;
    }

    const PCRE2_SIZE* places = pcre2_get_ovector_pointer(t_search.data);
    return Range{ places[0], places[1] };
}
