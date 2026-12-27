#include "engine/console/DeclaredVars.h"

#include <algorithm>
#include <cstring>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>
#include "engine/console/ConsoleVar.h"
#include "engine/console/OldClientFile.h"
#include "engine/console/Types.h"
#include "engine/storm/storm.h"

// See DeclaredVars.h.

bool DeclaredVars::g_any = false;

namespace {

using DeclaredVars::Why;

struct Declaration {
    std::string name;
    std::string value; // the default
    uint32_t scope = 0;
    /// Registered by the client since: only the name is kept, so that it is refused from here on.
    bool isTheClients = false;
    /// Its value comes from a file or was set.
    bool isGiven = false;
    bool isTelling = false;
    bool isSaved = true;
    /// A change still to be told, and the value before it.
    Why why = Why::None;
    std::string before;
    /// What the file of the machine holds under this name, when the setting is not one of the machine.
    std::optional<std::string> unused;
};

/// Settings of the client that it looks up but never registers: only a line in a file, or a script of the interface, makes them.
constexpr const char* ONLY_LOOKED_UP[] = {
    "BlockTrades",
    "displayQuestID",
    "gamma",
    "Sound_DisableStreams",
    "Sound_ListenerBackDist",
    "Sound_ListenerUpDist",
};

/// Never moved: a setting holds the address of its declaration.
std::vector<std::unique_ptr<Declaration>> s_all;
DeclaredVars::ChangedFn s_changed;
DeclaredVars::NoteFn s_note;
bool s_isStarted;
bool s_isReading;
uint32_t s_readScope;
/// The next file read for the scope is that of another account or character, or of a new start of the interface.
bool s_isNextNew[2] = { true, true };

bool IsSame(const char* a, const char* b) {
    return !SStrCmpI(a, b, STORM_MAX_STR);
}

bool& IsNextNew(uint32_t scope) {
    return s_isNextNew[scope == CVAR_ARCHIVE_SCOPE::CVAR_SCOPE_CHARACTER];
}

const char* ValueOf(const CVar& var) {
    return var.m_stringValue.m_str ? var.m_stringValue.m_str : "";
}

bool IsName(const char* name) {
    const auto isAllowed = [](char c) { return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '_' || c == '.'; };
    const std::string_view text = name ? name : "";
    return !text.empty() && text.size() <= DeclaredVars::LONGEST_NAME && std::ranges::all_of(text, isAllowed);
}

bool IsValue(const char* value) {
    return value && strnlen(value, DeclaredVars::LONGEST_VALUE + 1) <= DeclaredVars::LONGEST_VALUE && !strpbrk(value, "\"\r\n");
}

/// Null for a setting that is not declared.
Declaration* Of(const CVar* var) {
    return var && (var->m_flags & CVAR_FLAGS::CVAR_DECLARED) ? static_cast<Declaration*>(var->m_arg) : nullptr;
}

/// Also one that waits for the start, and one the client has taken.
Declaration* Find(const char* name) {
    if (Declaration* const one = Of(CVar::Lookup(name))) {
        return one;
    }

    const auto found = std::ranges::find_if(s_all, [name](const auto& one) { return IsSame(one->name.c_str(), name); });
    return found != s_all.end() ? found->get() : nullptr;
}

void Note(const std::string& text) {
    if (s_note) {
        s_note(text.c_str());
    }
}

/// Whether the name is the client's as far as can be known now. One that no file nor the client has shown yet is not.
bool IsTheClients(const char* name) {
    const CVar* const var = CVar::Lookup(name);
    return (var && (var->m_flags & CVAR_FLAGS::CVAR_CODE_REGISTERED)) || CVar::HasOtherCommand(name) || OldClientFile::IsOwnName(name) || std::ranges::any_of(ONLY_LOOKED_UP, [name](const char* own) { return IsSame(own, name); });
}

void Write(CVar& var, const char* value) {
    var.m_stringValue.Copy(value);
    var.m_intValue = SStrToInt(value);
    var.m_floatValue = SStrToFloat(value);
}

/// A change to be told once all are made.
void Change(Declaration& one, const char* value, Why why) {
    CVar* const var = CVar::Lookup(one.name.c_str());

    if (!var || Of(var) != &one || IsSame(ValueOf(*var), value)) {
        return;
    }

    if (one.why == Why::None) {
        one.before = ValueOf(*var);
    }

    one.why = why;
    Write(*var, value);
}

void Tell(Declaration& one, const char* current, Why why) {
    one.why = Why::None;

    if (!s_changed || one.isTelling) {
        return;
    }

    // Copied: what is told may not leave the client's own text in place.
    const std::string value = current;
    one.isTelling = true;
    s_changed(one.name.c_str(), value.c_str(), why);
    one.isTelling = false;
}

/// By number: a function that is told may declare more. A setting it changes meanwhile is told then, and no more here.
void TellAll() {
    for (size_t i = 0; i < s_all.size(); i++) {
        Declaration& one = *s_all[i];
        const Why why = one.why;
        one.why = Why::None;
        const CVar* const var = why == Why::None ? nullptr : CVar::Lookup(one.name.c_str());

        if (Of(var) == &one && !IsSame(one.before.c_str(), ValueOf(*var))) {
            Tell(one, ValueOf(*var), why);
        }
    }
}

void BackToDefault(uint32_t scope, Why why) {
    for (const auto& one : s_all) {
        if (!one->isTheClients && one->scope == scope) {
            Change(*one, one->value.c_str(), why);
            one->isGiven = false;
        }
    }
}

/// Makes the setting, in place of what a file or a script left under its name.
void Register(Declaration& one) {
    std::optional<std::string> value;

    if (CVar* const found = CVar::Lookup(one.name.c_str())) {
        const uint32_t from = found->m_flags & CVAR_FLAGS::CVAR_FROM_MASK;

        if (from == CVar::FromScope(one.scope)) {
            value = ValueOf(*found);
        } else if (from == CVAR_FLAGS::CVAR_FROM_CONFIG) {
            one.unused = ValueOf(*found);
        }

        CVar::Forget(found);
    }

    CVar* const var = CVar::Register(one.name.c_str(), nullptr, one.scope, one.value.c_str(), nullptr, CATEGORY_DEFAULT, false, &one, false);
    var->m_flags |= CVAR_FLAGS::CVAR_DECLARED;

    if (value && IsValue(value->c_str())) {
        Write(*var, value->c_str());
        one.isGiven = true;
    }
}

void TakeAway(Declaration& one) {
    one.isTheClients = true;
    one.why = Why::None;
    Note("variables: " + one.name + " is a setting of the client, and no longer one of the extension");
}

/// What stands for the value in a line after the name, or nothing when it cannot be read: an open quote, or text after the closing one.
std::optional<std::string> ReadValue(const char* text) {
    constexpr const char* BETWEEN = " ,;\t";
    text += strspn(text, BETWEEN);

    if (*text != '"') {
        const size_t length = strcspn(text, " ,;\t\"");
        const char* const rest = text + length;
        return length && !rest[strspn(rest, BETWEEN)] ? std::optional<std::string>(std::string(text, length)) : std::nullopt;
    }

    const char* const end = strchr(++text, '"');
    return end && !end[1 + strspn(end + 1, BETWEEN)] ? std::optional<std::string>(std::string(text, end)) : std::nullopt;
}

} // namespace

