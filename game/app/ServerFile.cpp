#include "game/app/ServerFile.h"
#include <algorithm>
#include <cctype>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <optional>
#include <string>
#include <string_view>
#include <system_error>
#include "engine/casc/Utf8Path.h"
#include "engine/console/ConsoleCommand.h"
#include "engine/console/ConsoleVar.h"
#include "engine/console/Types.h"
#include "engine/core/files/SFile2-Core.h"

static const char FILE_NAME[] = "realmlist.wtf";

namespace {

/** One that has its line in this file and nowhere else. */
struct Kept {
    const char* name;
    const char* help;
};

} // namespace

static constexpr Kept KEPT[] = {
    { "storageAddress", "Web server the files of the game come from, empty for the MPQ archives - changes require restart to take effect" },
    { "storageProduct", "Product of the storage, empty when it has only one - changes require restart to take effect" },
    { "storageKey", "Fingerprint of the key the extensions of that server are signed with, empty for the one accepted at the first start - changes require restart to take effect" },
};

/// The settings are being read, by nobody's wish.
static bool s_isReading;

static std::filesystem::path PathOfFile() {
    return Casc::PathOf(SFile::m_basePath) / FILE_NAME;
}

/// Empty without a file. Nothing when there is one and it cannot be read.
static std::optional<std::string> ReadText() {
    const std::filesystem::path path = PathOfFile();
    std::error_code failed;

    if (!std::filesystem::exists(path, failed)) {
        return failed ? std::nullopt : std::optional<std::string>("");
    }

    const uintmax_t size = std::filesystem::file_size(path, failed);
    std::ifstream file(path, std::ios::binary);
    std::string text{ std::istreambuf_iterator<char>(file), {} };
    return failed || text.size() != size ? std::nullopt : std::optional(std::move(text));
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
    /// What Config.wtf had, where they were kept before.
    std::string former[std::size(KEPT)];

    for (size_t i = 0; i < std::size(KEPT); i++) {
        if (CVar* const old = CVar::Lookup(KEPT[i].name)) {
            former[i] = old->m_stringValue.m_str ? old->m_stringValue.m_str : "";
            CVar::Forget(old);
            ConsoleCommandUnregister(KEPT[i].name);
            // Its line goes.
            CVar::m_needsSave = true;
        }
    }

    ServerFile::ReadOther(FILE_NAME);
    const bool isNew = std::ranges::none_of(KEPT, [](const Kept& kept) { return ServerFile::Has(kept.name); });

    for (size_t i = 0; i < std::size(KEPT); i++) {
        CVar* const setting = CVar::Register(KEPT[i].name, KEPT[i].help, CVAR_FLAGS::CVAR_NONE, "", ServerFile::OnChanged, CATEGORY_DEFAULT, false, nullptr, false);
        setting->m_flags &= ~CVAR_FLAGS::CVAR_ARCHIVE;

        if (isNew && !former[i].empty()) {
            setting->Set(former[i].c_str(), true, false, false, true);

            // Where it was until it can be moved.
            if (!ServerFile::Has(KEPT[i].name)) {
                setting->m_flags |= CVAR_FLAGS::CVAR_ARCHIVE;
            }
        }
    }

    // At once: a line that is taken out of the file later is not to come back from there.
    CVar::SaveAll();
}

bool ServerFile::Has(const char* name) {
    const std::optional<std::string> text = ReadText();
    return text && !FindLine(*text, name).empty();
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

    std::optional<std::string> text = ReadText();

    // The other lines in it are the player's.
    if (!text) {
        fprintf(stderr, "%s cannot be read, so it is not written\n", FILE_NAME);
        return true;
    }

    const std::string line = std::string("SET ") + var->m_key.m_str + " \"" + value + "\"";
    const std::string_view old = FindLine(*text, var->m_key.m_str);

    if (!old.empty()) {
        text->replace(static_cast<size_t>(old.data() - text->data()), old.size(), line);
    } else {
        if (!text->empty() && text->back() != '\n') {
            *text += "\r\n";
        }

        *text += line + "\r\n";
    }

    Write(*text);
    return true;
}
