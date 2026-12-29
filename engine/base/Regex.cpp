#include "engine/base/Regex.h"
#include <cstring>
#include <vector>
#include <pcre2.h>

namespace {
    // The most memory a search may take, in KiB. The longest text of the chat, 3000 bytes, needs far less with any pattern of the tables.
    constexpr uint32_t HEAP_KIB = 32 * 1024;

    // The most steps a search may take from each place of the text. The patterns of the tables find the same with a hundred.
    constexpr uint32_t STEPS = 300;

    // Letters that PCRE2 gave a meaning to after a backslash, and that were only themselves before.
    constexpr char NEWER_ESCAPES[] = "HKRVghkov";

    // Letters that are errors after a backslash. PCRE2 has a meaning for them, or would take them for themselves.
    constexpr char REFUSED_ESCAPES[] = "CLNUlu";

    /** What each search needs beside the pattern, kept from one to the next. */
    struct Search {
        std::vector<PCRE2_UCHAR> text;
        pcre2_match_context* context = pcre2_match_context_create(nullptr);
        pcre2_match_data* data = pcre2_match_data_create(1, nullptr);

        Search() {
            if (this->context) {
                pcre2_set_heap_limit(this->context, HEAP_KIB);
                pcre2_set_match_limit(this->context, STEPS);
            }
        }

        ~Search() {
            pcre2_match_data_free(this->data);
            pcre2_match_context_free(this->context);
        }

        Search(const Search&) = delete;
        Search& operator=(const Search&) = delete;
    };

    /** What follows a `{` that says how many times: `2}`, `2,}` or `2,3}`. */
    bool IsRepeat(const char* text) {
        const char* const digits = "0123456789";
        size_t length = strspn(text, digits);

        if (!length) {
            return false;
        }

        if (text[length] == ',') {
            length++;
            length += strspn(text + length, digits);
        }

        return text[length] == '}';
    }

    /** The length of a `[:name:]` at the start of `text`, 0 when there is none. */
    size_t ClassNameLength(const char* text) {
        if (text[0] != '[' || !text[1] || !strchr(":.=", text[1])) {
            return 0;
        }

        size_t length = text[2] == '^' ? 3 : 2;

        while ((text[length] >= 'a' && text[length] <= 'z') || (text[length] >= 'A' && text[length] <= 'Z')) {
            length++;
        }

        return text[length] == text[1] && text[length + 1] == ']' ? length + 2 : 0;
    }

    /** The pattern written so that PCRE2 reads what PCRE 5 read (Regex.h tells what changes), or nothing for an error. */
    std::optional<std::vector<PCRE2_UCHAR>> Rewrite(const char* pattern) {
        std::vector<PCRE2_UCHAR> text;
        const char* c = pattern;
        bool quoted = false;
        bool inBrackets = false;

        const auto copy = [&text, &c](size_t count) {
            for (; count && *c; count--) {
                text.push_back(static_cast<PCRE2_UCHAR>(*c++));
            }
        };

        const auto copyPast = [&copy, &c](char end) {
            const char* const last = strchr(c, end);
            copy(last ? last - c + 1 : strlen(c));
        };

        while (*c) {
            if (quoted) {
                // From \Q to \E, every sign is itself.
                quoted = strncmp(c, "\\E", 2) != 0;
                copy(quoted ? 1 : 2);
            } else if (*c == '\\') {
                if (!c[1] || strchr(REFUSED_ESCAPES, c[1]) || (c[1] == 'c' && !c[2])) {
                    return std::nullopt;
                }

                if (strchr(NEWER_ESCAPES, c[1])) {
                    c++;
                    copy(1);
                } else if (strchr("Ppx", c[1]) && c[2] == '{') {
                    copyPast('}');
                } else {
                    quoted = c[1] == 'Q';
                    copy(c[1] == 'c' ? 3 : 2);
                }
            } else if (inBrackets) {
                const size_t name = ClassNameLength(c);

                if (*c == '[' && !name) {
                    text.push_back('\\');
                }

                inBrackets = *c != ']';
                copy(name ? name : 1);
            } else if (*c == '[') {
                // A ] that comes first is a sign.
                inBrackets = true;
                copy(c[1] == '^' ? 2 : 1);
                copy(*c == ']' ? 1 : 0);
            } else if (!strncmp(c, "(*", 2)) {
                return std::nullopt;
            } else if (!strncmp(c, "(?#", 3)) {
                copyPast(')');
            } else {
                if (*c == '{' && !IsRepeat(c + 1)) {
                    text.push_back('\\');
                }

                copy(1);
            }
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

    const std::optional<std::vector<PCRE2_UCHAR>> text = Rewrite(pattern);

    if (!text) {
        return std::nullopt;
    }

    int error;
    PCRE2_SIZE offset;
    pcre2_code* code = pcre2_compile(text->data(), text->size(), PCRE2_CASELESS | PCRE2_UTF | PCRE2_MATCH_INVALID_UTF, &error, &offset, context.get());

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
