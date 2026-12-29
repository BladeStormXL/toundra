#include <algorithm>
#include <charconv>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <malloc.h>
#include <optional>
#include <string>
#include <string_view>
#include <system_error>
#include "engine/console/ConsoleVar.h"
#include "engine/core/files/SFile2-Core.h"
#include "engine/console/ChangedVars.h"
#include "engine/console/ConsoleCommand.h"
#include "engine/console/DeclaredVars.h"
#include "engine/console/GraphicsQuality.h"
#include "engine/console/IConsole.h"
#include "engine/console/OldClientFile.h"
#include "engine/platform/System.h"
#include "engine/storm/storm.h"

const char* CVar::s_configFile;

bool CVar::m_needsSave;

bool CVar::m_initialized;

bool CVar::s_archiveCodeRegisteredOnly;

static TSHashTable<CVar, HASHKEY_STRI> s_registeredCVars;

// The scope of the file that is read; that of the machine for a line that is typed.
static uint32_t s_fileScope = CVAR_ARCHIVE_SCOPE::CVAR_SCOPE_CONFIG;

static int32_t TryCreateDirectory(const char* path) {
    int32_t result = 1;

    if (!path || !*path) {
        return 0;
    }

    const char* separator = SStrChr(path + 1, '\\');

    while (separator) {
        if (separator - path >= 260) {
            return 0;
        }

        char directory[260];
        memcpy(directory, path, separator - path);
        directory[separator - path] = '\0';

        if (!OsCreateDirectory(directory, 0)) {
            uint32_t attributes = OsGetFileAttributes(directory);

            if (attributes == 0xFFFFFFFF || !(attributes & OS_FILE_ATTRIBUTE_DIRECTORY)) {
                return 0;
            }
        }

        separator = SStrChr(separator + 1, '\\');
    }

    return result;
}

static int32_t CvarListCommandHandler(const char* command, const char* arguments) {
    for (CVar* var = s_registeredCVars.m_fulllist.Head(); var; var = s_registeredCVars.m_fulllist.Next(var)) {
        char line[256];
        SStrPrintf(line, sizeof(line), "  \"%s\" is \"%s\"", var->m_key.m_str, var->m_stringValue.m_str);

        if (var->m_defaultValue.m_str && SStrCmp(var->m_stringValue.m_str, var->m_defaultValue.m_str, STORM_MAX_STR)) {
            char value[256];
            SStrPrintf(value, sizeof(value), " (default \"%s\")", var->m_defaultValue.m_str);
            SStrPack(line, value, sizeof(line));
        }

        if (var->m_resetValue.m_str && SStrCmp(var->m_stringValue.m_str, var->m_resetValue.m_str, STORM_MAX_STR)) {
            char value[256];
            SStrPrintf(value, sizeof(value), " (reset \"%s\")", var->m_resetValue.m_str);
            SStrPack(line, value, sizeof(line));
        }

        ConsoleWrite(line, DEFAULT_COLOR);
    }

    return 1;
}

static int32_t CvarCommandHandler(const char* command, const char* arguments) {
    CVar* cvar = CVar::Lookup(command);
    STORM_ASSERT(cvar);
    const char* value = arguments;

    while (*value == ' ') {
        value++;
    }

    if (!*value) {
        const char* current = cvar->m_stringValue.m_str;

        if (current) {
            ConsolePrintf("CVar \"%s\" is \"%s\"", command, current);

            if (cvar->m_defaultValue.m_str && SStrCmp(current, cvar->m_defaultValue.m_str, STORM_MAX_STR)) {
                ConsolePrintf("  default value \"%s\"", cvar->m_defaultValue.m_str);
            }

            if (cvar->m_resetValue.m_str && SStrCmp(current, cvar->m_resetValue.m_str, STORM_MAX_STR)) {
                ConsolePrintf("  reset value \"%s\"", cvar->m_resetValue.m_str);
            }

            if (cvar->m_latchedValue.m_str && SStrCmp(current, cvar->m_latchedValue.m_str, STORM_MAX_STR)) {
                ConsolePrintf("  pending value \"%s\"", cvar->m_latchedValue.m_str);
            }

            if (cvar->m_limits) {
                ConsolePrintf("  %sfrom %s to %s", cvar->m_limits->hasZero ? "0, or " : "", GraphicsQuality::Text(cvar->m_limits->least).c_str(), GraphicsQuality::Text(cvar->m_limits->most).c_str());
            }
        }

        return 1;
    }

    if (cvar->m_flags & CVAR_FLAGS::CVAR_CONSOLE_READ_ONLY) {
        ConsolePrintf("%s is read only.", cvar->m_key.m_str);
        return 1;
    }

    cvar->Set(value, true, true, false, true);

    return 1;
}

