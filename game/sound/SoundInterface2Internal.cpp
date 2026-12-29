#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <new>
#include "game/sound/SoundInterface2Internal.h"
#include "engine/core/files/SFile2-Core.h"
#include "engine/storm/storm.h"
#include "engine/math/crandom.h"
#include <algorithm>
#include <deque>
#include <span>
#include <string>
#include <utility>
#include <vector>
#include "game/data/Tables.h"
#include "game/data/db2/SpellVisualRows.h"
#include "game/data/records/SoundEntriesAdvancedRec.h"
#include "game/data/records/SoundEntriesRec.h"
#include "game/data/records/WorldChunkSoundsRec.h"
#include "game/data/records/WorldStateZoneSoundsRec.h"
#include "game/sound/SoundInterface2.h"
#include "game/sound/SoundInterface2ZoneSounds.h"
#include "game/ui/pvp/CGWorldStateInfo.h"

static TSGrowableArray<SOUNDKITDEF*> s_soundKitDefs;

static TSHashTable<SOUNDKITLOOKUP, HASHKEY_STRI> s_soundKitLookup;

static TSGrowableArray<WorldStateZoneSoundOverride*> s_worldStateZoneSoundOverrides;

static TSHashTable<ZONESOUNDOVERRIDELOOKUP, HASHKEY_STRI> s_zoneSoundOverrides;

SOUNDKITDEF::~SOUNDKITDEF() {
    STORM_ASSERT(this->m_pInitialSoundGroup == 0);
    STORM_ASSERT(this->m_pSoundGroup == 0);
}

void SOUNDKITDEF::ResetWeights() {
    for (int32_t i = 0; i < 10; i++) {
        this->m_weights[i] = 0;
    }
}

SOUNDKITDEF::SOUNDKITDEF() {
    this->m_pInitialSoundGroup = 0;
    this->m_pSoundGroup = 0;
    this->m_numFiles = 0;
    this->m_advancedId = 0;

    for (int32_t i = 0; i < 10; i++) {
        this->m_weights[i] = 0;
    }

    this->m_lastIndex = -1;
    this->m_pendingIndex = -1;
    this->m_downloadPending = 0;
}

