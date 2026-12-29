#pragma once

#include <cstddef>
#include <memory>
#include <optional>

struct pcre2_real_code_8;

/**
 * A regular expression of the tables of names and chat, or one the server sends. Its text is UTF-8, and capitals and small letters are the
 * same to it.
 *
 * The syntax is that of PCRE2, with the meaning the tables were written for: `\<` and `\>` are the signs < and >, not the ends of a word, and
 * a backslash in front of a letter with no meaning in 2004 changes nothing: `\h` is an h.
 *
 * A search that takes too many steps or too much memory is given up, as if nothing was found: a pattern may come from the server.
 */
class Regex {
    public:
    /** The bytes found, from `begin` up to `end`, which is not in it. */
    struct Range {
        size_t begin;
        size_t end;
    };

    /** Nothing when the pattern is not a right one. */
    static std::optional<Regex> Compile(const char* pattern);

    /** The first place of `text` the pattern matches. Bytes that are not UTF-8 match nothing. */
    std::optional<Range> Find(const char* text) const;

    private:
    struct Free {
        void operator()(pcre2_real_code_8* code) const;
    };

    explicit Regex(pcre2_real_code_8* code);

    std::unique_ptr<pcre2_real_code_8, Free> m_code;
};
