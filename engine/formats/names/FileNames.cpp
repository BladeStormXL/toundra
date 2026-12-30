#include "engine/formats/names/FileNames.h"

#include <algorithm>
#include <functional>
#include <mutex>
#include <optional>

namespace Formats {

namespace {

/// The one shape a table of names has: a WDC1 table of rows of 8 bytes, the number and where the path starts among the texts.
struct NameTable {
    static constexpr uint32_t MAGIC = 0x31434457; // "WDC1"
    static constexpr size_t HEADER_SIZE = 84;
    static constexpr size_t FIELD_SIZE = 4;
    static constexpr size_t STORAGE_SIZE = 24;
    static constexpr uint32_t FIELDS = 2;

    struct Row {
        uint32_t id;
        uint32_t pathAt;
    };

    Records<Row> rows;
    Bytes texts;
};

/// Why the file is no table of names; null when it is one.
const char* ReadNames(Bytes file, NameTable& table) {
    if (file.size() < NameTable::HEADER_SIZE || Load<uint32_t>(file) != NameTable::MAGIC) {
        return "the file is no WDC1 table";
    }
    const uint32_t rowCount = Load<uint32_t>(file, 4);
    const uint32_t fieldCount = Load<uint32_t>(file, 8);
    const uint32_t rowSize = Load<uint32_t>(file, 12);
    const uint32_t textSize = Load<uint32_t>(file, 16);
    const uint32_t copySize = Load<uint32_t>(file, 40);
    const uint16_t flags = Load<uint16_t>(file, 44);
    const uint16_t idField = Load<uint16_t>(file, 46);
    const uint32_t idListSize = Load<uint32_t>(file, 64);
    const uint32_t storageSize = Load<uint32_t>(file, 68);
    if (fieldCount != NameTable::FIELDS || rowSize != sizeof(NameTable::Row) || storageSize != NameTable::FIELDS * NameTable::STORAGE_SIZE || flags || idField || copySize || idListSize) {
        return "a table of names has rows of an id and a path, and nothing else";
    }
    const uint64_t rowsAt = NameTable::HEADER_SIZE + NameTable::FIELDS * NameTable::FIELD_SIZE;
    const uint64_t textsAt = rowsAt + uint64_t{ rowCount } * rowSize;
    const uint64_t storageAt = textsAt + textSize;
    if (!Fits(file.size(), storageAt, storageSize)) {
        return "the file is cut short";
    }
    for (uint32_t field = 0; field < NameTable::FIELDS; ++field) {
        if (Load<uint32_t>(file, static_cast<size_t>(storageAt) + field * NameTable::STORAGE_SIZE + 8)) {
            return "the fields of a table of names are not packed";
        }
    }
    table.rows = Records<NameTable::Row>(file.subspan(static_cast<size_t>(rowsAt), static_cast<size_t>(textsAt - rowsAt)));
    table.texts = file.subspan(static_cast<size_t>(textsAt), textSize);
    return nullptr;
}

} // namespace

std::array<std::string, 2> FileNames::Candidates(std::string_view table, std::string_view map) {
    std::string folder;
    if (!map.empty()) {
        folder = "World\\Maps\\" + std::string(map) + "\\";
    }
    const std::string file = std::string(table) + ".db2";
    return { folder + "DB2FilesClient\\" + file, folder + "DBFilesClient\\" + file };
}

bool FileNames::Add(std::vector<std::byte> file, std::string_view table, ReadReport& report) {
    // The three tables are checked by their shape, an id and a path: their layout number differs from one set of data
    // to another.
    NameTable names;
    if (const char* const fault = ReadNames(file, names)) {
        return report.Refuse(std::string(table) + ": " + fault);
    }
    std::vector<Entry> added;
    added.reserve(names.rows.size());
    size_t leftOut = 0;
    for (size_t row = 0; row < names.rows.size(); ++row) {
        const auto [id, pathAt] = names.rows[row];
        if (pathAt >= names.texts.size()) {
            return report.Refuse(std::string(table) + ": the path of row " + std::to_string(row) + " is outside the texts");
        }
        // No further than the longest path: rows that all name one long text cost no more than others.
        std::string_view path;
        if (!TextUntilZero(names.texts, pathAt, std::min(names.texts.size(), pathAt + LONGEST_PATH + 1), path) || path.empty()) {
            leftOut += 1;
            continue;
        }
        added.push_back({ id, static_cast<uint32_t>(path.size()), path.data() });
    }
    // The texts stay where they are in memory when the file changes hands.
    std::vector<std::byte> kept = std::move(file);
    const std::unique_lock lock(this->m_lock);
    this->m_leftOut += leftOut;
    // A text the names already keep is used where it is. A table that only gives ids names they had before, as when
    // the tables of two maps are added in turn, then needs nothing of its file.
    for (Entry& entry : added) {
        const auto known = this->m_known.find(std::string_view(entry.text, entry.length));
        if (known != this->m_known.end()) {
            entry.text = known->data();
        }
    }
    std::vector<Entry> taken;
    this->Merge(added, &taken);
    const char* const first = Characters(Bytes(kept)).data();
    const char* const last = first + kept.size();
    bool fromFile = false;
    for (const Entry& entry : taken) {
        if (std::greater_equal<const char*>()(entry.text, first) && std::less<const char*>()(entry.text, last)) {
            fromFile = this->m_known.insert(std::string_view(entry.text, entry.length)).second || fromFile;
        }
    }
    if (fromFile) {
        this->m_tables.push_back(std::move(kept));
    }
    return true;
}

const char* FileNames::Keep(std::string_view text) {
    static constexpr size_t PAGE = 64 * 1024;
    if (this->m_pages.empty() || this->m_pages.back().size() - this->m_pageUsed < text.size() + 1) {
        this->m_pages.emplace_back(std::max(PAGE, text.size() + 1));
        this->m_pageUsed = 0;
    }
    char* place = this->m_pages.back().data() + this->m_pageUsed;
    std::copy(text.begin(), text.end(), place);
    place[text.size()] = '\0';
    this->m_pageUsed += text.size() + 1;
    return place;
}

void FileNames::Add(uint32_t id, std::string_view path) {
    const std::pair<uint32_t, std::string_view> one[] = { { id, path } };
    this->Add(one);
}

void FileNames::Add(std::span<const std::pair<uint32_t, std::string_view>> names) {
    const std::unique_lock lock(this->m_lock);
    std::vector<Entry> added;
    for (const auto& [id, path] : names) {
        if (path.empty() || path.size() > LONGEST_PATH) {
            this->m_leftOut += 1;
            continue;
        }
        // A name the id already has is not copied. The list is searched as it was before this call.
        const auto found = std::lower_bound(this->m_entries.begin(), this->m_entries.end(), id, [](const Entry& entry, uint32_t value) { return entry.id < value; });
        if (found != this->m_entries.end() && found->id == id && std::string_view(found->text, found->length) == path) {
            continue;
        }
        const auto known = this->m_known.find(path);
        added.push_back({ id, static_cast<uint32_t>(path.size()), known != this->m_known.end() ? known->data() : this->Keep(path) });
        this->m_known.insert(std::string_view(added.back().text, added.back().length));
    }
    this->Merge(added, nullptr);
}

void FileNames::Merge(std::vector<Entry>& added, std::vector<Entry>* taken) {
    const auto byId = [](const Entry& a, const Entry& b) { return a.id < b.id; };
    // A stable sort: of the rows of one id, the last is the latest, and it is the one that counts.
    std::stable_sort(added.begin(), added.end(), byId);
    std::vector<Entry> fresh;
    for (size_t i = 0; i < added.size(); ++i) {
        if (i + 1 < added.size() && added[i + 1].id == added[i].id) {
            continue;
        }
        const auto found = std::lower_bound(this->m_entries.begin(), this->m_entries.end(), added[i], byId);
        if (found == this->m_entries.end() || found->id != added[i].id) {
            fresh.push_back(added[i]);
        } else if (std::string_view(found->text, found->length) != std::string_view(added[i].text, added[i].length)) {
            *found = added[i]; // a new name for a known id takes its place where it is
            if (taken) {
                taken->push_back(added[i]);
            }
        }
    }
    if (!fresh.empty()) {
        const size_t before = this->m_entries.size();
        this->m_entries.insert(this->m_entries.end(), fresh.begin(), fresh.end());
        std::inplace_merge(this->m_entries.begin(), this->m_entries.begin() + static_cast<ptrdiff_t>(before), this->m_entries.end(), byId);
        if (taken) {
            taken->insert(taken->end(), fresh.begin(), fresh.end());
        }
    }
}

std::string_view FileNames::Find(uint32_t id) const {
    const std::shared_lock lock(this->m_lock);
    const auto found = std::lower_bound(this->m_entries.begin(), this->m_entries.end(), id, [](const Entry& entry, uint32_t value) { return entry.id < value; });
    if (found == this->m_entries.end() || found->id != id) {
        return {};
    }
    return std::string_view(found->text, found->length);
}

std::string FileNames::Name(uint32_t id, std::string_view extension) const {
    const std::string_view found = this->Find(id);
    return found.empty() ? Fallback(id, extension) : std::string(found);
}

std::string FileNames::Fallback(uint32_t id, std::string_view extension) {
    return "fdid\\" + std::to_string(id) + "." + std::string(extension);
}

size_t FileNames::Count() const {
    const std::shared_lock lock(this->m_lock);
    return this->m_entries.size();
}

size_t FileNames::LeftOut() const {
    const std::shared_lock lock(this->m_lock);
    return this->m_leftOut;
}

} // namespace Formats