FileKey SOUNDKITDEF::SelectFile(SE2_FILE_SELECT_MODE mode, int32_t* index, int32_t fileIndex, int32_t priority) {
    if (static_cast<uint32_t>(mode) > SE2_FILE_SELECT_WEIGHTED_CYCLE) {
        return {};
    }

    if (this->m_numFiles <= 0) {
        return {};
    }

    if (this->m_downloadPending) {
        if (this->m_lastIndex < 0) {
            this->m_lastIndex = 0;
        }

        return this->m_files[this->m_lastIndex];
    }

    if (fileIndex > -1) {
        int32_t selected = this->m_numFiles - 1;

        if (fileIndex < selected) {
            selected = fileIndex;
        }

        this->m_lastIndex = selected;

        if (index) {
            *index = selected;
        }

        return this->m_files[selected];
    }

    if (this->m_numFiles == 1) {
        this->m_lastIndex = 0;

        if (index) {
            *index = 0;
        }

        return this->m_files[0];
    }

    int32_t total;

    for (int32_t pass = 0;; pass++) {
        total = 0;

        if (pass == 2) {
            this->m_lastIndex = -1;
        } else if (pass >= 3) {
            return {};
        }

        for (int32_t i = 0; i < this->m_numFiles; i++) {
            if (i != this->m_lastIndex) {
                total += this->m_weights[i];
            }
        }

        if (total) {
            break;
        }

        if (mode == SE2_FILE_SELECT_SEQUENTIAL) {
            for (int32_t i = 0; i < 10; i++) {
                this->m_weights[i] = 1;
            }
        } else if (mode == SE2_FILE_SELECT_WEIGHTED_RANDOM || mode == SE2_FILE_SELECT_WEIGHTED_CYCLE) {
            for (int32_t i = 0; i < this->m_numFiles; i++) {
                this->m_weights[i] = this->m_frequencies[i];
            }
        } else {
            break;
        }
    }

    int32_t roll = mode ? static_cast<int32_t>(CRandom::dice_(total, g_rndSeed)) : 0;

    int32_t state = SFILE_LOCAL_YES;

    if (this->m_pendingIndex >= 0) {
        state = SFile::FileIsLocal(this->m_files[this->m_pendingIndex], priority);

        if (state != SFILE_LOCAL_NO && state != SFILE_LOCAL_PARTIAL) {
            this->m_pendingIndex = -1;
        }
    }

    int32_t selected = -1;
    int32_t i;

    for (i = 0; i < this->m_numFiles; i++) {
        if (i != this->m_lastIndex) {
            roll -= this->m_weights[i];
        }

        if (roll < 0) {
            break;
        }
    }

    if (i < this->m_numFiles) {
        if (SFile::IsStreamingMode()) {
            state = SFile::FileIsLocal(this->m_files[i], priority);
        }

        if (state != SFILE_LOCAL_NO && state != SFILE_LOCAL_PARTIAL) {
            this->m_weights[i]--;
            selected = i;
        } else {
            if (this->m_pendingIndex < 0) {
                SFile::MakeFileLocal(this->m_files[i], priority, false);
                this->m_pendingIndex = i;
            }

            int32_t fallback = i;

            if (SFile::IsStreamingMode()) {
                for (int32_t j = i - 1; j >= 0; j--) {
                    int32_t local = SFile::FileIsLocal(this->m_files[j], priority);

                    if (local && local != 2) {
                        fallback = j;
                        break;
                    }
                }
            }

            selected = fallback;
        }
    } else {
        selected = 0;
    }

    if (mode == SE2_FILE_SELECT_WEIGHTED_RANDOM) {
        for (int32_t k = 0; k < 10; k++) {
            this->m_weights[k] = 0;
        }
    }

    this->m_lastIndex = selected;

    if (index) {
        *index = selected;
    }

    return this->m_files[selected];
}

/// The two groups that hold how many of a sound are heard at once. None while there is no sound engine.
static void GiveSoundGroups(SOUNDKITDEF& def) {
    if (def.m_name && !def.m_pInitialSoundGroup) {
        def.m_pInitialSoundGroup = SE2::CreateSoundGroup(def.m_name, 3);
        def.m_pSoundGroup = SE2::CreateSoundGroup(def.m_name, 3);
    }
}

void SI2::CreateSoundGroups() {
    for (uint32_t i = 0; i < s_soundKitDefs.Count(); i++) {
        if (s_soundKitDefs[i]) {
            GiveSoundGroups(*s_soundKitDefs[i]);
        }
    }
}

void SI2::ReleaseSoundGroups() {
    for (uint32_t i = 0; i < s_soundKitDefs.Count(); i++) {
        SOUNDKITDEF* def = s_soundKitDefs[i];

        if (def) {
            if (def->m_pInitialSoundGroup) {
                SE2::ReleaseSoundGroup(def->m_pInitialSoundGroup);
                def->m_pInitialSoundGroup = 0;
            }

            if (def->m_pSoundGroup) {
                SE2::ReleaseSoundGroup(def->m_pSoundGroup);
                def->m_pSoundGroup = 0;
            }
        }
    }
}

