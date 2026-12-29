#include "engine/programs/ProgramList.h"
#include <algorithm>
#include <charconv>
#include <set>

namespace Programs {

namespace {

/// With EXTENSIONS_FOLDER and what is before it a path stays below the 260 characters the extension host reads.
constexpr size_t MOST_PATH = 150;
constexpr size_t MOST_SERVERS = 8;
/// More digits than a number of seconds needs, and none that overflows.
constexpr size_t MOST_DIGITS = 15;

char Lower(char c) {
    return c >= 'A' && c <= 'Z' ? static_cast<char>(c - 'A' + 'a') : c;
}

/// One part of a path. Windows opens a device for "nul", "nul.txt" and "NUL .dll" in any folder.
bool IsPart(std::string_view part) {
    const auto fits = [](char c) { return (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '_' || c == '-' || c == '.' || c == ' '; };

    if (part.empty() || part.front() == '.' || part.front() == ' ' || part.back() == '.' || part.back() == ' ' || part.find("..") != std::string_view::npos || !std::ranges::all_of(part, fits)) {
        return false;
    }

    std::string_view stem = part.substr(0, part.find('.'));

    while (stem.ends_with(' ')) {
        stem.remove_suffix(1);
    }

    constexpr std::string_view DEVICES[] = { "con", "prn", "aux", "nul" };
    const bool isNumbered = stem.size() == 4 && (stem.starts_with("com") || stem.starts_with("lpt")) && stem[3] >= '0' && stem[3] <= '9';
    return !isNumbered && std::ranges::find(DEVICES, stem) == std::end(DEVICES);
}

/// Digits alone, without a zero in front.
bool ParseNumber(std::string_view text, uint64_t& number) {
    if (text.empty() || text.size() > MOST_DIGITS || (text.size() > 1 && text.front() == '0')) {
        return false;
    }

    const auto [end, failed] = std::from_chars(text.data(), text.data() + text.size(), number);
    return failed == std::errc() && end == text.data() + text.size();
}

/// What is before the next space, which goes too.
std::string_view TakeWord(std::string_view& line) {
    const std::string_view word = line.substr(0, line.find(' '));
    line.remove_prefix(std::min(word.size() + 1, line.size()));
    return word;
}

bool IsHost(std::string_view host) {
    return !host.empty() && host.size() <= 253 && std::ranges::all_of(host, [](char c) { return (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '-' || c == '.'; });
}

} // namespace

std::string FoldPath(std::string_view path) {
    std::string folded(path);
    std::ranges::transform(folded, folded.begin(), Lower);
    return folded;
}

bool IsSettingsPath(std::string_view path) {
    return FoldPath(path).ends_with(".ini");
}

bool IsProgramPath(std::string_view path) {
    if (path == HOST_FILE) {
        return true;
    }

    if (path.size() > MOST_PATH || !path.starts_with(EXTENSIONS_FOLDER)) {
        return false;
    }

    const std::string folded = FoldPath(path.substr(EXTENSIONS_FOLDER.size()));
    std::string_view rest = folded;
    size_t parts = 0;

    while (true) {
        const size_t end = rest.find('\\');

        if (!IsPart(rest.substr(0, end))) {
            return false;
        }

        parts++;

        if (end == std::string_view::npos) {
            break;
        }

        rest.remove_prefix(end + 1);
    }

    constexpr std::string_view KINDS[] = { ".dll", ".json", ".ini", ".txt" };
    return parts >= 2 && std::ranges::any_of(KINDS, [rest](std::string_view kind) { return rest.size() > kind.size() && rest.ends_with(kind); });
}

std::string ExtensionOf(std::string_view path) {
    const std::string folded = FoldPath(path);
    const size_t first = folded.find('\\');
    return first == std::string::npos ? std::string() : folded.substr(0, folded.find('\\', first + 1));
}

bool ProgramList::IsFor(std::string_view host) const {
    return std::ranges::find(this->servers, host) != this->servers.end();
}

bool ProgramList::Parse(std::string_view text, ProgramList& list, std::string& error) {
    size_t lines = 0;
    const auto refuse = [&](const std::string& reason) {
        error = "the list of the programs, line " + std::to_string(lines) + ": " + reason;
        return false;
    };

    if (text.size() > MOST_BYTES || !text.ends_with('\n')) {
        return refuse("too long, or cut");
    }

    ProgramList read;
    std::set<std::string> known;
    uint64_t total = 0;

    while (!text.empty()) {
        std::string_view line = text.substr(0, text.find('\n'));
        text.remove_prefix(line.size() + 1);

        if (++lines > MOST_LINES) {
            return refuse("too many lines");
        }

        if (lines == 1) {
            if (line != "toundra-files 1") {
                return refuse("not a list this client can read");
            }

            continue;
        }

        const std::string_view word = TakeWord(line);

        if (lines == 2 || lines == 3) {
            if (word != (lines == 2 ? "number" : "least-build") || !ParseNumber(line, lines == 2 ? read.number : read.leastBuild)) {
                return refuse("a number is expected");
            }
        } else if (word == "server") {
            if (!known.empty() || !IsHost(line) || read.servers.size() == MOST_SERVERS) {
                return refuse("not the name of a server");
            }

            read.servers.emplace_back(line);
        } else if (word == "file" || word == "settings") {
            ListedFile file;
            file.isSettings = word == "settings";

            if (!ParseNumber(TakeWord(line), file.size) || !file.size || file.size > MOST_FILE || (total += file.size) > MOST_TOTAL) {
                return refuse("a size that cannot be");
            }

            if (!Digest::Parse(TakeWord(line), file.digest)) {
                return refuse("no SHA-256");
            }

            file.path = line;

            if (!IsProgramPath(file.path) || IsSettingsPath(file.path) != file.isSettings || !known.insert(FoldPath(file.path)).second) {
                return refuse("a path that is not allowed");
            }

            read.files.push_back(std::move(file));
        } else if (word == "gone") {
            if (!IsProgramPath(line) || IsSettingsPath(line) || !known.insert(FoldPath(line)).second) {
                return refuse("a path that is not allowed");
            }

            read.gone.emplace_back(line);
        } else {
            return refuse("an unknown word");
        }
    }

    if (lines < 3 || read.servers.empty()) {
        return refuse("it names no server");
    }

    // No file where another one needs a folder.
    for (const std::string& path : known) {
        const std::string folder = path + "\\";
        const auto below = known.lower_bound(folder);

        if (below != known.end() && below->starts_with(folder)) {
            return refuse(path + " is a file and a folder");
        }
    }

    list = std::move(read);
    return true;
}

} // namespace Programs
