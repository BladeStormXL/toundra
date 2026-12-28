#include "game/extensions/Common.h"
#include "engine/base/CDataStore.h"
#include "engine/math/CImVector.h"
#include "game/data/cache/VolatileItems.h"
#include "game/ui/tooltips/Tooltip.h"

// The table "items": what the server says of an item past what the client reads, the items the client keeps for as long as
// it runs only, and a line under the name of an item.

namespace ExtensionTables {
    // ---- The answers

    int (*g_itemAnswer)(uint32_t id, uint32_t what, uint32_t flags, const uint8_t* tail, uint32_t size);

    struct ItemAnswer {
        uint32_t id;
        uint32_t what;
        uint32_t flags;
        const uint8_t* tail;
        uint32_t size;
        bool isVolatile;
    };

    static void AnswerBody(void* user) {
        ItemAnswer* answer = static_cast<ItemAnswer*>(user);
        answer->isVolatile = g_itemAnswer(answer->id, answer->what, answer->flags, answer->tail, answer->size) != 0;
    }

    static bool TellAnswer(ItemAnswer answer) {
        if (OnMainThread()) {
            RunFunction("items", "set_answer", AnswerBody, &answer);
        }

        return answer.isVolatile;
    }

    bool ItemAnsweredWork(int32_t itemId, uint32_t flags, CDataStore* tail) {
        ItemAnswer answer = { static_cast<uint32_t>(itemId), EXT_ITEM_ANSWERED, flags, nullptr, tail ? tail->remaining() : 0, false };

        if (answer.size) {
            void* bytes = nullptr;
            tail->GetDataInSitu(bytes, answer.size);
            answer.tail = static_cast<const uint8_t*>(bytes);
        }

        return TellAnswer(answer);
    }

    void ItemRefusedWork(int32_t itemId) {
        TellAnswer({ static_cast<uint32_t>(itemId), EXT_ITEM_REFUSED, 0, nullptr, 0, false });
    }

    static int ApiSetAnswer(int (*fn)(uint32_t id, uint32_t what, uint32_t flags, const uint8_t* tail, uint32_t size)) {
        if (!OnMainThread()) {
            return 0;
        }

        g_itemAnswer = fn;
        return 1;
    }

    static int ApiSetVolatile(uint32_t first, uint32_t last) {
        if (!OnMainThread() || first > last) {
            return 0;
        }

        VolatileItems::SetRange(first, last);
        return 1;
    }

    // ---- The line under the name

    int (*g_itemNameLine)(uint32_t id, char* text, uint32_t size, uint32_t* argb);

    struct NameLine {
        uint32_t id;
        char text[EXT_ITEM_NAME_LINE_SIZE];
        uint32_t argb;
        bool isThere;
    };

    static void NameLineBody(void* user) {
        NameLine* line = static_cast<NameLine*>(user);
        line->isThere = g_itemNameLine(line->id, line->text, sizeof(line->text), &line->argb) != 0;
    }

    static CImVector ColorOf(uint32_t argb) {
        return CImVector(static_cast<uint8_t>(argb), static_cast<uint8_t>(argb >> 8), static_cast<uint8_t>(argb >> 16), static_cast<uint8_t>(argb >> 24));
    }

    void ItemNameLineWork(CGTooltip* tooltip, int32_t itemId) {
        if (!OnMainThread()) {
            return;
        }

        NameLine line = { static_cast<uint32_t>(itemId), {}, 0xFFFFFFFF, false };

        {
            // The tooltip is half written: a script, or a change of a widget, could write it again from its start.
            const RefusingMainThread refusing;
            RunFunction("items", "set_name_line", NameLineBody, &line);
        }

        line.text[sizeof(line.text) - 1] = '\0';

        if (line.isThere && line.text[0]) {
            const CImVector color = ColorOf(line.argb);
            tooltip->AddLine(line.text, nullptr, color, color, 0);
        }
    }

    static int ApiSetNameLine(int (*fn)(uint32_t id, char* text, uint32_t size, uint32_t* argb)) {
        if (!OnMainThread()) {
            return 0;
        }

        g_itemNameLine = fn;
        return 1;
    }

    void ItemsForget() {
        StopServing();
        g_itemAnswer = nullptr;
        g_itemNameLine = nullptr;
        // The records already kept off the disk stay so.
        VolatileItems::SetRange(0, 0);
    }

    const ext_items_api g_items = {
        sizeof(ext_items_api),
        EXT_ITEMS_VERSION,
        ApiSetAnswer,
        ApiSetVolatile,
        ApiSetNameLine,
    };
}