int32_t SI2::UpdateZoneSoundsForWorldState(int32_t areaId, int32_t zoneId, int32_t wmoAreaId, int32_t wmoGroupAreaId, int32_t inside) {
    int32_t count = s_worldStateZoneSoundOverrides.Count();
    BOOL found = 0;

    if (inside) {
        for (int32_t i = 0; i < count; i++) {
            WorldStateZoneSoundOverride* entry = s_worldStateZoneSoundOverrides[i];

            if ((wmoAreaId > 0 && wmoAreaId == entry->m_wmoAreaId) || (wmoGroupAreaId > 0 && wmoGroupAreaId == entry->m_wmoAreaId)) {
                if (GetWorldState(entry->m_worldStateId) == entry->m_worldStateValue) {
                    SI2::SetZoneReverb(SI2::ZONE_SOUND_TYPE::SOURCE_WORLD_STATE, s_worldStateZoneSoundOverrides[i]->m_soundProviderPreferencesId);
                    SI2::SetZoneAmbienceID(SI2::ZONE_SOUND_TYPE::SOURCE_WORLD_STATE, s_worldStateZoneSoundOverrides[i]->m_soundAmbienceId);
                    SI2::SetZoneIntroMusicID(SI2::ZONE_SOUND_TYPE::SI2ZONESOUNDTYPE_INTRO_WORLDSTATEOVERRIDE, s_worldStateZoneSoundOverrides[i]->m_zoneIntroMusicId);
                    SI2::SetZoneMusicID(SI2::ZONE_SOUND_TYPE::SOURCE_WORLD_STATE, s_worldStateZoneSoundOverrides[i]->m_zoneMusicId);
                    found = 1;

                    if (wmoGroupAreaId == s_worldStateZoneSoundOverrides[i]->m_wmoAreaId) {
                        return 1;
                    }
                }
            }
        }

        if (found) {
            return 1;
        }
    } else if (wmoAreaId > 0 || wmoGroupAreaId > 0) {
        int32_t best = 4;

        for (int32_t i = 0; i < count; i++) {
            WorldStateZoneSoundOverride* entry = s_worldStateZoneSoundOverrides[i];
            int32_t rank = 4;

            if (areaId > 0 && areaId == entry->m_areaId) {
                rank = 3;
            }

            if (zoneId > 0 && zoneId == entry->m_areaId) {
                rank = 2;
            }

            if (wmoGroupAreaId > 0 && wmoGroupAreaId == entry->m_wmoAreaId) {
                rank = 0;
            }

            if (rank < best && GetWorldState(entry->m_worldStateId) == entry->m_worldStateValue) {
                SI2::SetZoneReverb(SI2::ZONE_SOUND_TYPE::SOURCE_WORLD_STATE, s_worldStateZoneSoundOverrides[i]->m_soundProviderPreferencesId);
                SI2::SetZoneAmbienceID(SI2::ZONE_SOUND_TYPE::SOURCE_WORLD_STATE, s_worldStateZoneSoundOverrides[i]->m_soundAmbienceId);
                SI2::SetZoneIntroMusicID(SI2::ZONE_SOUND_TYPE::SI2ZONESOUNDTYPE_INTRO_WORLDSTATEOVERRIDE, s_worldStateZoneSoundOverrides[i]->m_zoneIntroMusicId);
                SI2::SetZoneMusicID(SI2::ZONE_SOUND_TYPE::SOURCE_WORLD_STATE, s_worldStateZoneSoundOverrides[i]->m_zoneMusicId);
                found = 1;
                best = rank;

                if (!rank) {
                    return 1;
                }
            }
        }

        if (found) {
            return 1;
        }
    } else {
        for (int32_t i = 0; i < count; i++) {
            WorldStateZoneSoundOverride* entry = s_worldStateZoneSoundOverrides[i];

            if ((areaId > 0 && areaId == entry->m_areaId) || (zoneId > 0 && zoneId == entry->m_areaId)) {
                if (GetWorldState(entry->m_worldStateId) == entry->m_worldStateValue) {
                    SI2::SetZoneReverb(SI2::ZONE_SOUND_TYPE::SOURCE_WORLD_STATE, s_worldStateZoneSoundOverrides[i]->m_soundProviderPreferencesId);
                    SI2::SetZoneAmbienceID(SI2::ZONE_SOUND_TYPE::SOURCE_WORLD_STATE, s_worldStateZoneSoundOverrides[i]->m_soundAmbienceId);
                    SI2::SetZoneIntroMusicID(SI2::ZONE_SOUND_TYPE::SI2ZONESOUNDTYPE_INTRO_WORLDSTATEOVERRIDE, s_worldStateZoneSoundOverrides[i]->m_zoneIntroMusicId);
                    SI2::SetZoneMusicID(SI2::ZONE_SOUND_TYPE::SOURCE_WORLD_STATE, s_worldStateZoneSoundOverrides[i]->m_zoneMusicId);
                    found = 1;

                    if (zoneId == s_worldStateZoneSoundOverrides[i]->m_areaId) {
                        return 1;
                    }
                }
            }
        }

        if (found) {
            return 1;
        }
    }

    SI2::SetZoneReverb(SI2::ZONE_SOUND_TYPE::SOURCE_WORLD_STATE, -1);
    SI2::SetZoneAmbienceID(SI2::ZONE_SOUND_TYPE::SOURCE_WORLD_STATE, -1);
    SI2::SetZoneIntroMusicID(SI2::ZONE_SOUND_TYPE::SI2ZONESOUNDTYPE_INTRO_WORLDSTATEOVERRIDE, -1);
    SI2::SetZoneMusicID(SI2::ZONE_SOUND_TYPE::SOURCE_WORLD_STATE, -1);
    return 0;
}