static int32_t CvarResetCommandHandler(const char* command, const char* arguments) {
    char name[64];
    SStrTokenize(&arguments, name, sizeof(name), " ,;\t\"\r\n", nullptr);

    if (name[0]) {
        CVar* var = CVar::Lookup(name);

        if (var) {
            var->Reset();
        } else {
            ConsoleWriteA("No such cvar \"%s\"\n", ERROR_COLOR, name);
        }

        return 1;
    }

    ConsoleWrite("Resetting all cvars\n", DEFAULT_COLOR);

    for (CVar* var = s_registeredCVars.m_fulllist.Head(); var; var = s_registeredCVars.m_fulllist.Next(var)) {
        var->Reset();
    }

    return 1;
}

static int32_t CvarDefaultCommandHandler(const char* command, const char* arguments) {
    char name[64];
    SStrTokenize(&arguments, name, sizeof(name), " ,;\t\"\r\n", nullptr);

    if (name[0]) {
        CVar* var = CVar::Lookup(name);

        if (var) {
            var->Default();
        } else {
            ConsoleWriteA("No such cvar \"%s\"\n", ERROR_COLOR, name);
        }

        return 1;
    }

    ConsoleWrite("Restoring all cvars\n", DEFAULT_COLOR);

    for (CVar* var = s_registeredCVars.m_fulllist.Head(); var; var = s_registeredCVars.m_fulllist.Next(var)) {
        var->Default();
    }

    return 1;
}

static int32_t SetCommandHandler(const char* command, const char* arguments) {
    char name[64];
    char value[2048];
    SStrTokenize(&arguments, name, sizeof(name), " ,;\t\"\r\n", nullptr);
    SStrTokenize(&arguments, value, sizeof(value), " ,;\t\"\r\n", nullptr);

    CVar* var = CVar::Lookup(name);

    if (var) {
        // The settings of an account or a character come from the server: they hold none of this computer.
        if (s_fileScope != CVAR_ARCHIVE_SCOPE::CVAR_SCOPE_CONFIG && (var->m_flags & CVAR_FLAGS::CVAR_CODE_REGISTERED) && (var->m_flags & CVAR_ARCHIVE_SCOPE::CVAR_SCOPE_MASK) == CVAR_ARCHIVE_SCOPE::CVAR_SCOPE_CONFIG) {
            return 1;
        }

        if (!(var->m_flags & CVAR_FLAGS::CVAR_CODE_REGISTERED)) {
            var->m_flags = (var->m_flags & ~CVAR_FLAGS::CVAR_FROM_MASK) | CVar::FromScope(s_fileScope);
        }

        var->Set(value, true, false, false, true);
    } else {
        CVar::Register(name, "", CVAR_FLAGS::CVAR_NONE, value, nullptr, CATEGORY_DEFAULT, true, nullptr, false);
    }

    return 1;
}

void CVar::ArchiveCodeRegisteredOnly() {
    CVar::s_archiveCodeRegisteredOnly = true;
}

uint32_t CVar::FromScope(uint32_t scope) {
    switch (scope) {
        case CVAR_ARCHIVE_SCOPE::CVAR_SCOPE_ACCOUNT:
            return CVAR_FLAGS::CVAR_FROM_ACCOUNT;
        case CVAR_ARCHIVE_SCOPE::CVAR_SCOPE_CHARACTER:
            return CVAR_FLAGS::CVAR_FROM_CHARACTER;
        default:
            return CVAR_FLAGS::CVAR_FROM_CONFIG;
    }
}

static int32_t ReadLines(HOSFILE file) {
    int32_t result = 1;
    uint32_t size = static_cast<uint32_t>(OsGetFileSize(file));

    if (!size) {
        return 1;
    }

    char* buffer;
    bool onStack;

    if (size >= 0x2000) {
        buffer = static_cast<char*>(SMemAlloc(size + 1, __FILE__, __LINE__, 0));
        onStack = false;
    } else {
        buffer = static_cast<char*>(alloca(size + 1));
        onStack = true;
    }

    uint32_t sizeRead;

    if (OsReadFile(file, buffer, size, &sizeRead)) {
        STORM_ASSERT(sizeRead == size);
        buffer[size] = '\0';
        const char* cur = buffer;

        if (cur && sizeRead >= 3 && static_cast<uint8_t>(cur[0]) == 0xEF && static_cast<uint8_t>(cur[1]) == 0xBB && static_cast<uint8_t>(cur[2]) == 0xBF) {
            cur += 3;
        }

        do {
            char line[2048];
            SStrTokenize(&cur, line, sizeof(line), "\r\n", nullptr);

            if (!SStrCmpI(line, "SET ", 4) && !(DeclaredVars::g_any && DeclaredVars::ReadLine(line))) {
                ConsoleCommandExecute(line, 0);
            }
        } while (cur && *cur);
    } else {
        result = 0;
    }

    if (!onStack) {
        SMemFree(buffer, __FILE__, __LINE__, 0);
    }

    return result;
}

