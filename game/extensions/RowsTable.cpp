#include "game/extensions/Common.h"
#include <cstring>
#include <functional>
#include "engine/storm/storm.h"
#include "game/data/NewerTables.h"
#include "game/data/Tables.h"
#include "game/data/dbc/StockTables.h"
#include "game/data/records/SpellRec.h"
#include "game/ecs/Ecs.h"
#include "game/extensions/AskedSpells.h"
#include "game/extensions/GivenSpells.h"

// The table "rows": the 3.3.5 tables the client holds, read by the number of a column in the file. Nothing here writes to
// a row, and nothing is read from a file. And what an extension says of what the client reads, before and after it does.

namespace ExtensionTables {
    static_assert(EXT_ROWS_NONE == Formats::IdIndex::NONE);

    // The DLL holds the address of a mark for a table: any other address is no table, and none is read through.
    static const char s_marks[StockTables::MOST] = {};

    static std::span<const StockTable> Tables() {
        return Serving() ? StockTables::Held() : std::span<const StockTable>();
    }

    static const StockTable* Known(const void* table) {
        const std::span<const StockTable> tables = Tables();
        const char* mark = static_cast<const char*>(table);
        const std::less<const char*> isBefore;

        if (isBefore(mark, s_marks) || !isBefore(mark, s_marks + tables.size())) {
            return nullptr;
        }

        return &tables[static_cast<size_t>(mark - s_marks)];
    }

    // The value a row keeps at an offset of its record.
    template <class Value>
    static Value Kept(const StockTable& table, uint32_t place, uint32_t offset) {
        Value value;
        memcpy(&value, table.records.data() + static_cast<size_t>(place) * table.recordSize + offset, sizeof(value));
        return value;
    }

    static const Formats::StockPlace* ColumnOf(const StockTable* table, uint32_t place, uint32_t column) {
        return table && place < table->rows && column < table->columns.size() ? &table->columns[column] : nullptr;
    }

    static const void* ApiFind(const char* name, ext_rows_table* out) {
        if (!name || (out && out->struct_size < sizeof(ext_rows_table))) {
            return nullptr;
        }

        const std::span<const StockTable> tables = Tables();

        for (size_t i = 0; i < tables.size(); i++) {
            const StockTable& table = tables[i];

            if (strlen(name) != table.name.size() || SStrCmpI(name, table.name.data(), table.name.size())) {
                continue;
            }

            if (out) {
                out->rows = table.rows;
                out->columns = static_cast<uint32_t>(table.columns.size());
                out->least_id = table.leastId;
                out->most_id = table.mostId;
                out->newer = table.newer;
            }

            return &s_marks[i];
        }

        return nullptr;
    }

    static uint32_t ApiPlace(const void* handle, int32_t id) {
        const StockTable* table = Known(handle);
        return table ? table->index->Find(static_cast<uint32_t>(id)) : EXT_ROWS_NONE;
    }

    static int ApiId(const void* handle, uint32_t place, int32_t* out) {
        const StockTable* table = Known(handle);

        if (!table || !out || place >= table->rows) {
            return 0;
        }

        *out = Kept<int32_t>(*table, place, table->idOffset);
        return 1;
    }

    static int ApiNumber(const void* handle, uint32_t place, uint32_t column, uint32_t* out) {
        const StockTable* table = Known(handle);
        const Formats::StockPlace* at = ColumnOf(table, place, column);

        if (!at || !out || at->kind == Formats::StockPlace::Kind::Text) {
            return 0;
        }

        *out = at->kind == Formats::StockPlace::Kind::Byte ? Kept<uint8_t>(*table, place, at->offset) : Kept<uint32_t>(*table, place, at->offset);
        return 1;
    }

    static const char* ApiText(const void* handle, uint32_t place, uint32_t column) {
        const StockTable* table = Known(handle);
        const Formats::StockPlace* at = ColumnOf(table, place, column);
        return at && at->kind == Formats::StockPlace::Kind::Text ? Kept<const char*>(*table, place, at->offset) : nullptr;
    }

    // ---- What the client reads

    static void (*s_giver)();
    static bool s_isGiving;

    static int ApiUseNewer(const char* name, int use) {
        return OnMainThread() && name && NewerTables::Use(name, use != 0);
    }

    static int ApiSetGiver(void (*fn)()) {
        if (!OnMainThread() || Tables::HasBegun()) {
            return 0;
        }

        s_giver = fn;
        return 1;
    }

    static uint32_t ApiGiveSpells(const ext_spell* spells, uint32_t count) {
        return OnMainThread() && s_isGiving && spells && count ? GivenSpells::Take(spells, count) : 0;
    }

    static int ApiSetSpellGiver(int (*exists)(int32_t id), int (*give)(int32_t id)) {
        if (!OnMainThread()) {
            return 0;
        }

        AskedSpells::SetGiver(exists, give);
        return 1;
    }

    static int ApiGiveSpell(const ext_spell* spell, char* reason, uint32_t size) {
        const auto answer = [&](const std::string& why) {
            if (reason && size) {
                SStrCopy(reason, why.c_str(), size);
            }

            return why.empty();
        };

        if (!OnMainThread()) {
            return answer("this is not the main thread, or the client closes");
        }

        if (!spell) {
            return answer("it is null");
        }

        const std::string why = s_isGiving ? GivenSpells::TakeOne(*spell) : AskedSpells::Take(spell);

        if (!why.empty()) {
            Ecs::ExtensionHostLog(EXT_LOG_ERROR, ("rows: spell " + std::to_string(spell->id) + " is refused: " + why).c_str());
        }

        return answer(why);
    }

    static const ext_spell* ApiSpell(int32_t id) {
        const SpellRec* const spell = OnMainThread() && AskedSpells::HasBegun() ? g_table<SpellRec>.Find(id) : nullptr;
        return spell ? GivenSpells::Describe(*spell) : nullptr;
    }

    static int ApiSpellExists(int32_t id) {
        return OnMainThread() && AskedSpells::HasBegun() ? static_cast<int>(AskedSpells::Exists(id)) : 0;
    }

    void GiveSpells() {
        if (s_giver && OnMainThread()) {
            s_isGiving = true;
            RunFunction("rows", "set_giver", [](void*) { s_giver(); }, nullptr);
            s_isGiving = false;
            s_giver = nullptr;
            GivenSpells::Place();
        }

        AskedSpells::Begin();
    }

    // A call of another thread that is still running reads rows that stay until the program ends.
    void RowsForget() {
        s_giver = nullptr;
        AskedSpells::SetGiver(nullptr, nullptr);
        NewerTables::UseEvery();
        StopServing();
    }

    const ext_rows_api g_rows = {
        sizeof(ext_rows_api),
        EXT_ROWS_VERSION,
        ApiFind,
        ApiPlace,
        ApiId,
        ApiNumber,
        ApiText,
        ApiUseNewer,
        ApiSetGiver,
        ApiGiveSpells,
        ApiSetSpellGiver,
        ApiGiveSpell,
        ApiSpell,
        ApiSpellExists,
    };
}