// The ids of the known newer sounds stay under 400000: a row far beyond is of a damaged file, and is left out.
static constexpr uint32_t MAX_NEWER_SOUND_KIT = 0x3FFFFF;

/// The files of the newer sounds, those of one after another, and the weight of each when one is drawn. Kept until the program ends, as
/// the rows of the tables.
static std::vector<uint32_t> s_newerSoundFiles;
static std::vector<uint8_t> s_newerSoundFrequencies;
/// Where those of each row of SoundKit start, by its place, then where the last ones end.
static std::vector<uint32_t> s_newerSoundFilesAt;
/// The names of the newer sounds that were made.
static std::deque<std::string> s_newerSoundKitNames;

/// Where the files of a newer sound start and end.
static std::pair<uint32_t, uint32_t> NewerSoundFilesOf(const SoundKitRow& kit) {
    const size_t place = static_cast<size_t>(&kit - g_table<SoundKitRow>.NewerRows().data());
    return { s_newerSoundFilesAt[place], s_newerSoundFilesAt[place + 1] };
}

static bool HasFile(const SoundKitRow& kit) {
    const auto [first, end] = NewerSoundFilesOf(kit);
    return first != end;
}

/// The row of a newer sound. Null: there is none, or it has no file.
static const SoundKitRow* FindNewerSoundKit(int32_t soundKitId) {
    const SoundKitRow* kit = soundKitId > 0 && soundKitId <= static_cast<int32_t>(MAX_NEWER_SOUND_KIT) ? g_table<SoundKitRow>.FindNewer(soundKitId) : nullptr;
    return kit && HasFile(*kit) ? kit : nullptr;
}

/**
 * Makes a newer sound of its rows. Of its flags the three both files say the same way are kept: looping, varied pitch, varied volume. The
 * delay of its SoundKitAdvanced row is for those who ask for the sound: KitSounds::DrawDelay.
 */
static SOUNDKITDEF* MakeNewerSoundKit(const SoundKitRow& kit) {
    SOUNDKITDEF* def = new (SMemAlloc(sizeof(SOUNDKITDEF), __FILE__, __LINE__, 0)) SOUNDKITDEF();
    def->m_flags = kit.flags & (SoundKitRow::FLAG_LOOPING | SoundKitRow::FLAG_VARY_PITCH | SoundKitRow::FLAG_VARY_VOLUME);
    def->m_name = s_newerSoundKitNames.emplace_back("SoundKit " + std::to_string(kit.id)).c_str();
    def->m_minDistance = kit.minDistance;
    def->m_distanceCutoff = kit.distanceCutoff;
    def->m_volume = kit.volume;
    def->m_id = static_cast<int32_t>(kit.id);
    def->m_advanced = nullptr;

    for (auto [file, end] = NewerSoundFilesOf(kit); file < end; file++) {
        def->m_files[def->m_numFiles] = FileKey(s_newerSoundFiles[file]);
        def->m_frequencies[def->m_numFiles] = s_newerSoundFrequencies[file];
        def->m_numFiles++;
    }

    GiveSoundGroups(*def);
    return def;
}

