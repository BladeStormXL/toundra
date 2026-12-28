// FormatCheck tables: the tables the client holds as rows, read from loose files as the client reads them from its archives.
#include "Commands.h"
#include "Files.h"
#include "TableReport.h"

#include "tools/formats-test/Built.h"

#include "game/data/TableRows.h"
#include "game/data/Tables.h"
#include "game/data/db2/CreatureRows.h"
#include "game/data/db2/GroundEffectRows.h"
#include "game/data/db2/LiquidRows.h"

#include <atomic>
#include <chrono>
#include <cstdlib>
#include <random>
#include <thread>

#include <windows.h>

#include <psapi.h>

using namespace Formats;
using TableReport::File;

namespace {

/// The two texts of ChrClasses a player reads. The client holds no such rows yet: the table has a file for each
/// language in the newer data, which the tables of light and of liquids do not, and shows how a language is read.
struct ClassNameRow {
    static constexpr TableFiles FILES = { .newer = "ChrClasses", .layout = 0xAFC9B0C2 };
    uint32_t id = 0;
    const char* name = "";
    const char* description = "";

    static std::span<const RowColumn> NewerColumns() {
        static constexpr RowColumn COLUMNS[] = {
            { offsetof(ClassNameRow, id), COLUMN_ID, 1, ColumnKind::U32 },
            { offsetof(ClassNameRow, name), 0, 1, ColumnKind::Text },
            { offsetof(ClassNameRow, description), 5, 1, ColumnKind::Text },
        };
        return COLUMNS;
    }
};

template <class Each, class... Rows>
void EachNewer(Each&& each, RowTypes<Rows...>) {
    const auto one = [&]<class Row>() {
        if constexpr (NewerRow<Row>) {
            each.template operator()<Row>();
        }
    };
    (one.template operator()<Rows>(), ...);
}

/// Calls `each` once for every row type of a table of the client that has a newer file.
template <class Each>
void EachTable(Each&& each) {
    EachNewer(each, HeldRows());
}

/// The files of a table in a folder, in the order the client reads them: the 3.3.5 file, the newer file of the
/// language, the newer file.
template <class Row>
std::vector<File> Sources(const std::filesystem::path& folder, const std::string& locale) {
    std::vector<File> sources;
    const std::string name = Row::FILES.newer;
    const auto add = [&](const std::string& file) {
        File source;
        source.name = file;
        if (ReadFile(folder / file, source.bytes)) {
            sources.push_back(std::move(source));
        }
    };
    if (Row::FILES.stock) {
        add(std::string(Row::FILES.stock) + ".dbc");
    }
    if (!locale.empty()) {
        add(locale + "\\" + name + ".db2");
    }
    add(name + ".db2");
    return sources;
}

// ---- Tables made in code

int s_failed = 0;

#define CHECK(condition)                                                    \
    do {                                                                    \
        if (!(condition)) {                                                 \
            std::printf("    FAILED line %d: %s\n", __LINE__, #condition);  \
            s_failed += 1;                                                  \
        }                                                                   \
    } while (false)

/// A value of a record of a 3.3.5 table: a number, or a text of the block of texts.
struct StockValue {
    uint32_t number = 0;
    const char* text = nullptr;

    StockValue(uint32_t value) : number(value) {}
    StockValue(int value) : number(static_cast<uint32_t>(value)) {}
    StockValue(float value) { std::memcpy(&this->number, &value, sizeof(value)); }
    StockValue(const char* value) : text(value) {}
};

/// A 3.3.5 table: a header of five numbers, the records, the texts.
std::vector<std::byte> MakeStock(uint32_t fields, const std::vector<std::vector<StockValue>>& rows) {
    Built::Writer file;
    std::string texts(1, '\0');
    file.Text("WDBC");
    file.U32(static_cast<uint32_t>(rows.size()));
    file.U32(fields);
    file.U32(fields * 4);
    const size_t textsSizeAt = file.Size();
    file.U32(0);
    for (const std::vector<StockValue>& row : rows) {
        for (const StockValue& value : row) {
            if (value.text) {
                file.U32(static_cast<uint32_t>(texts.size()));
                texts += value.text;
                texts += '\0';
            } else {
                file.U32(value.number);
            }
        }
    }
    file.Set32(textsSizeAt, static_cast<uint32_t>(texts.size()));
    file.Text(texts);
    return file.bytes;
}

/// @param locked    rows of a second part of the file, encrypted: a reader has no key for them
std::vector<std::byte> MakeSkyboxes(const std::vector<std::tuple<uint32_t, std::string, uint32_t, uint32_t>>& rows, uint32_t layout = LightSkyboxRow::FILES.layout,
                                    const std::vector<std::tuple<uint32_t, std::string, uint32_t, uint32_t>>& locked = {}) {
    Built::Table spec;
    spec.layoutHash = layout;
    spec.fields = { Built::Field{ Built::Store::Plain, 32, 1, true }, Built::Field{}, Built::Field{}, Built::Field{} };
    spec.sections.resize(locked.empty() ? 1 : 2);
    const auto add = [&spec](size_t section, const std::tuple<uint32_t, std::string, uint32_t, uint32_t>& values) {
        const auto& [id, name, flags, model] = values;
        Built::Row row;
        row.id = id;
        row.values = { {}, { flags }, { model }, { 0 } };
        row.texts = { name };
        spec.sections[section].rows.push_back(row);
    };
    for (const auto& row : rows) {
        add(0, row);
    }
    for (const auto& row : locked) {
        spec.sections[1].key = 0x1122334455667788ull;
        add(1, row);
    }
    return Built::Make(spec);
}

uint32_t FloatBits(float value) {
    uint32_t bits;
    std::memcpy(&bits, &value, sizeof(bits));
    return bits;
}

std::vector<std::byte> MakeLights(const std::vector<std::pair<uint32_t, int32_t>>& rows) {
    Built::Table spec;
    spec.layoutHash = LightRow::FILES.layout;
    spec.fields = { Built::Field{ Built::Store::Plain, 32, 3 }, Built::Field{}, Built::Field{}, Built::Field{ Built::Store::Plain, 16, 1 }, Built::Field{ Built::Store::Plain, 16, 8 } };
    spec.sections.resize(1);
    for (const auto& [id, map] : rows) {
        Built::Row row;
        row.id = id;
        row.values = { { FloatBits(1.0f), FloatBits(2.0f), FloatBits(3.0f) }, { FloatBits(10.0f) }, { FloatBits(20.0f) }, { static_cast<uint32_t>(map) & 0xFFFF }, { id, 0, 0, 0, 0, 0, 0, 0 } };
        spec.sections[0].rows.push_back(row);
    }
    return Built::Make(spec);
}

std::string_view Name(const LightSkyboxRow* row) {
    return row ? std::string_view(row->name) : std::string_view("(no row)");
}

/// A table filled from files made in code, and what came of each.
template <class Row>
struct Filled {
    RowTable<Row> table;
    std::vector<ReadReport> refused;
    std::vector<TableReport::FileCount> files;

    explicit Filled(std::vector<File> sources) { this->files = TableReport::Fill(this->table, std::move(sources), this->refused); }
};

void TestJoins() {
    const std::vector<std::byte> stock = MakeStock(3, { { 1, "sky\\one.m2", 0 }, { 5, "two", 2 }, { 3, "", 1 } });
    const std::vector<std::byte> modern = MakeSkyboxes({ { 5, "label", 7, 77 }, { 9, "nine", 0, 99 } });

    // The 3.3.5 file alone: its rows, in its order, and nothing else.
    {
        const Filled<LightSkyboxRow> made({ { "stock", stock } });
        const RowTable<LightSkyboxRow>& table = made.table;
        CHECK(made.refused.empty() && table.Size() == 3 && table.At(0)->id == 1 && table.At(1)->id == 5 && table.At(2)->id == 3);
        CHECK(Name(table.Find(1)) == "sky\\one.m2" && Name(table.Find(3)).empty() && table.Find(5)->flags == 2 && table.Find(5)->model == 0);
        CHECK(!table.IsNewer(*table.Find(5)) && table.Find(9) == nullptr && made.files.size() == 1 && made.files[0].isRead && made.files[0].rows == 3);
    }
    // Both: the row of the newer file wins, and the one of the 3.3.5 file is kept apart, whole.
    {
        const Filled<LightSkyboxRow> made({ { "stock", stock }, { "modern", modern } });
        const RowTable<LightSkyboxRow>& table = made.table;
        CHECK(made.refused.empty() && table.Size() == 4 && table.At(0)->id == 5 && table.At(1)->id == 9 && table.At(2)->id == 1 && table.At(3)->id == 3);
        CHECK(Name(table.Find(5)) == "label" && table.Find(5)->model == 77 && table.Find(5)->flags == 7 && table.IsNewer(*table.Find(5)));
        CHECK(Name(table.FindStock(5)) == "two" && table.FindStock(5)->model == 0 && table.FindStock(5)->flags == 2 && !table.IsNewer(*table.FindStock(5)));
        CHECK(table.FindNewer(5) == table.Find(5) && table.FindNewer(1) == nullptr && table.FindStock(9) == nullptr && table.FindStock(1) == table.Find(1));
        TableReport::Totals totals;
        TableReport::Walk(table, &totals);
        CHECK(totals.wrongRows == 0 && totals.badTexts == 0 && totals.texts == 5);
    }
    // A newer file with another layout: left out, with the table and both numbers; the 3.3.5 rows are there.
    {
        const Filled<LightSkyboxRow> made({ { "stock", stock }, { "other.db2", MakeSkyboxes({ { 9, "nine", 0, 99 } }, 0x11111111) } });
        CHECK(made.refused.size() == 1 && made.refused[0].file == "other.db2" && made.refused[0].reason.find("LightSkybox") == 0);
        CHECK(made.refused.size() == 1 && made.refused[0].reason.find("0x11111111") != std::string::npos && made.refused[0].reason.find("0x9D4956FF") != std::string::npos);
        CHECK(made.table.Size() == 3 && made.table.Find(9) == nullptr && made.files.size() == 2 && !made.files[1].isRead);
        if (!made.refused.empty()) {
            std::printf("    a newer file with another layout says: %s\n", made.refused[0].Text().c_str());
        }
    }
    // A 3.3.5 file that names a text it does not have: the text is empty, and counted.
    {
        std::vector<std::byte> damaged = stock;
        Built::Set32(damaged, 20 + 12 + 4, 0x7FFFFFF0); // the text of the second record
        const Filled<LightSkyboxRow> made({ { "stock", damaged }, { "modern", modern } });
        CHECK(made.refused.empty() && made.files[0].strayTexts == 1 && Name(made.table.FindStock(5)).empty() && Name(made.table.Find(5)) == "label" && Name(made.table.Find(1)) == "sky\\one.m2");
    }
    // One with more columns, or cut short: left out whole, and the newer rows are there.
    {
        const Filled<LightSkyboxRow> wide({ { "stock", MakeStock(4, { { 1, "a", 0, 0 } }) }, { "modern", modern } });
        CHECK(wide.refused.size() == 1 && wide.refused[0].file == "stock" && wide.table.Size() == 2 && wide.table.StockRows().empty());
        const Filled<LightSkyboxRow> cut({ { "stock", std::vector<std::byte>(stock.begin(), stock.begin() + 30) } });
        CHECK(cut.refused.size() == 1 && cut.table.Size() == 0 && !TableReport::AnyRead(cut.files));
    }
    // A table without a 3.3.5 file refuses one.
    {
        const Filled<LightDataRow> made({ { "stock", stock } });
        CHECK(made.refused.size() == 1 && made.refused[0].reason.find("LightData") == 0 && made.table.Size() == 0);
    }
    // Every member of a row of the 3.3.5 file is the field of the file; the others keep the value of the row type.
    {
        const Filled<LightParamsRow> made({ { "stock", MakeStock(9, { { 12, 1, 34, 56, 0.5f, 0.25f, 1.0f, 0.75f, 0.125f } }) } });
        const LightParamsRow* row = made.table.Find(12);
        CHECK(row && row->highlightSky == 1 && row->lightSkyboxId == 34 && row->cloudTypeId == 56 && row->glow == 0.5f && row->waterShallowAlpha == 0.25f && row->waterDeepAlpha == 1.0f);
        CHECK(row && row->oceanShallowAlpha == 0.75f && row->oceanDeepAlpha == 0.125f && row->flags == 0 && row->sunPolar == 0.0f && row->later[22] == 0);
    }
    // Light: a row of the newer file joins on every map, one the 3.3.5 file lights too, and wins the id both have.
    {
        const std::vector<std::byte> lights = MakeStock(15, { { 1, 0, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f, 12, 13, 0, 0, 0, 0, 0, 0 }, { 2, 1, 36.0f, 72.0f, 108.0f, 360.0f, 720.0f, 14, 0, 0, 0, 0, 0, 0, 0 } });
        const Filled<LightRow> made({ { "stock", lights }, { "modern", MakeLights({ { 100, 1 }, { 101, 2863 }, { 2, 2863 }, { 102, 2863 } }) } });
        const RowTable<LightRow>& table = made.table;
        CHECK(made.refused.empty() && table.Size() == 5 && table.Find(100) && table.Find(100)->map == 1 && table.Find(101) && table.Find(102) && table.Find(101)->map == 2863);
        CHECK(table.Find(2)->map == 2863 && table.Find(2)->position[1] == 2.0f && table.Find(2)->falloffEnd == 20.0f && table.Find(2)->params[0] == 2 && table.Find(1)->params[1] == 13);
        CHECK(table.IsNewer(*table.Find(2)) && !table.IsNewer(*table.Find(1)));
        const LightRow* older = table.FindStock(2);
        CHECK(older && older->map == 1 && older->position[1] == 72.0f && older->falloffStart == 360.0f && older->falloffEnd == 720.0f && older->params[0] == 14);
        CHECK(table.Find(101)->position[2] == 3.0f && table.Find(101)->params[0] == 101);
    }
    // A language: its file first, then the file of every language, which gives the rows the first lacks.
    {
        const Filled<LightSkyboxRow> made({ { "frFR", MakeSkyboxes({ { 1, "Chaman \xC3\xA9lite", 0, 0 }, { 2, "Guerrier", 0, 0 } }) }, { "base", MakeSkyboxes({ { 1, "Shaman", 0, 0 }, { 2, "Warrior", 0, 0 }, { 3, "Mage", 0, 0 } }) } });
        const RowTable<LightSkyboxRow>& table = made.table;
        CHECK(made.refused.empty() && table.Size() == 3 && Name(table.Find(1)) == "Chaman \xC3\xA9lite" && Name(table.Find(2)) == "Guerrier" && Name(table.Find(3)) == "Mage");
        CHECK(TableReport::IsUtf8(Name(table.Find(1))) && !TableReport::IsUtf8("Chaman \xE9lite") && !TableReport::IsUtf8("cut \xC3"));
    }
    // A part of a newer file the reader has no key for: its rows are not in the table, and the count says how many.
    {
        const Filled<LightSkyboxRow> made({ { "stock", stock }, { "modern", MakeSkyboxes({ { 9, "nine", 0, 99 } }, LightSkyboxRow::FILES.layout, { { 20, "locked", 0, 1 }, { 21, "locked too", 0, 2 } }) } });
        CHECK(made.refused.empty() && made.table.Size() == 4 && made.table.Find(9) && !made.table.Find(20) && !made.table.Find(21));
        CHECK(made.files.size() == 2 && made.files[0].keptBack == 0 && made.files[1].rows == 1 && made.files[1].keptBack == 2);
    }
}

/// Small models of the ground as the newer file has them: the number of the model, the flags, two scales.
std::vector<std::byte> MakeDoodads(const std::vector<std::tuple<uint32_t, uint32_t, uint32_t, float>>& rows) {
    Built::Table spec;
    spec.layoutHash = GroundEffectDoodadRow::FILES.layout;
    spec.fields.resize(9);
    spec.sections.resize(1);
    for (const auto& [id, model, flags, animScale] : rows) {
        Built::Row row;
        row.id = id;
        row.values = { { model }, { flags }, { FloatBits(animScale) }, { FloatBits(0.5f) }, { 0 }, { 0 }, { 0 }, { 0 }, { 0 } };
        spec.sections[0].rows.push_back(row);
    }
    return Built::Make(spec);
}

/// The rows of a newer file that lacks a column of the 3.3.5 one: neither row takes anything from the other.
void TestTwoFiles() {
    const std::vector<std::byte> stock = MakeStock(3, { { 5, "first.m2", 1 }, { 1, "one.m2", 4 }, { 5, "five.m2", 2 }, { 3, "", 1 } });
    const std::vector<std::byte> modern = MakeDoodads({ { 5, 555, 0, 1.5f }, { 9, 999, 6, 2.0f } });
    // Of an id both have the newer row is as its file has it: no path, which only the 3.3.5 file has, and flags of 0 are 0. The
    // 3.3.5 row is whole beside it: the last one of that id in its file.
    {
        const Filled<GroundEffectDoodadRow> made({ { "stock", stock }, { "modern", modern } });
        const RowTable<GroundEffectDoodadRow>& table = made.table;
        const GroundEffectDoodadRow* five = table.Find(5);
        CHECK(made.refused.empty() && table.Size() == 4 && five && table.IsNewer(*five) && five->model == 555 && five->flags == 0 && five->animScale == 1.5f && five->pushScale == 0.5f && std::string_view(five->path).empty());
        const GroundEffectDoodadRow* older = table.FindStock(5);
        CHECK(older && older != five && older->flags == 2 && older->model == 0 && older->animScale == 0.0f && std::string_view(older->path) == "five.m2");
        CHECK(table.Find(9) && table.Find(9)->model == 999 && std::string_view(table.Find(9)->path).empty() && std::string_view(table.Find(1)->path) == "one.m2" && table.Find(1)->flags == 4);
        TableReport::Totals totals;
        TableReport::Walk(table, &totals);
        CHECK(totals.wrongRows == 0 && totals.badTexts == 0);
    }
    // The newer file alone, and the 3.3.5 one with a newer one that is cut or foreign.
    {
        const Filled<GroundEffectDoodadRow> alone({ { "modern", modern } });
        CHECK(alone.refused.empty() && alone.table.Size() == 2 && alone.table.Find(5)->model == 555 && !alone.table.FindStock(5) && !alone.table.Find(1));
        const std::vector<std::byte> cut(modern.begin(), modern.begin() + static_cast<ptrdiff_t>(modern.size() / 2));
        for (const std::vector<std::byte>& bad : { cut, MakeSkyboxes({ { 5, "label", 7, 77 } }), MakeStock(4, { { 5, "a", 0, 0 } }) }) {
            const Filled<GroundEffectDoodadRow> made({ { "bad", bad }, { "stock", stock } });
            CHECK(made.refused.size() == 1 && made.table.Size() == 4 && made.table.NewerRows().empty() && made.table.Find(5)->flags == 2);
        }
    }
    // The file of a language wins over the one of every language, and both over the 3.3.5 one.
    {
        const Filled<GroundEffectDoodadRow> made({ { "stock", stock }, { "frFR", MakeDoodads({ { 5, 50, 1, 1.0f } }) }, { "base", modern } });
        CHECK(made.table.Find(5)->model == 50 && made.table.Find(9)->model == 999 && made.table.NewerRows().size() == 2 && std::string_view(made.table.FindStock(5)->path) == "five.m2");
    }
}

/// The size of a tamed pet: a column of the newer file alone, which leaves the row of the 3.3.5 file as it is.
void TestTamedPets() {
    constexpr size_t FIELDS = 34;
    constexpr size_t MODEL_SCALE = 21;
    constexpr size_t TAMED_SCALE = 29;
    Built::Table spec;
    spec.layoutHash = CreatureModelRow::FILES.layout;
    spec.fields.resize(FIELDS);
    spec.fields[0].elements = 6;
    spec.fields[14].bits = 8;
    spec.fields[33].elements = 2;
    spec.sections.resize(1);
    for (const auto& [id, scale] : { std::pair(7u, 0.25f), std::pair(8u, 0.0f) }) {
        Built::Row row;
        row.id = id;
        for (const Built::Field& field : spec.fields) {
            row.values.emplace_back(field.elements, 0);
        }
        row.values[MODEL_SCALE] = { FloatBits(1.5f) };
        row.values[TAMED_SCALE] = { FloatBits(scale) };
        spec.sections[0].rows.push_back(row);
    }
    constexpr uint32_t STOCK_FIELDS = CreatureModelRow::StockColumns().SHAPE.columns;
    std::vector<StockValue> stock(STOCK_FIELDS, StockValue(0));
    stock[0] = 7;
    stock[2] = "boar.m2";
    stock[4] = 2.0f;

    const Filled<CreatureModelRow> made({ { "stock", MakeStock(STOCK_FIELDS, { stock }) }, { "modern", Built::Make(spec) } });
    const RowTable<CreatureModelRow>& table = made.table;
    const CreatureModelRow* newer = table.Find(7);
    const CreatureModelRow* old = table.FindStock(7);
    CHECK(made.refused.empty());
    CHECK(newer && newer->modelScale == 1.5f && newer->tamedPetScale == 0.25f && table.Find(8) && table.Find(8)->tamedPetScale == 0.0f);
    CHECK(old && old != newer && old->modelScale == 2.0f && old->tamedPetScale == 1.0f);
}

/// The objects a table places on the maps, as the newer file has them: which are props, and who sees them.
void TestPlacedObjects() {
    using enum Built::Store;
    Built::Table spec;
    spec.layoutHash = PlacedObjectRow::FILES.layout;
    // The name, the place, the turn, the id, the map, the display, the flags, the size, the type, the use of the phase, the phase, its group,
    // one more, the properties.
    spec.fields.resize(14);
    spec.fields[0].text = true;
    spec.fields[1].elements = 3;
    spec.fields[2].elements = 4;
    spec.fields[7] = { .store = Common, .defaultValue = FloatBits(1.0f) };
    spec.fields[13].elements = PlacedObjectRow::PROPERTIES;
    spec.sections.resize(1);
    const auto add = [&](uint32_t id, uint32_t type, uint32_t use, uint32_t phase, uint32_t group, uint32_t serverOnly) {
        Built::Row row;
        row.id = id;
        row.values = { {}, { FloatBits(1.5f), FloatBits(-2.0f), FloatBits(3.0f) }, { 0, 0, FloatBits(0.6f), FloatBits(0.8f) }, { id }, { 12 }, { 7 }, { 0 },
            { FloatBits(id == 1 ? 0.7f : 1.0f) }, { type }, { use }, { phase }, { group }, { 0 }, { 0, 0, serverOnly, 1, 0, 0, 0, 0 } };
        row.texts.resize(14);
        row.texts[0] = "a sign";
        spec.sections[0].rows.push_back(row);
    };
    add(1, PlacedObjectRow::TYPE_GENERIC, 0, 0, 0, 0);
    add(2, PlacedObjectRow::TYPE_GENERIC, 0, 40, 0, 0);
    add(3, PlacedObjectRow::TYPE_GENERIC, 1, 40, 0, 0);
    add(4, PlacedObjectRow::TYPE_GENERIC, 2, 40, 0, 0);
    add(5, PlacedObjectRow::TYPE_GENERIC, 0, 0, 50, 1);
    add(6, 10, 0, 0, 0, 0);

    const Filled<PlacedObjectRow> made({ { "modern", Built::Make(spec) } });
    const RowTable<PlacedObjectRow>& table = made.table;
    CHECK(made.refused.empty() && table.Size() == 6);
    if (table.Size() != 6) {
        return;
    }
    const PlacedObjectRow& one = *table.Find(1);
    CHECK(one.position[0] == 1.5f && one.position[1] == -2.0f && one.position[2] == 3.0f && one.rotation[2] == 0.6f && one.rotation[3] == 0.8f);
    CHECK(one.map == 12 && one.display == 7 && one.scale == 0.7f && table.Find(2)->scale == 1.0f && one.properties[3] == 1);
    CHECK(one.IsProp() && !table.Find(5)->IsProp() && !table.Find(6)->IsProp());
    // Outside of all phases, then in the phase of the row.
    CHECK(one.IsSeen(false) && !table.Find(2)->IsSeen(false) && table.Find(3)->IsSeen(false) && table.Find(4)->IsSeen(false) && !table.Find(5)->IsSeen(false));
    CHECK(one.IsSeen(true) && table.Find(2)->IsSeen(true) && table.Find(3)->IsSeen(true) && !table.Find(4)->IsSeen(true) && table.Find(5)->IsSeen(true));
}

// ---- Damaged copies

/// A cut or altered copy of a file.
std::vector<std::byte> Alter(const std::vector<std::byte>& whole, std::mt19937_64& random) {
    static constexpr uint32_t EXTREMES[] = { 0, 1, 0x7F, 0xFF, 0xFFFF, 0x10000, 0x7FFFFFFF, 0x80000000, 0xFFFFFFFE, 0xFFFFFFFF, 0x00FFFFFF, 0x01000000 };
    std::vector<std::byte> bytes = whole;
    const auto below = [&](size_t limit) { return limit == 0 ? 0 : static_cast<size_t>(random() % limit); };
    // Headers are at the start: half of the changes fall there.
    const auto place = [&](size_t room) {
        const size_t limit = bytes.size() > room ? bytes.size() - room + 1 : 1;
        return random() % 2 == 0 ? below(std::min<size_t>(limit, 512)) : below(limit);
    };
    const unsigned changes = 1 + static_cast<unsigned>(random() % 3);
    for (unsigned change = 0; change < changes && !bytes.empty(); ++change) {
        switch (random() % 5) {
            case 0: // cut
                bytes.resize(random() % 4 == 0 ? below(std::min<size_t>(bytes.size(), 256)) : below(bytes.size()));
                break;
            case 1: // some bytes changed
                for (unsigned i = 0, count = 1 + static_cast<unsigned>(random() % 8); i < count; ++i) {
                    bytes[place(1)] = static_cast<std::byte>(random() & 0xFF);
                }
                break;
            case 2:   // a number at a place of four bytes
            case 3: { // (twice as often: counts, sizes and offsets are what a reader follows)
                if (bytes.size() >= 8) {
                    const size_t at = place(8) & ~static_cast<size_t>(3);
                    const uint32_t value = random() % 4 == 0 ? static_cast<uint32_t>(random()) : EXTREMES[random() % std::size(EXTREMES)];
                    std::memcpy(bytes.data() + at, &value, sizeof(value));
                }
                break;
            }
            default: { // a part taken out
                const size_t at = place(1);
                const size_t size = std::min(bytes.size() - at, 1 + below(64));
                bytes.erase(bytes.begin() + static_cast<ptrdiff_t>(at), bytes.begin() + static_cast<ptrdiff_t>(at + size));
                break;
            }
        }
    }
    return bytes;
}

double PeakMemoryMb() {
    PROCESS_MEMORY_COUNTERS memory{};
    memory.cb = sizeof(memory);
    GetProcessMemoryInfo(GetCurrentProcess(), &memory, sizeof(memory));
    return static_cast<double>(memory.PeakWorkingSetSize) / 1048576.0;
}

struct Tally {
    std::atomic<uint64_t> runs{ 0 }, loaded{ 0 }, refusedFiles{ 0 }, sink{ 0 };
};

/// One table read from copies of its files, of which one or two are damaged; what is read is then walked.
template <class Row>
void RunDamaged(const std::vector<File>& whole, std::mt19937_64& random, Tally& tally) {
    std::vector<File> sources = whole;
    if (sources.empty()) {
        return;
    }
    for (unsigned damaged = 0, count = 1 + static_cast<unsigned>(random() % 2); damaged < count; ++damaged) {
        File& source = sources[random() % sources.size()];
        source.bytes = Alter(source.bytes, random);
    }
    if (random() % 8 == 0) {
        std::swap(sources.front(), sources.back());
    }
    std::vector<ReadReport> refused;
    TableReport::Totals totals;
    tally.runs += 1;
    RowTable<Row> table;
    tally.loaded += TableReport::AnyRead(TableReport::Fill(table, std::move(sources), refused));
    tally.sink += TableReport::Walk(table, &totals) + totals.wrongRows;
    tally.refusedFiles += refused.size();
}

void Usage() {
    std::puts(
        "FormatCheck tables <folder> [--locale <four letters>] [--seconds <n>] [--seed <n>] [--threads <n>]\n"
        "    reads from the folder the tables the client holds as rows of its own types: for each one the 3.3.5 file\n"
        "    (<Table>.dbc), the newer file of the language (<locale>\\<Table>.db2) and the newer file (<Table>.db2), as\n"
        "    the client joins them. Prints what each table is made of, then checks the joins on tables made in code,\n"
        "    then reads damaged copies of the files for that many seconds (default 0). Ends with 1 when a file of the\n"
        "    folder was refused or a check failed.");
}

} // namespace

int CommandTables(const std::vector<std::string>& arguments) {
    if (arguments.empty() || arguments[0] == "--help") {
        Usage();
        return arguments.empty() ? 2 : 0;
    }
    const std::filesystem::path folder = arguments[0];
    std::string locale;
    unsigned seconds = 0, threads = std::max(1u, std::thread::hardware_concurrency());
    uint64_t seed = 20261224;
    for (size_t i = 1; i < arguments.size(); ++i) {
        const bool more = i + 1 < arguments.size();
        if (arguments[i] == "--locale" && more) {
            locale = arguments[++i];
        } else if (arguments[i] == "--seconds" && more) {
            seconds = static_cast<unsigned>(std::atoi(arguments[++i].c_str()));
        } else if (arguments[i] == "--seed" && more) {
            seed = std::strtoull(arguments[++i].c_str(), nullptr, 10);
        } else if (arguments[i] == "--threads" && more) {
            threads = std::max(1, std::atoi(arguments[++i].c_str()));
        } else {
            Usage();
            return 2;
        }
    }

    // What the folder gives.
    std::printf("tables of %s, language %s\n", folder.string().c_str(), locale.empty() ? "none" : locale.c_str());
    TableReport::Totals totals;
    EachTable([&]<class Row>() {
        std::vector<ReadReport> refused;
        RowTable<Row> table;
        const std::vector<TableReport::FileCount> files = TableReport::Fill(table, Sources<Row>(folder, locale), refused);
        TableReport::Print(table, files, refused, totals);
    });
    TableReport::PrintTotals(totals);

    // A table with a file for the language: the names a player reads.
    {
        RowTable<ClassNameRow> table;
        std::vector<ReadReport> refused;
        const std::vector<TableReport::FileCount> files = TableReport::Fill(table, Sources<ClassNameRow>(folder, locale), refused);
        if (TableReport::AnyRead(files)) {
            TableReport::Totals names;
            TableReport::Print(table, files, refused, names);
            std::printf("    read as:");
            for (const ClassNameRow& row : table.Rows()) {
                std::printf(" %u \"%s\"", row.id, row.name);
            }
            std::printf("\n");
            totals.refused += names.refused;
            totals.badTexts += names.badTexts;
            totals.wrongRows += names.wrongRows;
        } else {
            std::printf("ChrClasses: %s\n", files.empty() ? "no file" : "refused");
            for (const ReadReport& report : refused) {
                std::printf("    REFUSED %s\n", report.Text().c_str());
            }
            totals.refused += static_cast<unsigned>(refused.size());
        }
    }

    std::printf("joins on tables made in code\n");
    TestJoins();
    TestTwoFiles();
    TestPlacedObjects();
    TestTamedPets();
    std::printf("    %d checks failed\n", s_failed);

    if (seconds != 0) {
        Tally tally;
        std::atomic<bool> stop{ false };
        std::vector<std::thread> workers;
        // The files once, for all threads; the tables made in code as well, small, so that a change falls on a count.
        const std::vector<File> builtSkyboxes = { { "stock", MakeStock(3, { { 1, "sky\\one.m2", 0 }, { 5, "two", 2 }, { 3, "", 1 } }) }, { "modern", MakeSkyboxes({ { 5, "label", 7, 77 }, { 9, "nine", 0, 99 } }) } };
        const std::vector<File> builtLights = { { "stock", MakeStock(15, { { 1, 0, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f, 12, 13, 0, 0, 0, 0, 0, 0 }, { 2, 1, 36.0f, 72.0f, 108.0f, 360.0f, 720.0f, 14, 0, 0, 0, 0, 0, 0, 0 } }) },
                                                       { "modern", MakeLights({ { 100, 1 }, { 101, 2863 }, { 2, 2863 }, { 102, 2863 } }) } };
        for (unsigned thread = 0; thread < threads; ++thread) {
            workers.emplace_back([&, thread] {
                std::mt19937_64 random(seed + thread * 7919);
                while (!stop.load(std::memory_order_relaxed)) {
                    EachTable([&]<class Row>() { RunDamaged<Row>(Sources<Row>(folder, locale), random, tally); });
                    RunDamaged<ClassNameRow>(Sources<ClassNameRow>(folder, locale), random, tally);
                    for (unsigned i = 0; i < 64; ++i) {
                        RunDamaged<LightSkyboxRow>(builtSkyboxes, random, tally);
                        RunDamaged<LightRow>(builtLights, random, tally);
                    }
                }
            });
        }
        const auto end = std::chrono::steady_clock::now() + std::chrono::seconds(seconds);
        while (std::chrono::steady_clock::now() < end) {
            std::this_thread::sleep_for(std::chrono::milliseconds(100));
        }
        stop = true;
        for (std::thread& worker : workers) {
            worker.join();
        }
        std::printf("damaged copies: %u threads, %u seconds, seed %llu: %llu loads without a fault, %llu gave a table, %llu files refused; most memory in use %.0f MB (check %llu)\n", threads, seconds,
                    static_cast<unsigned long long>(seed), static_cast<unsigned long long>(tally.runs.load()), static_cast<unsigned long long>(tally.loaded.load()),
                    static_cast<unsigned long long>(tally.refusedFiles.load()), PeakMemoryMb(), static_cast<unsigned long long>(tally.sink.load() & 0xFFFF));
    }
    return totals.refused != 0 || totals.wrongRows != 0 || totals.badTexts != 0 || s_failed != 0 ? 1 : 0;
}
