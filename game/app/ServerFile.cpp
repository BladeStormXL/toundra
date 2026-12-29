#include "game/app/ServerFile.h"
#include <algorithm>
#include <cctype>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <string>
#include <string_view>
#include <system_error>
#include "engine/casc/Utf8Path.h"
#include "engine/console/ConsoleVar.h"
#include "engine/core/files/SFile2-Core.h"

static const char FILE_NAME[] = "realmlist.wtf";

/// The settings are being read, by nobody's wish.
static bool s_isReading;

static std::filesystem::path PathOfFile() {
    return Casc::PathOf(SFile::m_basePath) / FILE_NAME;
}

static std::string ReadText() {
    std::ifstream file(PathOfFile(), std::ios::binary);
    return { std::istreambuf_iterator<char>(file), {} };
}

static bool IsSame(std::string_view a, std::string_view b) {
    return a.size() == b.size() && std::equal(a.begin(), a.end(), b.begin(), [](unsigned char one, unsigned char other) { return std::tolower(one) == std::tolower(other); });
}

/// Takes the next word of a line, as the console cuts them.
static std::string_view TakeWord(std::string_view& line) {
    constexpr std::string_view BETWEEN = " ,;\t\"";
    line.remove_prefix(std::min(line.find_first_not_of(BETWEEN), line.size()));
    const std::string_view word = line.substr(0, line.find_first_of(BETWEEN));
    line.remove_prefix(word.size());
    return word;
}

/// The last line that sets a setting, without its end: the one that counts. Empty when there is none.
static std::string_view FindLine(std::string_view text, std::string_view name) {
    std::string_view found;
    constexpr std::string_view MARK = "\xEF\xBB\xBF";

    if (text.starts_with(MARK)) {
        text.remove_prefix(MARK.size());
    }

    while (!text.empty()) {
        const std::string_view line = text.substr(0, text.find_first_of("\r\n"));
        std::string_view rest = line;

        // As the client reads it: "SET" is the start of the line.
        if (line.size() > 4 && IsSame(line.substr(0, 4), "SET ") && IsSame(TakeWord(rest), "SET") && IsSame(TakeWord(rest), name)) {
            found = line;
        }

        text.remove_prefix(std::min(line.size() + 1, text.size()));
    }

    return found;
}

static void Write(const std::string& text) {
    const std::filesystem::path path = PathOfFile();
    std::filesystem::path beside = path;
    beside += ".new";
    std::error_code failed;

    // Whole or not at all.
    if (std::ofstream file(beside, std::ios::binary | std::ios::trunc); !(file << text).flush()) {
        fprintf(stderr, "%s cannot be written\n", FILE_NAME);
        file.close();
        std::filesystem::remove(beside, failed);
        return;
    }

    std::filesystem::rename(beside, path, failed);

    if (failed) {
        fprintf(stderr, "%s cannot be replaced: %s\n", FILE_NAME, failed.message().c_str());
        std::filesystem::remove(beside, failed);
    }
}

void ServerFile::Read() {
    ServerFile::ReadOther(FILE_NAME);
}

bool ServerFile::Has(const char* name) {
    return !FindLine(ReadText(), name).empty();
}

bool ServerFile::ReadOther(const char* path) {
    s_isReading = true;
    const bool isRead = CVar::Load(path) != 0;
    s_isReading = false;
    return isRead;
}

bool ServerFile::OnChanged(CVar* var, const char* before, const char* value, void*) {
    // A line of the file ends at the end of a line, and a value at a quote.
    if (s_isReading || !value || !before || IsSame(before, value) || std::string_view(value).find_first_of("\r\n\"") != std::string_view::npos) {
        return true;
    }

    std::string text = ReadText();
    const std::string line = std::string("SET ") + var->m_key.m_str + " \"" + value + "\"";
    const std::string_view old = FindLine(text, var->m_key.m_str);

    if (!old.empty()) {
        text.replace(static_cast<size_t>(old.data() - text.data()), old.size(), line);
    } else {
        if (!text.empty() && text.back() != '\n') {
            text += "\r\n";
        }

        text += line + "\r\n";
    }

    Write(text);
    return true;
}
