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
std::vector<bool> s_none; ///< a bit for each number while there is an extension to ask: a server may name them all
std::unordered_set<int32_t> s_later;  ///< answered "later" since the last frame began
std::deque<int32_t> s_waiting;        ///< to ask for at the start of a frame, those of the longest wait first, each once
std::unordered_set<int32_t> s_isWaiting;
std::vector<int32_t> s_refused; ///< waited for in vain, and what shows them does not know it yet

/// The numbers met where the extension cannot be asked. Behind the lock, taken for a number that no spell here has.
std::mutex s_metLock;
std::unordered_set<int32_t> s_met;

/// How many numbers may wait for an answer, and how many other threads may meet in a frame. One more is asked for when it is
/// next needed.
constexpr size_t MOST_WAITING = 16384;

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

void Wait(int32_t id) {
    if (s_isWaiting.size() < MOST_WAITING && s_isWaiting.insert(id).second) {
        s_waiting.push_back(id);
    }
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

        if (s_met.size() < MOST_WAITING) {
            s_met.insert(id);
        }

        return nullptr;
    }

    if (!s_give || s_none[id] || s_later.contains(id) || IsAsked(id)) {
        return nullptr;
    }

    Question question = { .id = id, .ask = s_give, .isForSpell = true };
    Ask(question);

    // The answer of one that took itself away meanwhile, or gave its place to another, is not kept.
    if (question.row || question.ask != s_give) {
        return question.row;
    }

    if (question.answer != EXT_SPELL_LATER) {
        s_none[id] = true;
    } else if (s_later.size() + s_isWaiting.size() < MOST_WAITING) {
        s_later.insert(id);
    }

    return nullptr;
}

void UpdateAsk() {
    g_table<SpellRec>.AskFor(s_hasBegun && s_give ? Give : nullptr);
}

/// Asks for those that wait, as many as a frame has time for.
void AskAgain() {
    for (const int32_t id : std::exchange(s_later, {})) {
        Wait(id);
    }

    std::unordered_set<int32_t> met;

    {
        const std::lock_guard lock(s_metLock);
        met.swap(s_met);
    }

    for (const int32_t id : met) {
        // What the main thread shows never missed one that is here.
        if (!g_table<SpellRec>.FindHere(id)) {
            Wait(id);
        }
    }

    const auto end = std::chrono::steady_clock::now() + MOST_IN_A_FRAME;
    std::vector<int32_t> arrived;

    while (!s_waiting.empty() && std::chrono::steady_clock::now() < end) {
        const int32_t id = s_waiting.front();
        s_waiting.pop_front();
        s_isWaiting.erase(id);

        if (g_table<SpellRec>.Find(id)) {
            arrived.push_back(id);
        } else if (!s_later.contains(id)) {
            s_refused.push_back(id);
        }
    }

    if (!arrived.empty()) {
        ArrivedSpells::Show(arrived);
    }
}

} // namespace

void AskedSpells::SetGiver(int (*exists)(int32_t id), int (*give)(int32_t id)) {
    s_exists = give ? exists : nullptr;
    s_give = give;
    s_none = std::vector<bool>(give ? EXT_SPELL_ID_MOST + 1 : 0);
    UpdateAsk();

    if (!give) {
        s_refused.insert(s_refused.end(), s_later.begin(), s_later.end());
        s_refused.insert(s_refused.end(), s_waiting.begin(), s_waiting.end());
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
    if (!s_hasBegun) {
        return;
    }

    if (s_give) {
        AskAgain();
    }

    if (!s_refused.empty()) {
        ArrivedSpells::Forget(std::exchange(s_refused, {}));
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

    if (!s_give || !IsNumber(id) || s_none[id] || IsAsked(id)) {
        return Answer::No;
    }

    if (s_exists) {
        Question question = { .id = id, .ask = s_exists, .isForSpell = false };
        Ask(question);

        if (question.answer == EXT_SPELL_LATER) {
            return Answer::Later;
        }

        if (!question.answer && question.ask == s_exists) {
            s_none[id] = true;
        }

        return question.answer ? Answer::Yes : Answer::No;
    }

    if (g_table<SpellRec>.Find(id)) {
        return Answer::Yes;
    }

    return s_later.contains(id) ? Answer::Later : Answer::No;
}