int32_t CVar::Load(HOSFILE file, uint32_t scope) {
    DeclaredVars::BeginRead(scope);
    s_fileScope = scope;
    const ChangedVars::Reading reading;
    const int32_t result = file != HOSFILE_INVALID ? ReadLines(file) : 0;
    s_fileScope = CVAR_ARCHIVE_SCOPE::CVAR_SCOPE_CONFIG;
    DeclaredVars::EndRead();

    return result;
}

int32_t CVar::Load(const char* fileName) {
    HOSFILE file = OsCreateFile(fileName, OS_GENERIC_READ, 0, OS_OPEN_EXISTING, OS_FILE_ATTRIBUTE_NORMAL, OS_FILE_TYPE_ANY);

    if (file == HOSFILE_INVALID) {
        char path[260];
        SStrPrintf(path, sizeof(path), "WTF\\%s", fileName);
        file = OsCreateFile(path, OS_GENERIC_READ, 0, OS_OPEN_EXISTING, OS_FILE_ATTRIBUTE_NORMAL, OS_FILE_TYPE_ANY);

        if (file == HOSFILE_INVALID) {
            return 0;
        }
    }

    int32_t result = CVar::Load(file);
    OsCloseFile(file);

    return result;
}

int32_t CVar::Delete(const char* fileName) {
    const char* path = fileName;
    char buffer[260];

    if (!OsFileExists(fileName)) {
        SStrPrintf(buffer, sizeof(buffer), "WTF\\%s", fileName);

        if (!OsFileExists(buffer)) {
            return 0;
        }

        path = buffer;
    }

    OsDeleteFile(path);

    return 1;
}

int32_t CVar::SaveCvar(const char* name, const char* value, void* arg) {
    // Scripts choose names and values. Such a name would be read as a shorter one and its value.
    if (name[strcspn(name, " ,;\t\"\r\n")]) {
        return 1;
    }

    // Of any length: a line that is cut short would take the next one with it when it is read. One setting is one line: the reader ends a
    // value at the end of its line too.
    const std::string line = std::string("SET ") + name + " \"" + std::string(value, strcspn(value, "\r\n")) + "\"\n";

    uint32_t written = 0;
    OsWriteFile(static_cast<HOSFILE>(arg), line.c_str(), static_cast<uint32_t>(line.size()), &written);

    return written != 0;
}

int32_t CVar::LogCvar(const char* name, const char* value, void* arg) {
    char line[260];
    SStrPrintf(line, sizeof(line), "SET %s \"%s\"\n", name, value);

    CVarLogBuffer* log = static_cast<CVarLogBuffer*>(arg);
    SStrPack(log->m_buffer, line, log->m_size);

    return 1;
}

void CVar::SetReadOnly(bool readOnly) {
    if (readOnly) {
        this->m_flags |= CVAR_FLAGS::CVAR_READ_ONLY;
    } else {
        this->m_flags &= ~CVAR_FLAGS::CVAR_READ_ONLY;
    }
}

void CVarIntListWrapper::AddNextValue(uint32_t val) {
    STORM_ASSERT(m_lastOp != CVAR_INT_LIST_OP_GET);
    this->m_lastOp = CVAR_INT_LIST_OP_ADD;
    STORM_ASSERT(val <= CVAR_INT_LIST_MAX_VALUE);
    STORM_ASSERT(m_listIndex < CVAR_INT_LIST_MAX_STRING_SIZE - 3);

    if (val <= CVAR_INT_LIST_MAX_VALUE && this->m_listIndex < CVAR_INT_LIST_MAX_STRING_SIZE - 3) {
        this->m_buffer[this->m_listIndex++] = static_cast<char>(val / (93 * 93) + 35);
        this->m_buffer[this->m_listIndex++] = static_cast<char>(val % (93 * 93) / 93 + 35);
        this->m_buffer[this->m_listIndex++] = static_cast<char>(val % (93 * 93) % 93 + 35);
    }
}

