#include "game/extensions/Common.h"
#include <algorithm>
#include <cstring>
#include <functional>
#include <vector>
#include "game/data/NewerTables.h"
#include "game/data/dbc/StockTables.h"

// The table "tables": the newer tables the client can use, who gives their rows, and where the client holds them.

namespace ExtensionTables {
    namespace {
        /// The list as the DLL sees it. Never destroyed: the DLL may keep what it was told of.
        struct List {
            std::vector<ext_wanted_table> tables;
            std::vector<std::vector<ext_table_field>> fields;
        };

        uint32_t KindOf(Formats::ColumnKind kind) {
            switch (kind) {
                case Formats::ColumnKind::U32: return EXT_FIELD_NUMBER;
                case Formats::ColumnKind::I32: return EXT_FIELD_SIGNED;
                case Formats::ColumnKind::F32: return EXT_FIELD_FLOAT;
                case Formats::ColumnKind::Text: return EXT_FIELD_TEXT;
            }

            return 0;
        }

        List* MakeList() {
            List* const list = new List();

            for (const NewerTables::Wanted& wanted : NewerTables::All()) {
                std::vector<ext_table_field>& fields = list->fields.emplace_back();

                for (const Formats::RowColumn& column : wanted.columns) {
                    fields.push_back({ column.name, static_cast<uint32_t>(column.offset), column.elements, KindOf(column.kind), static_cast<uint32_t>(column.ElementSize()) });
                }

                list->tables.push_back({
                    .struct_size = sizeof(ext_wanted_table),
                    .row_size = static_cast<uint32_t>(wanted.rowSize),
                    .name = wanted.name,
                    .stands_for = wanted.standsFor,
                    .needs = wanted.needs,
                    .fields = fields.data(),
                    .field_count = static_cast<uint32_t>(fields.size()),
                    .place = static_cast<uint32_t>(list->tables.size()),
                });
            }

            return list;
        }

        const std::vector<ext_wanted_table>& AllWanted() {
            static const List& s_list = *MakeList();
            return s_list.tables;
        }

        /// The functions of the DLL, for the client.
        class HostGiver final : public NewerTables::Giver {
            public:
            void Set(ext_table_open open, ext_table_fill fill, void* user) {
                this->m_open = open;
                this->m_fill = fill;
                this->m_user = user;
            }

            Answer Open(const NewerTables::Wanted& table, NewerTables::Offer& offer) override {
                ext_table_answer answer = Told(offer);
                const int given = this->m_open(this->m_user, HostTable(table), &answer);
                offer = { answer.rows, static_cast<size_t>(answer.text_size), answer.held, NoteOf(answer) };
                return given == EXT_TABLE_GIVEN ? Answer::Given : given == EXT_TABLE_NONE ? Answer::None : Answer::Refused;
            }

            bool Fill(const NewerTables::Wanted& table, NewerTables::Offer& offer, std::span<std::byte> rows, std::span<char> texts) override {
                ext_table_answer answer = Told(offer);
                const bool isFilled = this->m_fill(this->m_user, HostTable(table), &answer, rows.empty() ? nullptr : rows.data(), texts.empty() ? nullptr : texts.data()) == EXT_TABLE_GIVEN;
                offer.note = NoteOf(answer);
                return isFilled;
            }

            bool IsSet() const { return this->m_open != nullptr; }

            private:
            ext_table_open m_open = nullptr;
            ext_table_fill m_fill = nullptr;
            void* m_user = nullptr;

            static const ext_wanted_table* HostTable(const NewerTables::Wanted& table) {
                return &AllWanted()[static_cast<size_t>(&table - NewerTables::All().data())];
            }

            static ext_table_answer Told(const NewerTables::Offer& offer) {
                ext_table_answer answer = { .struct_size = sizeof(ext_table_answer), .rows = static_cast<uint32_t>(offer.rows), .text_size = offer.textSize, .held = offer.held, .note = {} };
                offer.note.copy(answer.note, sizeof(answer.note) - 1);
                return answer;
            }

            /// One line, whatever the DLL wrote.
            static std::string NoteOf(const ext_table_answer& answer) {
                std::string note(answer.note, strnlen(answer.note, sizeof(answer.note)));
                std::ranges::replace_if(note, [](char one) { return static_cast<unsigned char>(one) < ' '; }, ' ');
                return note;
            }
        };

        HostGiver s_giver;

        /// The table the DLL means, once the client has read them all.
        const NewerTables::Wanted* Known(const ext_wanted_table* table) {
            const std::vector<ext_wanted_table>& all = AllWanted();
            const std::less<const ext_wanted_table*> isBefore;

            if (!Serving() || StockTables::Held().empty() || isBefore(table, all.data()) || !isBefore(table, all.data() + all.size())) {
                return nullptr;
            }

            return &NewerTables::All()[static_cast<size_t>(table - all.data())];
        }
    }

    static const ext_wanted_table* ApiWanted(uint32_t place) {
        return Serving() && place < AllWanted().size() ? &AllWanted()[place] : nullptr;
    }

    static int ApiSetGiver(ext_table_open open, ext_table_fill fill, void* user) {
        if (!OnMainThread() || !open != !fill || !NewerTables::SetGiver(open ? &s_giver : nullptr)) {
            return 0;
        }

        s_giver.Set(open, fill, user);
        return 1;
    }

    static const void* ApiRows(const ext_wanted_table* table, uint32_t* count) {
        const NewerTables::Wanted* const known = Known(table);
        const std::span<const std::byte> rows = known ? known->rows() : std::span<const std::byte>();

        if (count) {
            *count = known ? static_cast<uint32_t>(rows.size() / known->rowSize) : 0;
        }

        return rows.empty() ? nullptr : rows.data();
    }

    static const void* ApiRow(const ext_wanted_table* table, int32_t id) {
        const NewerTables::Wanted* const known = Known(table);
        return known ? known->find(static_cast<uint32_t>(id)) : nullptr;
    }

    // The client reads its tables in one call, on the main thread, and waits there for its other threads: none is inside the DLL here.
    void TablesForget() {
        if (s_giver.IsSet()) {
            NewerTables::SetGiver(nullptr);
            s_giver.Set(nullptr, nullptr, nullptr);
        }

        StopServing();
    }

    const ext_tables_api g_tables = {
        sizeof(ext_tables_api),
        EXT_TABLES_VERSION,
        ApiWanted,
        ApiSetGiver,
        ApiRows,
        ApiRow,
    };
}
