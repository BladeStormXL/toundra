#pragma once

#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>
#include "engine/base/RCString.h"
#include "engine/platform/OsFile.h"
#include "engine/storm/stpl.h"

enum CVAR_FLAGS : uint32_t {
    CVAR_NONE = 0,
    CVAR_ARCHIVE = 1,
    CVAR_LATCH = 2,
    CVAR_READ_ONLY = 0x4,
    CVAR_PROTECTED = 0x8,
    CVAR_HIDDEN = 0x40,
    CVAR_UNKNOWN_80 = 0x80,
    CVAR_CONSOLE_READ_ONLY = 0x100,
    /// It has a line in the file of the settings even when it is worth its default.
    CVAR_ALWAYS_WRITTEN = 0x200,
    /// The file a value comes from, for a name that nobody has registered yet.
    CVAR_FROM_CONFIG = 0x400,
    CVAR_FROM_ACCOUNT = 0x800,
    CVAR_FROM_CHARACTER = 0x1000,
    CVAR_FROM_MASK = 0x1C00,
    /// Declared by an extension, see DeclaredVars.h. Its argument is the declaration.
    CVAR_DECLARED = 0x2000,
    CVAR_CODE_REGISTERED = 0x80000000,
    CVAR_ARCHIVE_LATCH = 3,
    CVAR_LATCH_READ_ONLY = 6,
    CVAR_ACCOUNT_HIDDEN = 0x50,
    CVAR_ACCOUNT_CONSOLE_READ_ONLY = 0x110,
    CVAR_CHARACTER_CONSOLE_READ_ONLY = 0x120,
};

enum CVAR_ARCHIVE_SCOPE : uint32_t {
    CVAR_SCOPE_CONFIG = 0,
    CVAR_SCOPE_ACCOUNT = 0x10,
    CVAR_SCOPE_CHARACTER = 0x20,
    CVAR_SCOPE_MASK = 0x30,
};

struct CVar;

struct CVarLogBuffer {
    char* m_buffer;
    uint32_t m_size;
};

/**
 * How far a setting that is a number goes, both ends included. A value outside is worth the nearest end, from wherever it comes: the file, the
 * console, a script. Who reads the setting, its callback included, never sees another one, and the file keeps what it is worth.
 */
struct CVarLimits {
    float least;
    float most;
    /// Only whole numbers: a fraction is cut off.
    bool isWhole;
    /// Zero as well, which stands for none: what is under least and above zero is still worth least.
    bool hasZero = false;

    static constexpr CVarLimits Whole(int32_t least, int32_t most) { return { static_cast<float>(least), static_cast<float>(most), true }; }
    static constexpr CVarLimits Between(float least, float most) { return { least, most, false }; }
    static constexpr CVarLimits Switch() { return Whole(0, 1); }
    constexpr CVarLimits OrZero() const { return { this->least, this->most, this->isWhole, true }; }

    constexpr float Lowest() const { return this->hasZero ? 0.0f : this->least; }

    /// The text a setting takes for this one: the same when it is within. Nothing for a text that is no number.
    std::optional<std::string> Corrected(const char* text) const;
};

struct CVar : public TSHashObject<CVar, HASHKEY_STRI> {
    static const char* s_configFile;
    static bool m_needsSave;
    static bool m_initialized;
    static bool s_archiveCodeRegisteredOnly;

    static void ArchiveCodeRegisteredOnly();
    static int32_t Delete(const char* fileName);
    static void DeleteAccountCVars();
    static void DeleteCharacterCVars();
    static void Destroy();
    /// As if the file of the settings had no line for it. Only before it is registered by who reads it.
    static void Forget(CVar* var);
    /// The CVAR_FROM_ flag of the file of a scope.
    static uint32_t FromScope(uint32_t scope);
    /// No name nobody has registered is known as one of the file of that scope any more.
    static void ForgetFrom(uint32_t scope);
    /// Whether the console has a command of that name that is not the one of a setting.
    static bool HasOtherCommand(const char* name);
    static void Initialize(const char* fileName);
    static int32_t IterateForArchive(uint32_t category, uint32_t excludeFlags, int32_t (*callback)(const char* name, const char* value, void* arg), void* arg);
    /// `file` may be HOSFILE_INVALID: an account or a character without a file.
    static int32_t Load(HOSFILE file, uint32_t scope = CVAR_ARCHIVE_SCOPE::CVAR_SCOPE_CONFIG);
    static int32_t Load(const char* fileName);
    static int32_t LogAll(char* buffer, uint32_t size, uint32_t category, uint32_t excludeFlags);
    static int32_t LogCvar(const char* name, const char* value, void* arg);
    static CVar* Lookup(const char* name);
    static CVar* LookupRegistered(const char* name);
    /// @param limits  for a setting that is a number; its default is within
    static CVar* Register(const char* name, const char* help, uint32_t flags, const char* value, bool (*callback)(CVar*, const char*, const char*, void*), uint32_t category, bool setCommand, void* arg, bool unk, const std::optional<CVarLimits>& limits = std::nullopt);
    static int32_t SaveAll();
    static int32_t SaveAll(HOSFILE file, uint32_t category, uint32_t excludeFlags);
    static int32_t SaveCvar(const char* name, const char* value, void* arg);

