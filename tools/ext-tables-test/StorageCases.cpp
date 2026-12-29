#include <algorithm>
#include <chrono>
#include <cstring>
#include <string>
#include <thread>
#include <vector>
#include <windows.h>
#include "engine/blizzard-core/files/SFile2-Core.h"
#include "engine/blizzard-core/files/StorageFiles.h"
#include "engine/casc/Storage.h"
#include "game/ecs/Ecs.h"
#include "game/extensions/Common.h"
#include "game/world/map/CMap.h"
#include "tools/casc-test/BuiltStorage.h"
#include "tools/ext-tables-test/Checks.h"

namespace {

std::vector<uint8_t> Text(const char* text) {
    return std::vector<uint8_t>(text, text + strlen(text));
}

/// What `read` answers, with the bytes it gave.
std::string Read(const char* name, uint32_t flags = 0) {
    std::string bytes;
    const int result = ExtensionTables::g_files.read(name, flags, 1000, [](void* user, const void* data, uint32_t size) {
        static_cast<std::string*>(user)->assign(static_cast<const char*>(data), size);
    }, &bytes);
    return result == EXT_FILE_OK ? bytes : "answer " + std::to_string(result);
}

bool SafeOpen(const char* name) {
    SFileImpl* file = nullptr;
    const bool opened = CMap::SafeOpen(name, &file) != 0;
    CHECK(opened == (file != nullptr));

    if (file) {
        SFileCloseFile(file);
    }

    return opened;
}

} // namespace

void StorageCases() {
    Case("files: a storage with an archive that is cut, then one that another program holds");
    BuiltStorage built = BuildStorage(
        {
            { "World\\Whole.wmo", 1, Casc::LANGUAGE_ALL, Text("a whole building"), false, false },
            { "World\\Cut.wmo", 2, Casc::LANGUAGE_ALL, Text("a building that is cut"), false, false },
        },
        2, [](BuiltPart, std::vector<uint8_t>&) {});
    std::string held;

    for (auto& [place, bytes] : built.files) {
        if (place.first == Casc::SourceKind::Data && built.files.contains({ Casc::SourceKind::Index, place.second })) {
            if (std::ranges::search(bytes, Text("that is cut")).empty()) {
                const std::string name = place.second.Text();
                held = "storage\\tpr\\test\\data\\" + name.substr(0, 2) + "\\" + name.substr(2, 2) + "\\" + name;
            } else {
                bytes.resize(bytes.size() - 1);
            }
        }
    }

    WriteStorage(built, "storage");
    const std::string notFound = "answer " + std::to_string(EXT_FILE_NOT_FOUND);
    const std::string notRead = "answer " + std::to_string(EXT_FILE_NOT_READ);
    std::string error;
    CHECK(StorageFiles::Open("storage", "", "", error));
    StorageFiles::Mount(Casc::LANGUAGE_FR_FR, {});
    CHECK(Read("World\\Whole.wmo") == "a whole building" && SafeOpen("World\\Whole.wmo"));
    CHECK(Read("World\\None.wmo") == notFound && !ExtensionTables::g_files.exists("World\\None.wmo", 0));

    for (const uint32_t flags : { 0u, EXT_FILE_RAW, EXT_FILE_ARCHIVES, EXT_FILE_RAW | EXT_FILE_ARCHIVES }) {
        CHECK(Read("World\\Cut.wmo", flags) == notRead && ExtensionTables::g_files.exists("World\\Cut.wmo", flags));
    }

    // It comes back: the client would have ended here.
    CHECK(!SafeOpen("World\\Cut.wmo"));

    // Held for a moment, then for longer than it is waited for.
    CHECK(StorageFiles::Open("storage", "", "", error));
    StorageFiles::Mount(Casc::LANGUAGE_FR_FR, {});
    HANDLE holder = CreateFileA(held.c_str(), GENERIC_READ, 0, nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
    CHECK(holder != INVALID_HANDLE_VALUE);
    std::thread release([&] {
        Sleep(150);
        CloseHandle(holder);
    });
    CHECK(SafeOpen("World\\Whole.wmo"));
    release.join();

    CHECK(StorageFiles::Open("storage", "", "", error));
    StorageFiles::Mount(Casc::LANGUAGE_FR_FR, {});
    holder = CreateFileA(held.c_str(), GENERIC_READ, 0, nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
    CHECK(holder != INVALID_HANDLE_VALUE && !SafeOpen("World\\Whole.wmo") && Read("World\\Whole.wmo") == notRead);
    const auto start = std::chrono::steady_clock::now();

    for (int i = 0; i < 100; i++) {
        CHECK(!SafeOpen("World\\Whole.wmo"));
    }

    CHECK(std::chrono::steady_clock::now() - start < std::chrono::milliseconds(200));
    CloseHandle(holder);
    std::this_thread::sleep_for(2 * Casc::Storage::TRY_AGAIN);
    CHECK(Read("World\\Whole.wmo") == "a whole building");
    CHECK(!StorageFiles::Open("no storage", "", "", error) && !StorageFiles::IsOpen());
}