std::optional<std::string> CVarLimits::Corrected(const char* text) const {
    const std::string_view all = text ? text : "";
    const size_t from = all.find_first_not_of(' ');

    if (from == std::string_view::npos) {
        return std::nullopt;
    }

    const std::string_view number = all.substr(from, all.find_last_not_of(' ') + 1 - from);
    double value = 0.0;
    const auto [end, error] = std::from_chars(number.data(), number.data() + number.size(), value);

    if (error != std::errc() || end != number.data() + number.size() || std::isnan(value)) {
        return std::nullopt;
    }

    const double cut = this->isWhole ? std::trunc(value) : value;
    const double taken = this->hasZero && cut <= 0.0 ? 0.0 : std::clamp(cut, static_cast<double>(this->least), static_cast<double>(this->most));

    // Who reads a whole number stops at the e of 1e2.
    if (taken == value && !(this->isWhole && number.find_first_of("eE") != std::string_view::npos)) {
        return std::string(number);
    }

    return this->isWhole ? std::to_string(static_cast<int64_t>(taken)) : GraphicsQuality::Text(static_cast<float>(taken));
}

std::optional<CVarLimits> CVar::GetLimits() const {
    if (this->m_limits) {
        return this->m_limits;
    }

    const std::optional<GraphicsQuality::Range> range = GraphicsQuality::RangeOf(this->m_key.m_str);
    return range ? std::optional(CVarLimits::Between(range->least, range->most)) : std::nullopt;
}

/// Before who reads it sees anything: what a file gave it, when nobody knew how far it goes.
void CVar::Limit(const CVarLimits& limits, const char* defaultValue) {
    STORM_ASSERT(limits.least <= limits.most);
    STORM_ASSERT(limits.Corrected(defaultValue) == defaultValue);
    this->m_limits = limits;

    for (RCString* const kept : { &this->m_resetValue, &this->m_latchedValue }) {
        if (kept->m_str) {
            const std::optional<std::string> corrected = limits.Corrected(kept->m_str);
            kept->Copy(corrected ? corrected->c_str() : nullptr);
        }
    }

    if (this->m_stringValue.m_str) {
        this->InternalSet(limits.Corrected(this->m_stringValue.m_str).value_or(defaultValue).c_str(), true, false, false, true);
    }
}

void CVar::InternalSet(const char* value, bool setValue, bool setReset, bool setDefault, bool setNeedsSave) {
    bool changed = false;

    if ((this->m_flags & CVAR_FLAGS::CVAR_READ_ONLY) || !value) {
        return;
    }

    const bool isDeclared = this->m_flags & CVAR_FLAGS::CVAR_DECLARED;

    if (isDeclared && setValue && !DeclaredVars::Accepts(*this, value)) {
        return;
    }

    if (setValue) {
        changed = !this->m_stringValue.m_str || SStrCmpI(value, this->m_stringValue.m_str, STORM_MAX_STR) != 0;

        if (changed) {
            ChangedVars::Note(*this);
            this->m_stringValue.Copy(value);

            if (!this->m_isReplaced) {
                this->m_intValue = SStrToInt(value);
                this->m_floatValue = SStrToFloat(value);
            }
        }
    }

    const bool isOther = changed;

    // One an extension declared goes back to its default: what was typed for one account is not for the next.
    if (setReset && !this->m_resetValue.m_str && !isDeclared) {
        changed = true;
        this->m_resetValue.Copy(value);
    }

    if (setDefault && !this->m_defaultValue.m_str) {
        this->m_defaultValue.Copy(value);
    } else if (!changed) {
        return;
    }

    if (setNeedsSave) {
        CVar::m_needsSave = true;
    }

    if (isDeclared && isOther) {
        DeclaredVars::Changed(*this);
    }
}

bool CVarArrayWrapper::RawGetValue(uint32_t index) const {
    const char* str = this->m_cvar->m_stringValue.m_str;

    return *str && index < 2 * (3 * strlen(str) - 3) && (str[index / 6 + 1] & (1 << (index % 6))) != 0;
}

bool CVar::IsRefused() const {
    if (!(this->m_flags & CVAR_FLAGS::CVAR_READ_ONLY)) {
        return false;
    }

    ConsolePrintf("%s is read only.", this->m_key.m_str);
    return true;
}

bool CVar::Tell(const char* value) {
    if (!this->m_callback || this->m_isReplaced) {
        return true;
    }

    OsValidateFunctionPointer(reinterpret_cast<const void*>(this->m_callback));
    return this->m_callback(this, this->m_stringValue.m_str, value, this->m_arg);
}

void CVar::Use(const char* value) {
    const std::optional<std::string> corrected = value && this->m_limits ? this->m_limits->Corrected(value) : std::nullopt;
    const char* const used = corrected ? corrected->c_str() : value ? value : this->m_stringValue.m_str;

    if (!used) {
        return;
    }

    const bool wasReplaced = this->m_isReplaced;
    this->m_isReplaced = false;

    // Its own was taken before.
    if (SStrToFloat(used) != this->m_floatValue && !this->Tell(used) && value) {
        this->m_isReplaced = wasReplaced;
        return;
    }

    this->m_isReplaced = value != nullptr;
    this->m_intValue = SStrToInt(used);
    this->m_floatValue = SStrToFloat(used);
}

