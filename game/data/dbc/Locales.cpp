#include "game/data/dbc/Locales.h"
#include "engine/storm/storm.h"

const char* g_localeNames[NUM_DB_LOCALES] = { "deDE", "enGB", "enUS", "esES", "frFR", "koKR", "zhCN", "zhTW", "enCN", "enTW", "esMX", "ruRU" };

DB_LOCALE_INDEX LocaleNameToIndex(const char* locale) {
    for (int32_t i = 0; i < NUM_DB_LOCALES; i++) {
        if (!SStrCmpI(locale, g_localeNames[i], 4)) {
            return static_cast<DB_LOCALE_INDEX>(i);
        }
    }

    return DB_LOCALE_enUS;
}
