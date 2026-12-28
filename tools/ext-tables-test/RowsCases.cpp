// The table "rows": nothing of it before the client has read its tables, then every value of every table against the .dbc
// file itself, which this file reads on its own. The values come by the number of their column: which member of its record
// a table keeps one in is not seen here, but in the last sum of --tables.
#include <algorithm>
#include <chrono>
#include <cstdint>
#include <cstring>
#include <filesystem>
#include <map>
#include <string>
#include <thread>
#include <tuple>
#include <unordered_map>
#include <vector>
#include "engine/blizzard-core/files/SFile2-Core.h"
#include "engine/console/Types.h"
#include "engine/console/ConsoleVar.h"
#include "game/app/Client.h"
#include "game/data/dbc/DBClient.h"
#include "game/data/dbc/StockTables.h"
#include "game/ecs/Ecs.h"
#include "game/extensions/Common.h"
#include "tools/ext-tables-test/Checks.h"
#include "tools/ext-tables-test/Scripts.h"

static const ext_rows_api& s_api = ExtensionTables::g_rows;

/// Nothing answers for this table, whatever its address is, and nothing is written.
static bool IsSilent(const void* table) {
    int32_t id = 7;
    uint32_t number = 7;
    return s_api.place(table, 1) == EXT_ROWS_NONE && !s_api.id(table, 0, &id) && !s_api.number(table, 0, 0, &number) && !s_api.text(table, 0, 0) && id == 7 && number == 7;
}

void RowsCases() {
    Case("rows: nothing before the client has read its tables");
    ext_rows_table out = { sizeof(out), 7, 7, 7, 7, 7 };
    CHECK(!s_api.find("Spell", &out) && !s_api.find("Spell", nullptr) && !s_api.find(nullptr, &out) && !s_api.find("", &out));
    CHECK(out.rows == 7 && out.columns == 7 && out.least_id == 7 && out.most_id == 7 && out.newer == 7);
    CHECK(IsSilent(nullptr) && IsSilent(&out));
}

namespace {

/// The columns of one byte of the files that have some, by their number: the first and the count of each run. All the
/// others are of 32 bits.
const std::map<std::string, std::vector<std::pair<uint32_t, uint32_t>>> BYTE_COLUMNS = {
    { "CharBaseInfo", { { 0, 2 } } },
    { "CharStartOutfit", { { 1, 4 } } },
    { "PowerDisplay", { { 3, 3 } } },
    { "SpellChainEffects", { { 39, 5 } } },
    { "SpellItemEnchantmentCondition", { { 1, 5 }, { 11, 10 }, { 26, 5 } } },
};

constexpr uint32_t LANGUAGE_COLUMNS = 17;

/// A .dbc file as its bytes say it.
class RawTable {
    public:
    uint32_t m_rows = 0;
    uint32_t m_columns = 0;

    bool Open(const std::string& name) {
        const std::string file = "DBFilesClient\\" + name + ".dbc";
        const auto keep = [](void* user, const void* bytes, uint32_t size) { static_cast<std::string*>(user)->assign(static_cast<const char*>(bytes), size); };

        if (ExtensionTables::g_files.read(file.c_str(), 0, 1u << 30, keep, &this->m_file) != EXT_FILE_OK || this->m_file.size() < HEADER || this->m_file.compare(0, 4, "WDBC")) {
            return false;
        }

        this->m_rows = this->Word(4);
        this->m_columns = this->Word(8);
        this->m_rowSize = this->Word(12);
        this->m_texts = HEADER + static_cast<size_t>(this->m_rows) * this->m_rowSize;
        this->m_offsets.clear();
        std::vector<uint32_t> widths(this->m_columns, 4);

        if (const auto bytes = BYTE_COLUMNS.find(name); bytes != BYTE_COLUMNS.end()) {
            for (const auto& [first, count] : bytes->second) {
                std::fill_n(widths.begin() + first, count, 1);
            }
        }

        uint32_t offset = 0;

        for (const uint32_t width : widths) {
            this->m_offsets.push_back({ offset, width });
            offset += width;
        }

        return offset == this->m_rowSize && this->m_file.size() >= this->m_texts + this->Word(16);
    }

