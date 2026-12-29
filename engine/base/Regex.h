#pragma once

#include <cstddef>
#include <memory>
#include <optional>

struct pcre2_real_code_8;

/**
 * A regular expression of the tables of names and chat, or one the server sends. Its text is UTF-8, and capitals and small letters are the
 * same to it.
 *
 * The tables were written for PCRE 5, of 2004. The syntax is that of PCRE2, but for what it reads otherwise, which keeps its former meaning:
 *  - `\H \K \R \V \g \h \k \o \v` are these letters;
 *  - `{` is a sign, unless it is one of `{2}`, `{2,}` and `{2,3}`: `{,3}` and `{ 2, 3 }` are text;
 *  - `[[:<:]]` and `[[:>:]]` are signs between brackets, not the ends of a word;
 *  - `\L \N \U \l \u`, `(*` and a backslash that ends the pattern are errors.
 * `\C`, once a single byte, is an error too. Any other error of PCRE 5 may be right now, such as `(?<name>...)` or `\p{Greek}`, and `\p{Lu}`,
 * once the capitals alone, finds the small letters too.
 *
 * A search that takes too many steps from one place of the text, or too much memory, is given up, as if nothing was found: a pattern may
 * come from the server. The longer the text, the longer the most a search can take.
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