bool DeclaredVars::Declare(const char* name, const char* value, uint32_t scope) {
    if (!IsName(name) || !IsValue(value)) {
        return false;
    }

    if (const Declaration* const known = Find(name)) {
        return !known->isTheClients && known->scope == scope && known->value == value;
    }

    if (IsTheClients(name) || std::ranges::count_if(s_all, [](const auto& one) { return !one->isTheClients; }) >= MOST) {
        return false;
    }

    s_all.push_back(std::make_unique<Declaration>(Declaration { .name = name, .value = value, .scope = scope }));
    g_any = true;

    if (s_isStarted) {
        Register(*s_all.back());
    }

    return true;
}

bool DeclaredVars::Set(const char* name, const char* value) {
    CVar* const var = CVar::Lookup(name);
    const Declaration* const one = Of(var);

    if (!one || one->isTelling || !IsValue(value)) {
        return false;
    }

    var->Set(value, true, false, false, true);
    return true;
}

const char* DeclaredVars::Waiting(const char* name) {
    const Declaration* const one = s_isStarted || !name ? nullptr : Find(name);
    return one ? one->value.c_str() : nullptr;
}

void DeclaredVars::SetChanged(ChangedFn fn) {
    s_changed = fn;
}

void DeclaredVars::SetNote(NoteFn fn) {
    s_note = fn;
}

void DeclaredVars::Start() {
    s_isStarted = true;

    for (const auto& one : s_all) {
        if (IsTheClients(one->name.c_str())) {
            TakeAway(*one);
            continue;
        }

        Register(*one);

        if (one->isGiven) {
            one->before = one->value;
            one->why = Why::Read;
        }
    }

    TellAll();
}

void DeclaredVars::End() {
    s_all.clear();
    g_any = false;
    s_isStarted = false;
    std::ranges::fill(s_isNextNew, true);
}