bool CVar::Set(const char* value, bool setValue, bool setReset, bool setDefault, bool setNeedsSave) {
    STORM_ASSERT(value);

    // Before the callback: who is told of a new value may keep it elsewhere.
    if (setValue && this->IsRefused()) {
        return true;
    }

    std::optional<std::string> corrected;

    if (setValue && this->m_limits) {
        corrected = this->m_limits->Corrected(value);

        if (!corrected) {
            ConsolePrintf("%s takes a number from %g to %g.", this->m_key.m_str, this->m_limits->Lowest(), this->m_limits->most);
            return true;
        }

        value = corrected->c_str();
    }

    if (setValue) {
        if (!this->Tell(value)) {
            return true;
        }

        // The window of the options sets everything again, also what nobody changed.
        if (!this->m_line.empty() && SStrCmp(value, this->GetSetValue(), STORM_MAX_STR)) {
            this->m_line.clear();
        }

        this->m_modified++;

        // While the client registers it nobody has read it yet, and a text of the file that was refused must not stay until the next start.
        if ((this->m_flags & CVAR_FLAGS::CVAR_LATCH) && (this->m_flags & CVAR_FLAGS::CVAR_CODE_REGISTERED)) {
            this->m_latchedValue.Copy(value);
            CVar::m_needsSave = true;

            return true;
        }
    }

    this->InternalSet(value, setValue, setReset, setDefault, setNeedsSave);

    return true;
}

bool CVar::Set(int32_t value, bool setValue, bool setReset, bool setDefault, bool setNeedsSave) {
    char buffer[32];
    SStrPrintf(buffer, sizeof(buffer), "%d", value);

    return this->Set(buffer, setValue, setReset, setDefault, setNeedsSave);
}

void CVar::KeepValue(const char* value) {
    if (!this->m_stringValue.m_str) {
        this->InternalSet(value, true, false, false, false);
    }
}

void CVar::Reset() {
    const char* value = this->m_resetValue.m_str;

    if (!value) {
        value = this->m_defaultValue.m_str;
    }

    if (!value || this->IsRefused() || !this->Tell(value)) {
        return;
    }

    this->m_line.clear();
    this->InternalSet(value, true, false, false, true);
}

void CVar::Default() {
    const char* value = this->m_defaultValue.m_str;

    if (!value) {
        value = this->m_resetValue.m_str;
    }

    if (!value || this->IsRefused() || !this->Tell(value)) {
        return;
    }

    this->m_line.clear();
    this->InternalSet(value, true, false, false, true);
}

bool CVar::Update() {
    if (!(this->m_flags & CVAR_FLAGS::CVAR_LATCH) || !this->m_latchedValue.m_str) {
        return false;
    }

    this->InternalSet(this->m_latchedValue.m_str, true, false, false, true);
    this->m_latchedValue.Copy(nullptr);

    return true;
}

void CVarArrayWrapper::UpdateFromVersion(int32_t version) {
    if (version != 1) {
        return;
    }

    CVar* cvar = this->m_cvar;
    char buffer[256];
    uint32_t out = 1;
    int32_t bits = 0;
    int32_t used = 0;
    const char* in = cvar->m_stringValue.m_str + 1;
    buffer[0] = 2;

    while (*in) {
        if (out >= 0xFF) {
            break;
        }

        if (!bits) {
            buffer[out] = 0;
        }

        buffer[out] = static_cast<char>(((buffer[out] | ((*in & 0x7F) << (bits - used))) & 0x3F) | 0x40);

        if (used > bits + 1) {
            in++;
            bits = bits - used + 7;
            used = 0;
        } else {
            if (used < bits + 1) {
                used += 6 - bits;
            } else {
                in++;
                used = 0;
            }

            out++;
            bits = 0;
        }
    }

    if (bits) {
        buffer[out + 1] = 0;
    } else {
        buffer[out] = 0;
    }

    cvar->Set(buffer, true, false, false, true);
}

