#include "game/extensions/AskedSpells.h"
#include <chrono>
#include <deque>
#include <mutex>
#include <unordered_set>
#include <utility>
#include <vector>
#include "game/data/Tables.h"
#include "game/data/records/SpellRec.h"
#include "game/extensions/Common.h"
#include "game/extensions/GivenSpells.h"
#include "game/spells/ArrivedSpells.h"

namespace {

/// One question to the extension. It may ask for other spells before it answers.
struct Question {
    int32_t id;
    int (*ask)(int32_t id);
    bool isForSpell; ///< and not only whether there is one
    int answer = 0;
    const SpellRec* row = nullptr;
    Question* before = nullptr; ///< the one it was asked in
};

// The main thread's.
int (*s_exists)(int32_t id);
int (*s_give)(int32_t id);
bool s_hasBegun;
Question* s_question;
std::unordered_set<int32_t> s_none;
std::unordered_set<int32_t> s_later;  ///< answered "later" since the last frame began
std::deque<int32_t> s_waiting;        ///< to ask for at the start of a frame, those of the longest wait first, each once
std::unordered_set<int32_t> s_isWaiting;

/// The numbers met where the extension cannot be asked. Behind the lock, taken for a number that no spell here has.
std::mutex s_metLock;
std::unordered_set<int32_t> s_met;

/// How long the extension may be asked for spells at the start of one frame. The others wait for the next one.
constexpr std::chrono::microseconds MOST_IN_A_FRAME(2000);

bool IsNumber(int32_t id) {
    return id >= 1 && id <= static_cast<int32_t>(EXT_SPELL_ID_MOST);
}

bool IsAsked(int32_t id) {
    for (const Question* question = s_question; question; question = question->before) {
        if (question->id == id) {
            return true;
        }
    }

    return false;
}

void Ask(Question& question) {
    question.before = std::exchange(s_question, &question);
    ExtensionTables::RunFunction("rows", "set_spell_giver", [](void* user) {
        auto* const asked = static_cast<Question*>(user);
        asked->answer = asked->ask(asked->id);
    }, &question);
    s_question = question.before;
}

/// For a number the table does not have.
const SpellRec* Give(int32_t id) {
    if (!IsNumber(id)) {
        return nullptr;
    }

    if (!ExtensionTables::OnMainThread()) {
        const std::lock_guard lock(s_metLock);
        s_met.insert(id);
        return nullptr;
    }

    if (!s_give || s_none.contains(id) || s_later.contains(id) || IsAsked(id)) {
        return nullptr;
    }

    Question question = { .id = id, .ask = s_give, .isForSpell = true };
    Ask(question);

    if (!question.row) {
        (question.answer == EXT_SPELL_LATER ? s_later : s_none).insert(id);
    }

    return question.row;
}

void UpdateAsk() {
    g_table<SpellRec>.AskFor(s_hasBegun && s_give ? Give : nullptr);
}

} // namespace

void AskedSpells::SetGiver(int (*exists)(int32_t id), int (*give)(int32_t id)) {
    s_exists = give ? exists : nullptr;
    s_give = give;
    s_none.clear();
    UpdateAsk();

    if (!give) {
        s_later.clear();
        s_waiting.clear();
        s_isWaiting.clear();
    }
}

void AskedSpells::Begin() {
    s_hasBegun = true;
    UpdateAsk();
}

bool AskedSpells::HasBegun() {
    return s_hasBegun;
}

void AskedSpells::BeginFrame() {
    if (!s_give || !s_hasBegun) {
        return;
    }

    std::unordered_set<int32_t> met;

    {
        const std::lock_guard lock(s_metLock);
        met.swap(s_met);
    }

    // What the main thread shows never missed these.
    std::erase_if(met, [](int32_t id) { return g_table<SpellRec>.FindHere(id) != nullptr; });
    met.merge(s_later);
    s_later.clear();

    for (const int32_t id : met) {
        if (s_isWaiting.insert(id).second) {
            s_waiting.push_back(id);
        }
    }

    if (s_waiting.empty()) {
        return;
    }

    const auto end = std::chrono::steady_clock::now() + MOST_IN_A_FRAME;
    std::vector<int32_t> arrived;

    do {
        const int32_t id = s_waiting.front();
        s_waiting.pop_front();
        s_isWaiting.erase(id);

        if (g_table<SpellRec>.Find(id)) {
            arrived.push_back(id);
        }
    } while (!s_waiting.empty() && std::chrono::steady_clock::now() < end);

    if (!arrived.empty()) {
        ArrivedSpells::Show(arrived);
    }
}

std::string AskedSpells::Take(const ext_spell* spell) {
    if (!s_question || !s_question->isForSpell) {
        return "no spell is asked for";
    }

    if (s_question->row) {
        return "it was given already";
    }

    if (spell->id != s_question->id) {
        return "the spell " + std::to_string(s_question->id) + " is asked for";
    }

    SpellRec row = {};
    std::string reason = GivenSpells::Read(*spell, row);

    if (reason.empty()) {
        s_question->row = &g_table<SpellRec>.Add(row);
    }

    return reason;
}

bool ExtensionTables::IsSpellAwaited(int32_t spell) {
    return s_later.contains(spell) || s_isWaiting.contains(spell);
}

AskedSpells::Answer AskedSpells::Exists(int32_t id) {
    if (g_table<SpellRec>.FindHere(id)) {
        return Answer::Yes;
    }

    if (!s_give || !IsNumber(id) || s_none.contains(id) || IsAsked(id)) {
        return Answer::No;
    }

    if (s_exists) {
        Question question = { .id = id, .ask = s_exists, .isForSpell = false };
        Ask(question);

        if (question.answer == EXT_SPELL_LATER) {
            return Answer::Later;
        }

        if (!question.answer) {
            s_none.insert(id);
        }

        return question.answer ? Answer::Yes : Answer::No;
    }

    if (g_table<SpellRec>.Find(id)) {
        return Answer::Yes;
    }

    return s_later.contains(id) ? Answer::Later : Answer::No;
}
