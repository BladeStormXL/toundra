#include "engine/blizzard-core/files/FileKey.h"
#include <algorithm>
#include <charconv>
#include <cstring>

/// The number a text stands for, 0 for a name.
static uint32_t NumberIn(const char* text) {
    static constexpr char FOLDER[] = "fdid";
    static constexpr size_t FOLDER_LENGTH = sizeof(FOLDER) - 1;
    const bool isOld = std::equal(FOLDER, FOLDER + FOLDER_LENGTH, text, [](char a, char b) { return a == (b >= 'A' && b <= 'Z' ? b - 'A' + 'a' : b); }) && (text[FOLDER_LENGTH] == '\\' || text[FOLDER_LENGTH] == '/');

    if (isOld) {
        text += FOLDER_LENGTH + 1;
    }

    if (*text < '1' || *text > '9') {
        return 0;
    }

    uint32_t number = 0;
    const auto [after, failed] = std::from_chars(text, text + strlen(text), number);
    return failed == std::errc() && *after == (isOld ? '.' : '\0') ? number : 0;
}

FileKey::FileKey(const char* text) {
    if (!text || !*text) {
        return;
    }

    this->m_number = NumberIn(text);

    if (!this->m_number) {
        this->m_name = text;
    }
}

FileText::FileText(FileKey file) : m_text(file.GetName()) {
    if (!this->m_text) {
        // Nothing for no file.
        *(file.IsNumber() ? std::to_chars(this->m_digits, this->m_digits + sizeof(this->m_digits) - 1, file.GetNumber()).ptr : this->m_digits) = '\0';
        this->m_text = this->m_digits;
    }
}