bool CVarArrayWrapper::RawSetValue(uint32_t index, bool value) {
    const char* str = this->m_cvar->m_stringValue.m_str;
    size_t oldStringSize = strlen(str);

    char buf[256];
    STORM_ASSERT(sizeof(buf) > oldStringSize);

    if (oldStringSize >= 0xFF) {
        return false;
    }

    strncpy(buf, str, sizeof(buf));

    uint32_t pos = index / 6 + 1;
    buf[oldStringSize] = 0;
    buf[0] = 2;

    if (index / 6 + 2 >= sizeof(buf)) {
        return false;
    }

    if (value) {
        if (oldStringSize < pos) {
            memset(&buf[oldStringSize], '@', pos - oldStringSize + 1);
            buf[pos + 1] = 0;
        }

        buf[pos] |= 1 << (index % 6);
    } else {
        if (pos > oldStringSize) {
            return true;
        }

        buf[pos] &= ~(1 << (index % 6));

        for (size_t i = oldStringSize - 1; i; i--) {
            if (buf[i] != '@') {
                break;
            }

            buf[i] = 0;
        }
    }

    this->m_cvar->Set(buf, true, false, false, true);

    return true;
}

CVar::CVar() = default;

bool CVar::HasOtherCommand(const char* name) {
    const CONSOLECOMMAND* const command = name ? g_consoleCommandHash.Ptr(name) : nullptr;
    return command && command->m_handler != CvarCommandHandler;
}

// Its console command is keyed by this variable's own name, which goes with the variable: the command goes first.
// Inlined in TSHashTable<CVar, HASHKEY_STRI>::InternalDelete (0x00767A00), which calls ConsoleCommandUnregister.
CVar::~CVar() {
    if (!CVar::HasOtherCommand(this->m_key.m_str)) {
        ConsoleCommandUnregister(this->m_key.m_str);
    }
}

void CVarIntListWrapper::UpdateFromVersion(int32_t version) {
    if (version) {
        return;
    }

    const uint8_t* str = reinterpret_cast<const uint8_t*>(this->m_cvar->m_stringValue.m_str);
    int32_t weights[3] = { 220 * 220, 220, 1 };
    int8_t digit = 0;
    uint32_t val = 0;

    while (*str) {
        val += weights[digit++] * (*str - 35);

        if (digit > 2) {
            STORM_ASSERT(val <= CVAR_INT_LIST_MAX_VALUE);
            this->AddNextValue(val);
            val = 0;
            digit = 0;
        }

        str++;
    }

    this->WriteVersionTag();
}

uint32_t CVarIntListWrapper::GetNextValue() {
    STORM_ASSERT(m_lastOp != CVAR_INT_LIST_OP_ADD);

    if (this->m_listIndex == 2) {
        uint8_t version = 0;

        if (this->m_cvar && this->m_cvar->m_stringValue.m_str[0] == 'v') {
            version = this->m_cvar->m_stringValue.m_str[1];
        }

        if (version != 1) {
            this->UpdateFromVersion(version);
            this->m_listIndex = 2;
        }

        this->m_lastOp = CVAR_INT_LIST_OP_GET;
    }

    const char* str = this->m_cvar->m_stringValue.m_str + this->m_listIndex;

    if (!str[0] || !str[1] || !str[2]) {
        return 0;
    }

    this->m_listIndex += 3;

    return 93 * (93 * (str[0] - 35) + str[1] - 35) + str[2] - 35;
}

int32_t CVar::IterateForArchive(uint32_t category, uint32_t excludeFlags, int32_t (*callback)(const char* name, const char* value, void* arg), void* arg) {
    if (DeclaredVars::g_any) {
        DeclaredVars::BeginSave(category);
    }

    for (CVar* var = s_registeredCVars.m_fulllist.Head(); var; var = s_registeredCVars.m_fulllist.Next(var)) {
        if (!(var->m_flags & CVAR_FLAGS::CVAR_ARCHIVE) || (var->m_flags & CVAR_FLAGS::CVAR_UNKNOWN_80) || (var->m_flags & CVAR_ARCHIVE_SCOPE::CVAR_SCOPE_MASK) != category || (var->m_flags & excludeFlags)) {
            continue;
        }

        const char* value = var->m_line.empty() ? var->m_latchedValue.m_str : var->m_line.c_str();

        if (!value) {
            value = var->m_stringValue.m_str;
        }

        if (!value) {
            value = var->m_defaultValue.m_str;
        }

        if (!value) {
            continue;
        }

        // A kept line says what the default of this start does not.
        if (var->m_line.empty() && !(var->m_flags & CVAR_FLAGS::CVAR_ALWAYS_WRITTEN) && var->m_defaultValue.m_str && !SStrCmpI(value, var->m_defaultValue.m_str, STORM_MAX_STR)) {
            continue;
        }

        if ((var->m_flags & CVAR_FLAGS::CVAR_DECLARED) && !DeclaredVars::IsSaved(*var)) {
            continue;
        }

        // Typed or read after the file was: the setting itself writes that line.
        if (category == CVAR_ARCHIVE_SCOPE::CVAR_SCOPE_CONFIG && OldClientFile::IsOwnName(var->m_key.m_str)) {
            continue;
        }

        const char* name = category == CVAR_ARCHIVE_SCOPE::CVAR_SCOPE_CONFIG ? OldClientFile::NameOf(var->m_key.m_str) : var->m_key.m_str;

        if (!callback(name, value, arg)) {
            return 0;
        }
    }

    return category != CVAR_ARCHIVE_SCOPE::CVAR_SCOPE_CONFIG || (OldClientFile::WriteOldLines(callback, arg) && DeclaredVars::WriteUnusedLines(callback, arg));
}