    uint32_t m_category;
    uint32_t m_flags;
    RCString m_stringValue;
    float m_floatValue;
    int32_t m_intValue;
    int32_t m_modified;
    RCString m_defaultValue;
    RCString m_resetValue;
    RCString m_latchedValue;
    RCString m_help;
    bool (*m_callback)(CVar*, const char*, const char*, void*);
    void* m_arg;
    std::optional<CVarLimits> m_limits;
    /// See Use.
    bool m_isReplaced = false;
    /// See KeepLine.
    std::string m_line;

    CVar();
    ~CVar();
    void Default();
    void Reset();
    bool Set(const char* value, bool setValue, bool setReset, bool setDefault, bool setNeedsSave);
    bool Set(int32_t value, bool setValue, bool setReset, bool setDefault, bool setNeedsSave);
    /// What it is worth after a Set, also when that waits for a restart.
    const char* GetSetValue() const { return (this->m_flags & CVAR_FLAGS::CVAR_LATCH) && this->m_latchedValue.m_str ? this->m_latchedValue.m_str : this->m_stringValue.m_str; }
    /// Its limits, or else how far the table of GraphicsQuality.h goes for it: for whoever shows a slider.
    std::optional<CVarLimits> GetLimits() const;
    /**
     * Has another value act in place of its own: who reads the number, its callback included, sees that one, while its text, the console, the scripts and
     * the file keep its own. What it is set to meanwhile is kept, and acts once its own value does again.
     *
     * @param value  null for its own again
     */
    void Use(const char* value);
    /// Its own value as a number, also while another one acts in its place: for whoever shows it to the player.
    float OwnNumber() const { return this->m_isReplaced ? SStrToFloat(this->m_stringValue.m_str) : this->m_floatValue; }
    /// Has the file say this and not the value, until another one is set; empty for the value again.
    void KeepLine(const std::string& line) { this->m_line = line; }
    const std::string& Line() const { return this->m_line; }
    void SetReadOnly(bool readOnly);
    bool Update();

    private:
    /// Whether it is read only at the moment; the console is told so.
    bool IsRefused() const;
    void Limit(const CVarLimits& limits, const char* defaultValue);
    /// Tells its callback of a value that is to be its own. @return false when that refuses it
    bool Tell(const char* value);
    void InternalSet(const char* value, bool setValue, bool setReset, bool setDefault, bool setNeedsSave);
    /// Gives it this value when it has none at all, as when its callback refused the first one: who reads it counts on a text.
    void KeepValue(const char* value);
};

class CVarArrayWrapper {
    private:
    CVar* m_cvar;
    uint8_t m_defaultValue;

    void UpdateFromVersion(int32_t version);

    public:
    explicit CVarArrayWrapper(CVar* cvar);
    uint8_t GetDefaultValue() const { return this->m_defaultValue; } // (inferred)
    bool RawGetValue(uint32_t index) const;
    bool RawSetValue(uint32_t index, bool value);
};

class CVarIntListWrapper {
    private:
    static constexpr uint32_t CVAR_INT_LIST_MAX_VALUE = 93 * 93 * 93 - 1;
    static constexpr uint32_t CVAR_INT_LIST_MAX_STRING_SIZE = 256;

    // Last operation on the list (names from the 12213 assertions; type name and NONE inferred).
    enum CVAR_INT_LIST_OP : uint32_t {
        CVAR_INT_LIST_OP_NONE = 0,
        CVAR_INT_LIST_OP_GET = 1,
        CVAR_INT_LIST_OP_ADD = 2,
    };

    CVar* m_cvar;
    uint32_t m_listIndex;
    char m_buffer[CVAR_INT_LIST_MAX_STRING_SIZE];
    CVAR_INT_LIST_OP m_lastOp;

    void UpdateFromVersion(int32_t version);
    void WriteVersionTag();

    public:
    explicit CVarIntListWrapper(CVar* cvar)
        : m_cvar(cvar), m_listIndex(2), m_lastOp(CVAR_INT_LIST_OP_NONE) {
    }

    void Commit() { // (inferred)
        if (this->m_lastOp != CVAR_INT_LIST_OP_GET) {
            this->WriteVersionTag();
        }
    }

    void AddNextValue(uint32_t val);
    uint32_t GetNextValue();
};

inline CVarArrayWrapper::CVarArrayWrapper(CVar* cvar) {
    this->m_cvar = cvar;
    this->m_defaultValue = 0;
    uint8_t version = static_cast<uint8_t>(cvar->m_stringValue.m_str[0]);

    if (version != 2) {
        this->UpdateFromVersion(version);
    }
}