SOUNDKITDEF* SI2::GetSoundKitDef(int32_t soundKitId) {
    if (soundKitId >= static_cast<int32_t>(s_soundKitDefs.Count()) || soundKitId <= 0) {
        return nullptr;
    }

    SOUNDKITDEF*& def = s_soundKitDefs[soundKitId];

    if (!def) {
        if (const SoundKitRow* kit = FindNewerSoundKit(soundKitId)) {
            def = MakeNewerSoundKit(*kit);
        }
    }

    return def;
}

bool SI2::SoundKitExists(int32_t soundKitId) {
    return soundKitId > 0 && soundKitId < static_cast<int32_t>(s_soundKitDefs.Count()) && (s_soundKitDefs[soundKitId] || FindNewerSoundKit(soundKitId));
}

void SI2::InitWorldStateZoneSoundOverrides() {
    uint32_t count = g_table<WorldStateZoneSoundsRec>.Size();
    s_worldStateZoneSoundOverrides.SetCount(count);
    memset(s_worldStateZoneSoundOverrides.Ptr(), 0, sizeof(WorldStateZoneSoundOverride*) * count);

    for (uint32_t i = 0; i < s_worldStateZoneSoundOverrides.Count(); i++) {
        s_worldStateZoneSoundOverrides[i] = static_cast<WorldStateZoneSoundOverride*>(SMemAlloc(sizeof(WorldStateZoneSoundOverride), __FILE__, __LINE__, 0));

        const WorldStateZoneSoundsRec* rec = g_table<WorldStateZoneSoundsRec>.At(i);

        s_worldStateZoneSoundOverrides[i]->m_areaId = rec->m_areaID;
        s_worldStateZoneSoundOverrides[i]->m_wmoAreaId = rec->m_wmoareaID;
        s_worldStateZoneSoundOverrides[i]->m_worldStateId = rec->m_worldStateID;
        s_worldStateZoneSoundOverrides[i]->m_worldStateValue = rec->m_worldStateValue;
        s_worldStateZoneSoundOverrides[i]->m_zoneIntroMusicId = rec->m_zoneIntroMusicID;
        s_worldStateZoneSoundOverrides[i]->m_zoneMusicId = rec->m_zoneMusicID;
        s_worldStateZoneSoundOverrides[i]->m_soundAmbienceId = rec->m_soundAmbienceID;
        s_worldStateZoneSoundOverrides[i]->m_soundProviderPreferencesId = rec->m_soundProviderPreferencesID;
    }
}

void SI2::FreeWorldStateZoneSoundOverrides() {
    for (uint32_t i = 0; i < s_worldStateZoneSoundOverrides.Count(); i++) {
        if (s_worldStateZoneSoundOverrides[i]) {
            delete s_worldStateZoneSoundOverrides[i];
        }
    }

    s_worldStateZoneSoundOverrides.Clear();
}

void SI2::FreeSoundKitDefs() {
    for (uint32_t i = 0; i < s_soundKitDefs.Count(); i++) {
        if (s_soundKitDefs[i]) {
            delete s_soundKitDefs[i];
        }
    }

    s_soundKitDefs.Clear();
    s_soundKitLookup.Clear();
    s_newerSoundKitNames.clear();
}

void SI2::FreeZoneSoundOverrides() {
    s_zoneSoundOverrides.Clear();
}

int32_t SI2::GetZoneSoundOverride(int32_t mapId, int32_t chunkX, int32_t chunkY, int32_t subchunkX, int32_t subchunkY, int32_t* zoneIntroMusicId, int32_t* zoneMusicId, int32_t* soundAmbienceId, int32_t* soundProviderPreferencesId) {
    char key[64];
    SStrPrintf(key, sizeof(key), "%010d_%010d_%010d_%010d_%010d", mapId, chunkX, chunkY, subchunkX, subchunkY);

    ZONESOUNDOVERRIDELOOKUP* lookup = s_zoneSoundOverrides.Ptr(key);

    if (!lookup) {
        return 0;
    }

    *zoneIntroMusicId = lookup->m_zoneIntroMusicId;
    *zoneMusicId = lookup->m_zoneMusicId;
    *soundAmbienceId = lookup->m_soundAmbienceId;
    *soundProviderPreferencesId = lookup->m_soundProviderPreferencesId;
    return 1;
}