int32_t CVar::SaveAll(HOSFILE file, uint32_t category, uint32_t excludeFlags) {
    return CVar::IterateForArchive(category, excludeFlags, CVar::SaveCvar, file);
}

int32_t CVar::SaveAll() {
    if (!CVar::m_needsSave) {
        return 1;
    }

    CVar::m_needsSave = false;
    int32_t result = 0;

    char path[260];
    SStrCopy(path, "WTF\\", sizeof(path));
    SStrPack(path, CVar::s_configFile, sizeof(path));

    HOSFILE file = OsCreateFile(path, OS_GENERIC_WRITE, 0, OS_CREATE_ALWAYS, OS_FILE_ATTRIBUTE_NORMAL, OS_FILE_TYPE_ANY);

    if (file != HOSFILE_INVALID) {
        result = CVar::IterateForArchive(CVAR_ARCHIVE_SCOPE::CVAR_SCOPE_CONFIG, CVAR_FLAGS::CVAR_NONE, CVar::SaveCvar, file);
        OsCloseFile(file);
    }

    return result;
}

int32_t CVar::LogAll(char* buffer, uint32_t size, uint32_t category, uint32_t excludeFlags) {
    CVarLogBuffer log;
    log.m_buffer = buffer;
    log.m_size = size;

    return CVar::IterateForArchive(category, excludeFlags, CVar::LogCvar, &log);
}

// The variables of the account or of the character. Those an extension declared stay and go back to their default.
static void DeleteScope(uint32_t scope) {
    CVar* var = s_registeredCVars.m_fulllist.Head();

    while (var) {
        const bool isOfScope = (var->m_flags & CVAR_FLAGS::CVAR_ARCHIVE) && (var->m_flags & CVAR_ARCHIVE_SCOPE::CVAR_SCOPE_MASK) == scope;

        if (isOfScope && !(var->m_flags & CVAR_FLAGS::CVAR_DECLARED)) {
            var = s_registeredCVars.DeleteNode(var);
        } else {
            var = s_registeredCVars.Next(var);
        }
    }
}

void CVar::ForgetFrom(uint32_t scope) {
    for (CVar* var = s_registeredCVars.m_fulllist.Head(); var; var = s_registeredCVars.m_fulllist.Next(var)) {
        var->m_flags &= ~CVar::FromScope(scope);
    }
}

void CVar::DeleteCharacterCVars() {
    DeleteScope(CVAR_ARCHIVE_SCOPE::CVAR_SCOPE_CHARACTER);
    DeclaredVars::CharacterEnded();
}

void CVar::DeleteAccountCVars() {
    DeleteScope(CVAR_ARCHIVE_SCOPE::CVAR_SCOPE_ACCOUNT);
    DeclaredVars::AccountEnded();
}

void CVar::Forget(CVar* var) {
    s_registeredCVars.DeleteNode(var);
}

void CVar::Destroy() {
    CVar::m_initialized = false;
    CVar::SaveAll();
    ConsoleCommandUnregister("set");
    ConsoleCommandUnregister("cvar_reset");
    ConsoleCommandUnregister("cvar_default");
    ConsoleCommandUnregister("cvarlist");
    s_registeredCVars.Clear();
    DeclaredVars::End();
    ChangedVars::End();
}

CVar* CVar::Lookup(const char* name) {
    return name ? s_registeredCVars.Ptr(name) : nullptr;
}

CVar* CVar::LookupRegistered(const char* name) {
    if (!name) {
        return nullptr;
    }

    DeclaredVars::Settle();

    CVar* var = s_registeredCVars.Ptr(name);

    if (!var) {
        return nullptr;
    }

    if (!(var->m_flags & CVAR_FLAGS::CVAR_CODE_REGISTERED) && !(var->m_flags & CVAR_FLAGS::CVAR_UNKNOWN_80)) {
        return nullptr;
    }

    return var;
}

