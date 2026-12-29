#pragma once

#include <cstddef>
#include <cstdint>
#include <functional>
#include <string>

/**
 * A file of the game, by its name or by its number: what opens a file takes one. It keeps no text: the name stays with whoever has it.
 *
 * A text becomes one by itself, and this is the one place that knows which texts are numbers: digits alone, from 1 to 4294967295 with no
 * zero in front, as a script or an extension writes them. No file of the game has such a name; a loose file that has one cannot be
 * reached by it, on purpose. All other digits are a name: 0, 007, those that do not fit 32 bits.
 * "fdid\<number>.<extension>" is the same, for the extensions that still write it: nothing of the client does.
 */
class FileKey {
    public:
    FileKey() = default;
    /// Null and the empty text are no file. The empty one stays a text: some callers answer each of the two in its own way.
    FileKey(const char* text);
    FileKey(const std::string& text) : FileKey(text.c_str()) {}
    /// 0 is no file.
    explicit FileKey(uint32_t number) : m_number(number) {}

    bool IsEmpty() const { return !this->m_number && (!this->m_name || !*this->m_name); }
    bool IsNumber() const { return this->m_number != 0; }
    /// 0 for a file by its name.
    uint32_t GetNumber() const { return this->m_number; }
    /// Null for a file by its number, and for what was made of null.
    const char* GetName() const { return this->m_name; }

    private:
    const char* m_name = nullptr;
    uint32_t m_number = 0;
};

/** What a file is called where a text is wanted, a log or a script: its name, else its number in digits, which FileKey takes again. */
class FileText {
    public:
    explicit FileText(FileKey file);
    FileText(const FileText&) = delete;
    FileText& operator=(const FileText&) = delete;

    const char* Get() const { return this->m_text; }

    private:
    char m_digits[11];
    const char* m_text;
};

/** The same as FileKey with a text of its own, for what keeps it. */
class KeptFileKey {
    public:
    KeptFileKey() = default;
    KeptFileKey(FileKey file) : m_name(file.GetName() ? file.GetName() : ""), m_number(file.GetNumber()) {}

    operator FileKey() const { return this->m_number ? FileKey(this->m_number) : FileKey(this->m_name); }
    bool IsEmpty() const { return this->m_name.empty() && !this->m_number; }
    /// As FileText.
    std::string GetText() const { return this->m_number ? std::to_string(this->m_number) : this->m_name; }
    /// By the letters of the name, as it was given.
    bool operator==(const KeptFileKey&) const = default;

    private:
    std::string m_name;
    uint32_t m_number = 0;

    friend struct std::hash<KeptFileKey>;
};

template<>
struct std::hash<KeptFileKey> {
    size_t operator()(const KeptFileKey& file) const noexcept { return std::hash<std::string>()(file.m_name) ^ file.m_number * size_t{ 0x9E3779B97F4A7C15 }; }
};