int32_t SI2::LookupSoundKitId(const char* name) {
    SOUNDKITLOOKUP* lookup = s_soundKitLookup.Ptr(name);

    if (!lookup) {
        return 0;
    }

    return lookup->m_soundKitId;
}

static uint32_t s_newerSoundKits;
static uint32_t s_newerSoundKitsReplaced;
static uint32_t s_newerSoundKitsWithoutFile;
static uint32_t s_newerSoundFilesLeftOut;

void SI2::NewerSoundKitCounts(uint32_t* kits, uint32_t* replaced, uint32_t* withoutFile, uint32_t* filesLeftOut) {
    *kits = s_newerSoundKits;
    *replaced = s_newerSoundKitsReplaced;
    *withoutFile = s_newerSoundKitsWithoutFile;
    *filesLeftOut = s_newerSoundFilesLeftOut;
}

/**
 * Keeps the files of the sounds of the newer table (SoundKit), which SoundKitEntry has: the first ten of each, the number a sound of
 * this client holds. The rows of SoundKitEntry go after that.
 */
static void KeepNewerSoundFiles() {
    const std::span<const SoundKitRow> kits = g_table<SoundKitRow>.NewerRows();

    if (kits.empty() || !s_newerSoundFilesAt.empty()) {
        return;
    }

    const std::span<const SoundKitEntryRow> entries = g_table<SoundKitEntryRow>.NewerRows();
    // Of each sound: how many files it has, then where the next one goes.
    std::vector<uint32_t> at(kits.size() + 1, 0);
    const auto placeOf = [&](const SoundKitEntryRow& entry) {
        const SoundKitRow* kit = g_table<SoundKitRow>.FindNewer(static_cast<int32_t>(entry.soundKitId));
        return kit ? static_cast<size_t>(kit - kits.data()) : kits.size();
    };

    for (const SoundKitEntryRow& entry : entries) {
        const size_t place = placeOf(entry);

        if (place < kits.size()) {
            at[place]++;
        }
    }

    s_newerSoundFilesAt.reserve(at.size());
    uint32_t files = 0;

    for (uint32_t& count : at) {
        const uint32_t kept = std::min<uint32_t>(count, NUM_SOUND_ENTRY_FILES);
        s_newerSoundFilesLeftOut += count - kept;
        s_newerSoundFilesAt.push_back(files);
        count = files;
        files += kept;
    }

    s_newerSoundFiles.resize(files);
    s_newerSoundFrequencies.resize(files);

    for (const SoundKitEntryRow& entry : entries) {
        const size_t place = placeOf(entry);

        if (place < kits.size() && at[place] < s_newerSoundFilesAt[place + 1]) {
            s_newerSoundFiles[at[place]] = entry.file;
            s_newerSoundFrequencies[at[place]++] = entry.frequency;
        }
    }

    g_table<SoundKitEntryRow>.Clear();
}

/**
 * Has the sounds of the newer table take the place of those of the 3.3.5 file. A sound whose id the newer table has is the newer one,
 * whole; the others stay those of the 3.3.5 file. A newer sound without any file is no sound: it replaces nothing and is not there.
 * They are hundreds of thousands: GetSoundKitDef makes one when it is first asked for.
 */