    uint32_t Number(uint32_t row, uint32_t column) const {
        const auto [offset, width] = this->m_offsets[column];
        const size_t at = HEADER + static_cast<size_t>(row) * this->m_rowSize + offset;
        return width == 1 ? static_cast<uint8_t>(this->m_file[at]) : this->Word(at);
    }

    /// The text a column names; an empty one when the file has none there.
    const char* Text(uint32_t row, uint32_t column) const {
        const size_t at = this->m_texts + this->Number(row, column);
        return at < this->m_file.size() ? this->m_file.c_str() + at : "";
    }

    private:
    static constexpr size_t HEADER = 20;

    uint32_t Word(size_t at) const {
        uint32_t word;
        memcpy(&word, this->m_file.data() + at, sizeof(word));
        return word;
    }

    std::string m_file;
    size_t m_texts = 0;
    uint32_t m_rowSize = 0;
    std::vector<std::pair<uint32_t, uint32_t>> m_offsets;
};

/// What was compared.
struct Counts {
    uint64_t numbers = 0;
    uint64_t texts = 0;
    uint64_t localised = 0;
    uint32_t withoutId = 0;
};

} // namespace

/// True when the 17 columns from this one give one same text in every row.
static bool IsLocalised(const void* table, const RawTable& raw, uint32_t first) {
    if (first + LANGUAGE_COLUMNS > raw.m_columns) {
        return false;
    }

    for (uint32_t row = 0; row < raw.m_rows; row++) {
        const char* text = s_api.text(table, row, first);

        for (uint32_t column = first + 1; column < first + LANGUAGE_COLUMNS; column++) {
            if (!text || s_api.text(table, row, column) != text) {
                return false;
            }
        }
    }

    return true;
}

/// Every row and every column of a table against its file. The number of a row is its first column, or its place.
static bool IsAsItsFile(const std::string& name, Counts& counts) {
    RawTable raw;
    ext_rows_table shape = { sizeof(shape), 0, 0, 0, 0, 0 };
    const void* table = s_api.find(name.c_str(), &shape);

    if (!table || !raw.Open(name) || shape.rows != raw.m_rows || shape.columns != raw.m_columns) {
        printf("    %s: %s, %u rows and %u columns, the file %u and %u\n", name.c_str(), table ? "held" : "not held", shape.rows, shape.columns, raw.m_rows, raw.m_columns);
        return false;
    }

    for (uint32_t column = 0; raw.m_rows && column < raw.m_columns; column++) {
        if (!s_api.text(table, 0, column)) {
            for (uint32_t row = 0; row < raw.m_rows; row++) {
                uint32_t number = 0;

                if (!s_api.number(table, row, column, &number) || number != raw.Number(row, column) || s_api.text(table, row, column)) {
                    printf("    %s: row %u column %u is %08x, in the file %08x\n", name.c_str(), row, column, number, raw.Number(row, column));
                    return false;
                }
            }

            counts.numbers += raw.m_rows;
            continue;
        }

        const bool isLocalised = IsLocalised(table, raw, column);
        const uint32_t inFile = column + (isLocalised ? static_cast<uint32_t>(s_locale) : 0);

        for (uint32_t row = 0; row < raw.m_rows; row++) {
            const char* text = s_api.text(table, row, column);
            uint32_t number = 7;

            if (!text || strcmp(text, raw.Text(row, inFile)) || s_api.number(table, row, column, &number) || number != 7) {
                printf("    %s: row %u column %u is \"%s\", in the file \"%s\"\n", name.c_str(), row, column, text ? text : "no text", raw.Text(row, inFile));
                return false;
            }
        }

        (isLocalised ? counts.localised : counts.texts) += raw.m_rows;
        column += isLocalised ? LANGUAGE_COLUMNS - 1 : 0;
    }

    std::vector<int32_t> ids(raw.m_rows);
    bool isColumn = true;
    bool isPlace = true;

    for (uint32_t row = 0; row < raw.m_rows; row++) {
        if (!s_api.id(table, row, &ids[row])) {
            return false;
        }

        isColumn = isColumn && static_cast<uint32_t>(ids[row]) == raw.Number(row, 0);
        isPlace = isPlace && static_cast<uint32_t>(ids[row]) == row;
    }

    // Of two rows with one number the last one is found.
    std::unordered_map<int32_t, uint32_t> last;

    for (uint32_t row = 0; row < raw.m_rows; row++) {
        last[ids[row]] = row;
    }

    const bool isFound = std::ranges::all_of(last, [&](const auto& one) { return s_api.place(table, one.first) == one.second; });
    const auto [least, most] = std::minmax_element(ids.begin(), ids.end());
    const bool isBounded = ids.empty() ? !shape.least_id && !shape.most_id : shape.least_id == *least && shape.most_id == *most && (*most == INT32_MAX || s_api.place(table, *most + 1) == EXT_ROWS_NONE);
    counts.withoutId += !isColumn;

    if ((!isColumn && !isPlace) || !isFound || !isBounded) {
        printf("    %s: the numbers of its rows are not those of the file\n", name.c_str());
        return false;
    }

    int32_t id = 7;
    uint32_t number = 7;
    return !s_api.id(table, raw.m_rows, &id) && !s_api.number(table, raw.m_rows, 0, &number) && !s_api.number(table, 0, raw.m_columns, &number) && !s_api.text(table, raw.m_rows, 0) && !s_api.text(table, 0, raw.m_columns) && !s_api.text(table, EXT_ROWS_NONE, EXT_ROWS_NONE) && id == 7 && number == 7;
}