void DeclaredVars::BeginRead(uint32_t scope) {
    s_isReading = s_isStarted;
    s_readScope = scope;

    // A second file for the same one leaves what was set since: its lines go over the values, as for the settings of the client.
    if (s_isStarted && scope != CVAR_ARCHIVE_SCOPE::CVAR_SCOPE_CONFIG && IsNextNew(scope)) {
        IsNextNew(scope) = false;
        BackToDefault(scope, Why::Read);
    }
}

void DeclaredVars::EndRead() {
    if (s_isReading) {
        s_isReading = false;
        TellAll();
    }
}

bool DeclaredVars::ReadLine(const char* line) {
    if (!s_isReading) {
        return false;
    }

    // As the console reads it.
    const char* at = line + strlen("SET ");
    char name[LONGEST_NAME + 2];
    SStrTokenize(&at, name, sizeof(name), " ,;\t\"\r\n", nullptr);
    // The console would take a longer name for the one it begins with.
    const bool isLonger = strlen(name) > LONGEST_NAME;
    name[LONGEST_NAME] = '\0';
    Declaration* const one = Of(CVar::Lookup(name));

    if (!one) {
        return false;
    }

    const std::optional<std::string> value = ReadValue(at);

    if (!isLonger && one->scope == s_readScope && value && IsValue(value->c_str())) {
        Change(*one, value->c_str(), Why::Read);
        one->isGiven = true;
        CVar::m_needsSave |= one->scope == CVAR_ARCHIVE_SCOPE::CVAR_SCOPE_CONFIG;
    }

    return true;
}

void DeclaredVars::ScopeEnded(uint32_t scope) {
    // The character goes when the interface does, and the next one reads both files again.
    IsNextNew(CVAR_ARCHIVE_SCOPE::CVAR_SCOPE_ACCOUNT) = true;
    IsNextNew(scope) = true;
    BackToDefault(scope, Why::Ended);
    TellAll();
}

bool DeclaredVars::Accepts(const CVar& var, const char* value) {
    Declaration* const one = Of(&var);

    if (one->isTelling || !IsValue(value)) {
        return false;
    }

    one->isGiven = true;
    return true;
}

void DeclaredVars::Changed(const CVar& var) {
    Tell(*Of(&var), ValueOf(var), Why::Set);
}

CVar* DeclaredVars::GiveToClient(CVar* var) {
    Declaration& one = *Of(var);
    std::optional<std::string> value = std::exchange(one.unused, std::nullopt);

    if (one.scope == CVAR_ARCHIVE_SCOPE::CVAR_SCOPE_CONFIG && one.isGiven) {
        value = ValueOf(*var);
    }

    CVar::Forget(var);
    TakeAway(one);
    return value ? CVar::Register(one.name.c_str(), "", CVAR_FLAGS::CVAR_NONE, value->c_str(), nullptr, CATEGORY_DEFAULT, true, nullptr, false) : nullptr;
}

bool DeclaredVars::GivesCommand(const char* name) {
    return g_any && Of(CVar::Lookup(name));
}

void DeclaredVars::BeginSave(uint32_t scope) {
    size_t bytes = 0;
    size_t left = 0;

    for (const auto& one : s_all) {
        const CVar* const var = CVar::Lookup(one->name.c_str());

        // Of the declared ones only those that differ from their default have a line.
        if (one->scope != scope || Of(var) != one.get() || IsSame(ValueOf(*var), one->value.c_str())) {
            one->isSaved = true;
            continue;
        }

        bytes += one->name.size() + strlen(ValueOf(*var)) + strlen("SET  \"\"\n");
        one->isSaved = scope == CVAR_ARCHIVE_SCOPE::CVAR_SCOPE_CONFIG || bytes <= MOST_SAVED;
        left += !one->isSaved;
    }

    if (left) {
        Note("variables: " + std::to_string(left) + " settings of the " + (scope == CVAR_ARCHIVE_SCOPE::CVAR_SCOPE_ACCOUNT ? "account" : "character") + " are not saved: those declared before them take the " + std::to_string(MOST_SAVED) + " bytes there are");
    }
}

bool DeclaredVars::IsSaved(const CVar& var) {
    return Of(&var)->isSaved;
}

bool DeclaredVars::WriteUnusedLines(int32_t (*callback)(const char* name, const char* value, void* arg), void* arg) {
    return std::ranges::all_of(s_all, [&](const auto& one) { return !one->unused || callback(OldClientFile::NameOf(one->name.c_str()), one->unused->c_str(), arg); });
}
