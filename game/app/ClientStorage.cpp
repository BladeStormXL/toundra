#include "game/app/ClientStorage.h"
#include <cstdio>
#include <string_view>
#include <vector>
#include "engine/blizzard-core/files/StorageFiles.h"
#include "engine/casc/Utf8Path.h"
#include "engine/console/ConsoleVar.h"
#include "engine/console/Types.h"

/// Made again when the build of the storage changes; it can be deleted at any time.
static const char CATALOGUE_FILE[] = "Cache\\Storage.catalogue";

static CVar* s_looseFolders;

static const char* TextOf(const CVar* setting) {
    return setting->m_stringValue.m_str ? setting->m_stringValue.m_str : "";
}

static CVar* RegisterSetting(const char* name, const char* help) {
    return CVar::Register(name, help, CVAR_FLAGS::CVAR_ARCHIVE, "", nullptr, CATEGORY_DEFAULT, false, nullptr, false);
}

bool ClientStorage::Open(std::string& error) {
    const CVar* const folder = RegisterSetting("storageFolder", "Folder of a CASC storage to read the files of the game from in place of the MPQ archives, empty for the archives - changes require restart to take effect");
    const CVar* const product = RegisterSetting("storageProduct", "Product of the storage, empty when it has only one - changes require restart to take effect");
    s_looseFolders = RegisterSetting("storageLooseFolders", "Folders with files that go before those of the storage, separated by ';', the first one first - changes require restart to take effect");

    if (!*TextOf(folder)) {
        return true;
    }

    std::string reason;

    if (!StorageFiles::Open(TextOf(folder), TextOf(product), CATALOGUE_FILE, reason)) {
        error = std::string("The files of the game cannot be read from the storage in\n\n") + Casc::TextOf(Casc::PathOf(TextOf(folder))) + "\n\n" + reason + "\n\nIts place is the setting storageFolder of WTF\\Config.wtf.";
        return false;
    }

    fprintf(stderr, "storage: %s\n", StorageFiles::Describe().c_str());
    return true;
}

void ClientStorage::Mount(const char* locale) {
    std::vector<std::string> folders;
    std::string_view rest = TextOf(s_looseFolders);

    while (!rest.empty()) {
        std::string_view folder = rest.substr(0, rest.find(';'));
        rest.remove_prefix(folder.size() < rest.size() ? folder.size() + 1 : folder.size());

        while (!folder.empty() && folder.front() == ' ') {
            folder.remove_prefix(1);
        }

        while (!folder.empty() && folder.back() == ' ') {
            folder.remove_suffix(1);
        }

        if (!folder.empty()) {
            folders.emplace_back(folder);
        }
    }

    StorageFiles::Mount(Casc::LanguageOf(locale), folders);
}