// The patches above the others, in the order of their paths, as the client has them. The language is the first that is installed.
bool OpenData(const std::filesystem::path& data) {
    namespace fs = std::filesystem;
    std::string locale;

    for (int32_t i = 0; i < NUM_LOCALES && locale.empty(); i++) {
        const std::string name = s_iniLocaleNames[i];

        if (fs::exists(data / name / ("locale-" + name + ".MPQ"))) {
            locale = name;
            s_locale = static_cast<WOW_LOCALE>(i);
        }
    }

    if (locale.empty()) {
        return false;
    }

    CVar::Register("locale", "Set the game locale", CVAR_FLAGS::CVAR_NONE, locale.c_str(), nullptr, CATEGORY_DEFAULT, false, nullptr, false);
    std::vector<std::tuple<int, std::string>> archives;

    for (const fs::path& folder : { data, data / locale }) {
        for (const fs::directory_entry& entry : fs::directory_iterator(folder)) {
            std::string path = entry.path().string();
            std::string name = entry.path().filename().string();
            const auto lower = [](char letter) { return static_cast<char>(tolower(static_cast<unsigned char>(letter))); };
            std::ranges::transform(path, path.begin(), lower);
            std::ranges::transform(name, name.begin(), lower);

            if (name.ends_with(".mpq")) {
                std::string own = "patch-" + locale + ".mpq";
                std::ranges::transform(own, own.begin(), lower);
                archives.emplace_back(!name.starts_with("patch") ? 0 : name == "patch.mpq" || name == own ? 1 : 2, path);
            }
        }
    }

    std::ranges::sort(archives);
    int32_t priority = 1;

    for (const auto& [rank, path] : archives) {
        SArchive* archive = nullptr;

        if (!SFile::OpenArchive(path.c_str(), priority++, 0, &archive)) {
            printf("    not opened: %s\n", path.c_str());
        }
    }

    printf("    %zu archives, language %s\n", archives.size(), locale.c_str());
    return true;
}

/// The sum of three columns of Spell, as an extension scans them.
static uint64_t ScanSpells() {
    ext_rows_table shape = { sizeof(shape), 0, 0, 0, 0, 0 };
    const void* table = s_api.find("Spell", &shape);
    uint64_t sum = 0;

    for (uint32_t row = 0; row < shape.rows; row++) {
        for (const uint32_t column : { 1u, 28u, 133u }) {
            uint32_t number = 0;
            s_api.number(table, row, column, &number);
            sum += number;
        }
    }

    return sum;
}