CVar* CVar::Register(const char* name, const char* help, uint32_t flags, const char* value, bool (*callback)(CVar*, const char*, const char*, void*), uint32_t category, bool setCommand, void* arg, bool unk, const std::optional<CVarLimits>& limits) {
    if (!name || !*name || !value) {
        return nullptr;
    }

    CVar* var = s_registeredCVars.Ptr(name);

    if (var && (var->m_flags & CVAR_FLAGS::CVAR_DECLARED)) {
        // A script registers it: it is there already.
        if (unk) {
            return var;
        }

        var = DeclaredVars::GiveToClient(var);
    }

    // One of the client is there already too: what the client hears of its changes stays.
    if (var && unk && setCommand && (var->m_flags & CVAR_FLAGS::CVAR_CODE_REGISTERED)) {
        return var;
    }

    if (var) {
        bool setReset = var->m_resetValue.m_str == nullptr;
        var->m_flags = flags | (var->m_flags & ~CVAR_ARCHIVE_SCOPE::CVAR_SCOPE_MASK);
        bool setDefault = var->m_defaultValue.m_str == nullptr;
        var->m_callback = callback;
        var->m_arg = arg;

        // A line of a file made it, which knows neither.
        if (!setCommand) {
            var->m_category = category;
            var->m_help.Copy(help);

            if (CONSOLECOMMAND* const command = g_consoleCommandHash.Ptr(var->m_key.m_str); command && command->m_handler == CvarCommandHandler) {
                command->m_category = static_cast<CATEGORY>(category);
                command->m_helpText = help;
            }
        }

        if (limits) {
            var->Limit(*limits, value);
        }

        bool setValue = false;

        if (callback && !callback(var, var->m_stringValue.m_str, var->m_stringValue.m_str, arg)) {
            setValue = true;
        }

        var->Set(value, setValue, setReset, setDefault, false);
        var->KeepValue(value);

        if (!setCommand) {
            var->m_flags |= CVAR_FLAGS::CVAR_CODE_REGISTERED;
        }

        if (unk && !(var->m_flags & CVAR_FLAGS::CVAR_CODE_REGISTERED)) {
            var->m_flags |= CVAR_FLAGS::CVAR_UNKNOWN_80;
        }

        return var;
    }

    var = s_registeredCVars.New(name, 0, 0);
    var->m_stringValue.Copy(nullptr);
    var->m_floatValue = 0.0f;
    var->m_intValue = 0;
    var->m_modified = 0;
    var->m_category = category;
    var->m_defaultValue.Copy(nullptr);
    var->m_resetValue.Copy(nullptr);
    var->m_latchedValue.Copy(nullptr);
    var->m_callback = callback;
    var->m_flags = CVAR_FLAGS::CVAR_NONE;
    var->m_arg = arg;
    var->m_help.Copy(help);

    if (limits) {
        var->Limit(*limits, value);
    }

    if (setCommand) {
        var->Set(value, true, true, false, false);
    } else {
        var->Set(value, true, false, true, false);
    }

    var->KeepValue(value);
    var->m_flags = flags | CVAR_FLAGS::CVAR_ARCHIVE;

    if (setCommand && !unk) {
        var->m_flags |= CVar::FromScope(s_fileScope);
    }

    if (!setCommand) {
        var->m_flags = flags | (CVAR_FLAGS::CVAR_CODE_REGISTERED | CVAR_FLAGS::CVAR_ARCHIVE);
    }

    if (unk && !(var->m_flags & CVAR_FLAGS::CVAR_CODE_REGISTERED)) {
        var->m_flags |= CVAR_FLAGS::CVAR_UNKNOWN_80;
    }

    ConsoleCommandRegister(var->m_key.m_str, CvarCommandHandler, static_cast<CATEGORY>(category), help);

    return var;
}

void CVar::Initialize(const char* fileName) {
    CVar::s_configFile = fileName;
    CVar::m_initialized = true;

    char path[260];
    SFile::GetBasePath(path, sizeof(path));
    SStrPrintf(path, sizeof(path), "%s%s\\", path, "WTF");
    TryCreateDirectory(path);

    ConsoleCommandRegister("set", SetCommandHandler, CATEGORY_DEFAULT, "Set the value of a CVar");
    ConsoleCommandRegister("cvar_reset", CvarResetCommandHandler, CATEGORY_DEFAULT, "Set the value of a CVar to it's startup value");
    ConsoleCommandRegister("cvar_default", CvarDefaultCommandHandler, CATEGORY_DEFAULT, "Set the value of a CVar to it's coded default value");
    ConsoleCommandRegister("cvarlist", CvarListCommandHandler, CATEGORY_DEFAULT, "List cvars");

    CVar::Load(CVar::s_configFile);
}

void CVarIntListWrapper::WriteVersionTag() {
    this->m_buffer[1] = 1;
    this->m_buffer[0] = 'v';
    this->m_buffer[this->m_listIndex] = 0;
    this->m_cvar->Set(this->m_buffer, true, false, false, true);
}