static void AddNewerSoundKits() {
    KeepNewerSoundFiles();
    uint32_t count = s_soundKitDefs.Count();
    const uint32_t before = count;

    for (const SoundKitRow& kit : g_table<SoundKitRow>.NewerRows()) {
        if (FindNewerSoundKit(static_cast<int32_t>(kit.id)) == &kit) {
            count = std::max(count, kit.id + 1);
        }
    }

    if (count > before) {
        s_soundKitDefs.SetCount(count);
        memset(s_soundKitDefs.Ptr() + before, 0, sizeof(SOUNDKITDEF*) * (count - before));
    }

    s_newerSoundKits = 0;
    s_newerSoundKitsReplaced = 0;
    s_newerSoundKitsWithoutFile = 0;

    for (const SoundKitRow& kit : g_table<SoundKitRow>.NewerRows()) {
        // Of two rows of one id the first is the sound.
        if (!kit.id || kit.id > MAX_NEWER_SOUND_KIT || g_table<SoundKitRow>.FindNewer(static_cast<int32_t>(kit.id)) != &kit) {
            continue;
        }

        if (!HasFile(kit)) {
            s_newerSoundKitsWithoutFile++;
            continue;
        }

        s_newerSoundKits++;

        if (s_soundKitDefs[kit.id]) {
            s_newerSoundKitsReplaced++;
            delete s_soundKitDefs[kit.id];
            s_soundKitDefs[kit.id] = nullptr;
        }
    }
}

void SI2::InitSoundKitLookup() {
    uint32_t count = g_table<SoundEntriesRec>.MaxId() + 1;
    s_soundKitDefs.SetCount(count);
    memset(s_soundKitDefs.Ptr(), 0, sizeof(SOUNDKITDEF*) * count);

    for (const SoundEntriesRec& rec : g_table<SoundEntriesRec>.Rows()) {
        SOUNDKITDEF* def = new (SMemAlloc(sizeof(SOUNDKITDEF), __FILE__, __LINE__, 0)) SOUNDKITDEF();

        for (int32_t j = 0; j < NUM_SOUND_ENTRY_FILES; j++) {
            const char* file = rec.m_file[j];

            if (!file || !*file) {
                break;
            }

            std::string path = rec.m_DirectoryBase;

            if (!path.empty() && path.back() != '\\') {
                path += '\\';
            }

            def->m_files[j] = FileKey(path + file);
            def->m_numFiles++;
            def->m_frequencies[j] = rec.m_Freq[j];
        }

        def->m_flags = rec.m_flags;
        def->m_name = rec.m_name;
        def->m_minDistance = rec.m_minDistance;
        def->m_distanceCutoff = rec.m_distanceCutoff;
        def->m_volume = rec.m_volumeFloat;
        def->m_id = rec.m_ID;
        def->m_advancedId = rec.m_soundEntriesAdvancedID;
        def->m_advanced = nullptr;

        if (def->m_advancedId) {
            def->m_advanced = g_table<SoundEntriesAdvancedRec>.Find(def->m_advancedId);
        }

        s_soundKitDefs[rec.m_ID] = def;

        SOUNDKITLOOKUP* lookup = s_soundKitLookup.Ptr(rec.m_name);

        if (!lookup) {
            lookup = s_soundKitLookup.New(rec.m_name, 0, 0);
        }

        lookup->m_soundKitId = rec.m_ID;
    }

    AddNewerSoundKits();
}

void SI2::InitZoneSoundOverrides() {
    char key[64];

    for (const WorldChunkSoundsRec& rec : g_table<WorldChunkSoundsRec>.Rows()) {
        SStrPrintf(key, sizeof(key), "%010d_%010d_%010d_%010d_%010d", rec.m_id, rec.m_chunkX, rec.m_chunkY, rec.m_subchunkX, rec.m_subchunkY);

        ZONESOUNDOVERRIDELOOKUP* lookup = s_zoneSoundOverrides.Ptr(key);

        if (!lookup) {
            lookup = s_zoneSoundOverrides.New(key, 0, 0);
        }

        lookup->m_zoneIntroMusicId = rec.m_zoneIntroMusicID;
        lookup->m_zoneMusicId = rec.m_zoneMusicID;
        lookup->m_soundAmbienceId = rec.m_soundAmbienceID;
        lookup->m_soundProviderPreferencesId = rec.m_soundProviderPreferencesID;
    }
}