void RowsOfData(const std::wstring& data, const std::wstring& folder) {
    ExtensionTables::Publish();
    RowsCases();
    // As in the client: the DLL is there before the tables are.
    CHECK(Ecs::ExtensionHostLoadFile((folder + L"\\host_rows.dll").c_str()));

    Case("rows: the client reads its tables");

    if (!OpenData(data)) {
        CHECK(!"no game data in the folder");
        return;
    }

    CHECK(!s_api.find("Spell", nullptr));
    ClientDBInitialize();

    Case("rows: every table against its file");
    {
        Counts counts;
        std::string newer;
        const std::span<const StockTable> tables = StockTables::Held();
        uint32_t same = 0;

        for (const StockTable& table : tables) {
            const std::string name(table.name);
            ext_rows_table shape = { sizeof(shape), 0, 0, 0, 0, 0 };
            same += IsAsItsFile(name, counts);
            s_api.find(name.c_str(), &shape);
            newer += shape.newer ? " " + name : "";
        }

        printf("    %u of %zu tables as their files: %llu numbers, %llu texts, %llu localised texts; %u tables number their rows by place\n", same, tables.size(), static_cast<unsigned long long>(counts.numbers), static_cast<unsigned long long>(counts.texts), static_cast<unsigned long long>(counts.localised), counts.withoutId);
        printf("    with a newer file:%s\n", newer.c_str());
        CHECK(same == tables.size() && tables.size() == 236);
    }

    Case("rows: names, places, columns and tables that are not there");
    const void* spells = s_api.find("Spell", nullptr);
    {
        ext_rows_table shape = { sizeof(shape), 0, 0, 0, 0, 0 };

        for (const auto& [name, columns] : { std::pair("Spell", 234u), std::pair("ChrRaces", 69u), std::pair("ScalingStatValues", 24u), std::pair("SpellItemEnchantmentCondition", 31u) }) {
            CHECK(s_api.find(name, &shape) && shape.rows && shape.columns == columns);
        }

        CHECK(spells && s_api.find("sPELL", nullptr) == spells);
        CHECK(!s_api.find("Spel", nullptr) && !s_api.find("Spells", nullptr) && !s_api.find("Spell.dbc", nullptr) && !s_api.find("DBFilesClient\\Spell", nullptr) && !s_api.find("", nullptr) && !s_api.find(nullptr, nullptr));
        // Without a record of the 3.3.5 client.
        for (const char* withheld : { "AnimationData", "Emotes", "Light", "LightParams", "LightSkybox" }) {
            CHECK(!s_api.find(withheld, nullptr));
        }

        shape = { sizeof(shape) - 4, 7, 7, 7, 7, 7 };
        CHECK(!s_api.find("Spell", &shape) && shape.rows == 7);
        CHECK(IsSilent(nullptr) && IsSilent(&shape) && IsSilent(&s_api) && IsSilent(static_cast<const char*>(spells) + StockTables::MOST));
        CHECK(!s_api.id(spells, 0, nullptr) && !s_api.number(spells, 0, 0, nullptr));
        CHECK(s_api.place(spells, 0) == EXT_ROWS_NONE && s_api.place(spells, -1) == EXT_ROWS_NONE && s_api.place(spells, INT32_MIN) == EXT_ROWS_NONE);
    }

    Case("rows: from four threads at once");
    {
        const uint64_t sum = ScanSpells();
        uint64_t sums[4] = {};
        std::vector<std::thread> threads;

        for (uint64_t& one : sums) {
            threads.emplace_back([&one] { one = ScanSpells(); });
        }

        for (std::thread& thread : threads) {
            thread.join();
        }

        CHECK(sum && std::ranges::all_of(sums, [&](uint64_t one) { return one == sum; }));
    }

    Case("rows: a scan of Spell for three columns");
    {
        double best = 1e9;

        for (int run = 0; run < 5; run++) {
            const auto start = std::chrono::steady_clock::now();
            CHECK(ScanSpells());
            best = std::min(best, std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - start).count());
        }

        ext_rows_table shape = { sizeof(shape), 0, 0, 0, 0, 0 };
        s_api.find("Spell", &shape);
        printf("    %u rows: %.2f ms, %.1f ns a value (best of 5)\n", shape.rows, best, best * 1e6 / (3.0 * shape.rows));
    }

    RunsOfData();

    Case("rows: a small host reads a row of the client");
    ExtensionTables::BeginFrame();
    PrintLog("host-rows");
    CHECK(Logged("host-rows rows 21 columns 69 place 1 model 51 prefix Or name Orc") == 1);

    Case("rows: nothing once the DLL is gone, nor once the client lets its tables go");
    Ecs::ExtensionHostStop();
    CHECK(!s_api.find("Spell", nullptr) && IsSilent(spells));
    ExtensionTables::Publish();
    CHECK(s_api.find("Spell", nullptr) == spells && !IsSilent(spells));
    ClientDBShutdown();
    CHECK(!s_api.find("Spell", nullptr) && IsSilent(spells));
}
