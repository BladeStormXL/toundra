// The files of the game out of a storage and of loose folders (StorageFiles), through the functions of SFile the game calls.
#include <algorithm>
#include <chrono>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <string>
#include <thread>
#include <vector>
#include <windows.h>
#include "engine/blizzard-core/files/SFile2-Core.h"
#include "engine/blizzard-core/files/StorageFiles.h"
#include "engine/casc/Utf8Path.h"
#include "engine/storm/storm.h"
#include "tools/casc-test/BuiltStorage.h"

namespace {

int s_failed;

#define CHECK(condition) \
    do { \
        if (!(condition)) { \
            printf("StorageFiles, line %d: %s\n", __LINE__, #condition); \
            s_failed++; \
        } \
    } while (false)

const std::string FOLDER = "casc-test\\game";

std::vector<uint8_t> Bytes(std::string_view text) {
    return { text.begin(), text.end() };
}

/// The file as the game reads it; "(none)" when it cannot be opened, "(refused)" when it cannot be read.
std::string Read(FileKey name) {
    SFileImpl* file = nullptr;

    if (!SFile::OpenEx(nullptr, name, 0, &file)) {
        return "(none)";
    }

    std::string text(SFileGetFileSize(file, nullptr), '\0');
    uint32_t read = 0;
    const bool whole = SFileReadFile(file, text.data(), static_cast<uint32_t>(text.size()), &read, nullptr, 0) != 0;
    SFileCloseFile(file);
    return whole && read == text.size() ? text : "(refused)";
}

void WriteLoose(const std::string& path, std::string_view text) {
    std::filesystem::create_directories(std::filesystem::path(path).parent_path());
    std::ofstream(path, std::ios::binary) << text;
}

std::string ReadDisk(const std::filesystem::path& path) {
    std::ifstream in(path, std::ios::binary);
    return std::string(std::istreambuf_iterator<char>(in), {});
}

/// The file of the storage that has these bytes.
std::filesystem::path FileWith(const char* text) {
    for (const auto& entry : std::filesystem::recursive_directory_iterator(FOLDER + "\\www")) {
        if (entry.is_regular_file() && ReadDisk(entry.path()).find(text) != std::string::npos) {
            return entry.path();
        }
    }

    return {};
}

std::string ListFolder(const char* folder) {
    std::string names;
    const bool listed = SFile::ListFolder(folder, [](const char* name, bool isFolder, void* param) {
        *static_cast<std::string*>(param) += std::string(name) + (isFolder ? "\\ " : " ");
    }, &names);
    return listed ? names : "(none)";
}

std::string List(const char* prefix) {
    std::string names;
    StorageFiles::List(prefix, [](const char* name, void* param) -> int32_t {
        *static_cast<std::string*>(param) += std::string(name) + " ";
        return 1;
    }, &names);
    return names;
}

bool Open(uint32_t language, const std::vector<std::string>& loose) {
    std::string error;

    if (!StorageFiles::Open(FOLDER + "\\www", "", FOLDER + "\\list", error)) {
        printf("%s\n", error.c_str());
        return false;
    }

    StorageFiles::Mount(language, loose);
    return true;
}

void CheckPositions() {
    SFileImpl* file = nullptr;
    CHECK(SFile::OpenEx(nullptr, "world/LONG.txt", 0, &file));

    if (!file) {
        return;
    }

    char text[8] = {};
    uint32_t read = 0;
    CHECK(SFileGetFileSize(file, nullptr) == 10);
    CHECK(SFileReadFile(file, text, 4, &read, nullptr, 0) && read == 4 && !memcmp(text, "0123", 4));
    CHECK(SFileReadFile(file, text, 4, &read, nullptr, 0) && read == 4 && !memcmp(text, "4567", 4));
    // The end is told as for any other file: what is left, and no success.
    CHECK(!SFileReadFile(file, text, 4, &read, nullptr, 0) && read == 2 && !memcmp(text, "89", 2));
    CHECK(!SFileReadFile(file, text, 4, &read, nullptr, 0) && read == 0);
    CHECK(SFile::SetFilePointer(file, -3, nullptr, 2) == 7);
    CHECK(SFileReadFile(file, text, 3, &read, nullptr, 0) && !memcmp(text, "789", 3));
    CHECK(SFile::SetFilePointer(file, 1, nullptr, 0) == 1);
    CHECK(SFileReadFile(file, text, 1, &read, nullptr, 0) && text[0] == '1');
    CHECK(SFile::SetFilePointer(file, 100, nullptr, 0) == 100);
    CHECK(!SFileReadFile(file, text, 1, &read, nullptr, 0) && read == 0);
    SFileCloseFile(file);

    // Read whole when it is opened.
    CHECK(SFile::OpenEx(nullptr, "World\\Long.txt", 0x20000, &file));
    CHECK(file && file->m_data && !memcmp(file->m_data, "0123456789", 10));
    SFileCloseFile(file);

    void* data = nullptr;
    uint32_t size = 0;
    CHECK(SFileLoadFileEx(nullptr, "World\\Long.txt", &data, &size, 1, 0, nullptr) && size == 10 && !strcmp(static_cast<char*>(data), "0123456789"));
    SFile::Unload(data);
}

/// Of the four functions, for a name or a number.
bool Exists(FileKey name) {
    const bool found = SFile::FileExists(name) != 0;
    CHECK((SFile::FileExistsEx(name, 0) != 0) == found);
    CHECK((SFile::FileExistsInArchives(name) != 0) == found);
    CHECK((Read(name) != "(none)") == found);
    return found;
}

int32_t Rename(const char* name, char* other, uint32_t size) {
    if (_stricmp(name, "World\\Asked.txt")) {
        return 0;
    }

    snprintf(other, size, "World\\Long.txt");
    return 1;
}

int32_t Provide(const char* name, void (*write)(void* user, const void* bytes, uint32_t size), void* user) {
    if (_stricmp(name, "World\\Loose.txt") && strcmp(name, "103")) {
        return 0;
    }

    if (write) {
        write(user, "given", 5);
    }

    return 1;
}

/// The number the file has once it is open; 0 for none.
uint32_t OpenedNumber(FileKey name) {
    SFileImpl* file = nullptr;

    if (!SFile::OpenEx(nullptr, name, 0, &file)) {
        return 0;
    }

    const uint32_t number = file->m_number;
    SFileCloseFile(file);
    return number;
}

/// Which texts are numbers, and what is kept of both.
void CheckKeys() {
    CHECK(FileKey("1").GetNumber() == 1 && FileKey("4294967295").GetNumber() == 4294967295u && !FileKey("12345").GetName());
    CHECK(FileKey("fdid\\12345.blp").GetNumber() == 12345 && FileKey("FDID/12345.m2").GetNumber() == 12345);

    for (const char* name : { "0", "007", "4294967296", "99999999999999999999", "12345.blp", "+1", "-1", " 1", "1 ", "World\\12345", "fdid\\12345", "fdid\\.blp" }) {
        const FileKey file(name);
        CHECK(!file.IsNumber() && !file.IsEmpty() && !strcmp(file.GetName(), name) && !strcmp(FileText(file).Get(), name));
    }

    CHECK(FileKey().IsEmpty() && FileKey("").IsEmpty() && FileKey(static_cast<const char*>(nullptr)).IsEmpty() && FileKey(0u).IsEmpty());
    CHECK(!FileKey(static_cast<const char*>(nullptr)).GetName() && !*FileKey("").GetName());
    CHECK(!strcmp(FileText(FileKey(4294967295u)).Get(), "4294967295") && !*FileText(FileKey()).Get());
    const KeptFileKey number = FileKey("77"), name = FileKey("World\\Long.txt");
    CHECK(number == KeptFileKey(FileKey(77)) && !(number == name) && number.GetText() == "77" && name.GetText() == "World\\Long.txt" && KeptFileKey().IsEmpty());
    CHECK(static_cast<FileKey>(number).GetNumber() == 77 && !strcmp(static_cast<FileKey>(name).GetName(), "World\\Long.txt"));
}

void Seal(const std::vector<BuiltFile>& files) {
    std::error_code failed;
    std::filesystem::remove_all(FOLDER + "\\www", failed);
    WriteStorage(BuildStorage(files, 2, [](BuiltPart, std::vector<uint8_t>&) {}), FOLDER + "\\www");
}

} // namespace

int CheckStorageFiles() {
    std::string list;
    std::vector<BuiltFile> files = {
        { "World\\Long.txt", 100, Casc::LANGUAGE_ALL, Bytes("0123456789"), false, true, 4 },
        { "World\\Loose.txt", 101, Casc::LANGUAGE_ALL, Bytes("stored") },
        { "World\\Deep\\In.txt", 102, Casc::LANGUAGE_ALL, Bytes("deep") },
        { "Interface\\FrameXML\\Code.lua", 103, Casc::LANGUAGE_ALL, Bytes("stored code") },
        { "component.wow-frFR.txt", 104, Casc::LANGUAGE_FR_FR, Bytes("french") },
        { "component.wow-enUS.txt", 105, Casc::LANGUAGE_EN_US, Bytes("english") },
        { "World\\Table.db2", 106, Casc::LANGUAGE_FR_FR, Bytes("french table") },
        { "World\\Table.db2", 106, Casc::LANGUAGE_EN_US, Bytes("english table") },
        { "", 189000, Casc::LANGUAGE_ALL, Bytes("a number") },
        { "World\\Harmed.txt", 107, Casc::LANGUAGE_ALL, Bytes("harmed harmed harmed"), true, false },
    };

    for (const BuiltFile& file : files) {
        list += file.name.empty() || list.find(file.name) != std::string::npos ? "" : file.name + "\r\n";
    }

    files.push_back({ "(listfile)", 108, Casc::LANGUAGE_ALL, Bytes(list + "World\\Not there.txt") });
    std::filesystem::create_directories(FOLDER);
    Seal(files);
    SFile::Initialize();
    SFile::SetBasePath(std::filesystem::current_path().string().c_str());
    SFile::DisableSFileCheckDisk();
    SFile::EnableDirectAccess(0);

    CheckKeys();

    // ---- Nothing before a storage is there, nor before it is mounted.
    CHECK(!Exists("World\\Long.txt") && !StorageFiles::IsOpen() && ListFolder("World") == "(none)");
    std::string error;
    CHECK(!StorageFiles::Open("casc-test\\nothing", "", "", error) && !error.empty() && !StorageFiles::IsOpen());
    CHECK(StorageFiles::Open(FOLDER + "\\www", "", FOLDER + "\\list", error) && StorageFiles::IsOpen() && std::filesystem::exists(FOLDER + "\\list"));
    CHECK(StorageFiles::GetLanguages() == (Casc::LANGUAGE_FR_FR | Casc::LANGUAGE_EN_US));
    CHECK(!Exists("World\\Long.txt") && !StorageFiles::IsMounted() && ListFolder("World") == "(none)" && ListFolder("") == "(none)");

    // ---- One language, no loose folder.
    CHECK(Open(Casc::LANGUAGE_FR_FR, {}));
    CHECK(Exists("World\\Long.txt") && Exists("world/long.TXT") && !Exists("World\\Not there.txt") && !Exists("World"));
    CheckPositions();
    CHECK(Read("World\\Loose.txt") == "stored" && Read("Interface\\FrameXML\\Code.lua") == "stored code");
    CHECK(Exists("component.wow-frFR.txt") && !Exists("component.wow-enUS.txt"));
    CHECK(Read("World\\Table.db2") == "french table");
    CHECK(Read("fdid\\189000.blp") == "a number" && Read("FDID/189000.m2") == "a number" && Read("fdid\\100.txt") == "0123456789");
    CHECK(!Exists("fdid\\189001.blp") && !Exists("fdid\\189000") && !Exists("fdid\\.blp") && !Exists("fdid\\105.txt") && !Exists("fdid\\99999999999999.blp") && !Exists("fdid\\-1.blp"));
    CHECK(Read("189000") == "a number" && Read(FileKey(189000)) == "a number" && Read("100") == "0123456789" && !Exists("189001") && !Exists("105") && !Exists("0189000"));
    CHECK(OpenedNumber("World\\Long.txt") == 100 && OpenedNumber("100") == 100 && OpenedNumber(FileKey(189000)) == 189000);
    CHECK(SFile::Identify("world/long.txt").number == 100 && !SFile::Identify("World\\Not there.txt").number && !strcmp(SFile::Identify("World\\Long.txt").name, "World\\Long.txt"));
    CHECK(SFile::Identify(FileKey(100)).number == 100 && !SFile::Identify(FileKey(100)).name);
    // The list of names tells the name of a number, but for one of another language or without a name.
    CHECK(SFile::NameOf(FileKey(100)) == "World\\Long.txt" && SFile::NameOf(FileKey(107)) == "World\\Harmed.txt" && SFile::NameOf("world/x.y") == "world/x.y");
    CHECK(SFile::NameOf(FileKey(189000)).empty() && SFile::NameOf(FileKey(105)).empty() && SFile::NameOf(FileKey(99)).empty() && SFile::NameOf(FileKey()).empty());
    CHECK(ListFolder("World") == "Deep\\ Harmed.txt Long.txt Loose.txt Table.db2 ");
    CHECK(ListFolder("") == "component.wow-frFR.txt Interface\\ World\\ ");
    CHECK(ListFolder("Nowhere").empty());
    CHECK(List("world\\d") == "World\\Deep\\In.txt ");

    // ---- What is asked of the archives only, and the two functions of an extension.
    CHECK(!SFile::SetArchivesOnly(true));
    CHECK(Read("World\\Loose.txt") == "stored" && !Exists("..\\casc-test\\game\\list") && !Exists("\\World\\Long.txt"));
    SFile::SetArchivesOnly(false);
    SFile::SetNameResolver(Rename);
    SFile::SetFileProvider(Provide);
    CHECK(Read("World\\Asked.txt") == "0123456789" && Read("World\\Loose.txt") == "given");
    // Both are given the digits. What a function gives has no number.
    CHECK(Read(FileKey(103)) == "given" && Read(FileKey(100)) == "0123456789" && !OpenedNumber("World\\Loose.txt"));
    CHECK(SFile::Identify("World\\Asked.txt").number == 100 && !SFile::Identify("World\\Loose.txt").number);
    SFile::SetArchivesOnly(true);
    CHECK(Read("World\\Asked.txt") == "0123456789" && Read("World\\Loose.txt") == "stored");
    SFile::SetArchivesOnly(false);
    SFile::SetNameResolver(nullptr);
    SFile::SetFileProvider(nullptr);
    CHECK(!Exists("World\\Asked.txt"));

    // ---- Loose folders, the first one first.
    WriteLoose(FOLDER + "\\one\\World\\Loose.txt", "from one");
    WriteLoose(FOLDER + "\\two\\World\\Loose.txt", "from two");
    WriteLoose(FOLDER + "\\two\\World\\New.txt", "new");
    WriteLoose(FOLDER + "\\two\\Interface\\FrameXML\\Code.lua", "loose code");
    WriteLoose(FOLDER + "\\two\\fdid\\189000.blp", "loose number");
    WriteLoose(FOLDER + "\\outside.txt", "outside");
    CHECK(Open(Casc::LANGUAGE_EN_US, { FOLDER + "\\one", FOLDER + "\\two\\", FOLDER + "\\not there" }));
    CHECK(Read("World\\Loose.txt") == "from one" && Read("World\\New.txt") == "new" && Read("world/new.txt") == "new");
    CHECK(Read("Interface\\FrameXML\\Code.lua") == "loose code");
    // A loose file is found both ways when the storage has a name for the number, or when it lies there as the number.
    CHECK(Read("fdid\\189000.blp") == "loose number" && Read("fdid\\189000.m2") == "loose number" && Read("189000") == "loose number");
    CHECK(Read("101") == "from one" && OpenedNumber("World\\Loose.txt") == 101 && !OpenedNumber("World\\New.txt"));
    // One whose whole name is a number is not reached.
    WriteLoose(FOLDER + "\\two\\12345", "digits");
    CHECK(!Exists("12345"));
    CHECK(!Exists("..\\outside.txt") && !Exists("World\\..\\..\\outside.txt"));
    CHECK(Read("World\\Table.db2") == "english table" && Exists("component.wow-enUS.txt") && !Exists("component.wow-frFR.txt"));
    CHECK(ListFolder("World") == "Deep\\ Harmed.txt Long.txt Loose.txt New.txt Table.db2 ");
    CHECK(List("World\\L") == "World\\Loose.txt World\\Long.txt ");
    CHECK(SFile::SetArchivesOnly(true) == false && Read("World\\New.txt") == "new");
    SFile::SetArchivesOnly(false);

    // A file put in a loose folder while the game runs is found.
    WriteLoose(FOLDER + "\\one\\World\\Late.txt", "late");
    std::this_thread::sleep_for(std::chrono::milliseconds(300));
    CHECK(Read("World\\Late.txt") == "late");

    // ---- A damaged file: it is there, its read is refused, and the others go on.
    const std::filesystem::path stored = FileWith("harmed harmed");
    std::string bytes = ReadDisk(stored);
    bytes[bytes.find("harmed harmed")] = 'H';
    WriteLoose(stored.string(), bytes);
    CHECK(Open(Casc::LANGUAGE_EN_US, {}));
    CHECK(Read("World\\Harmed.txt") == "(refused)" && Read("World\\Long.txt") == "0123456789");

    // ---- One whose bytes are not there, or not all: nobody takes memory for the size it is said to have.
    WriteLoose(stored.string(), bytes.substr(0, bytes.size() - 1));
    CHECK(SFile::FileExists("World\\Harmed.txt") && Read("World\\Harmed.txt") == "(none)" && SFile::WasUnreadable() && SErrGetLastError() == STORM_ERROR_FILE_CORRUPTED);
    CHECK(Read("World\\Not there.txt") == "(none)" && !SFile::WasUnreadable() && SErrGetLastError() == STORM_ERROR_FILE_NOT_FOUND);
    CHECK(Read("World\\Long.txt") == "0123456789");
    std::filesystem::remove(stored);
    CHECK(Read("World\\Harmed.txt") == "(none)" && SFile::WasUnreadable());
    bytes[bytes.find("Harmed harmed")] = 'h';
    WriteLoose(stored.string(), bytes);
    CHECK(Read("World\\Harmed.txt") == "harmed harmed harmed");

    // ---- A file another program holds: waited for when it is for a moment, and once when it is for longer.
    {
        const auto hold = [&] { return CreateFileW(stored.c_str(), GENERIC_READ, 0, nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr); };
        HANDLE held = hold();
        CHECK(held != INVALID_HANDLE_VALUE);
        std::thread release([&] {
            std::this_thread::sleep_for(std::chrono::milliseconds(120));
            CloseHandle(held);
        });
        CHECK(Read("World\\Harmed.txt") == "harmed harmed harmed");
        release.join();
        held = hold();
        const auto start = std::chrono::steady_clock::now();

        for (uint32_t i = 0; i < 50; i++) {
            CHECK(Read("World\\Harmed.txt") == "(none)" && SFile::WasUnreadable());
        }

        CHECK(std::chrono::steady_clock::now() - start < std::chrono::milliseconds(600));
        CloseHandle(held);
        CHECK(Read("World\\Harmed.txt") == "harmed harmed harmed");

        const std::filesystem::path loose = FOLDER + "\\one\\World\\Loose.txt";
        CHECK(Open(Casc::LANGUAGE_EN_US, { FOLDER + "\\one" }));
        held = CreateFileW(loose.c_str(), GENERIC_READ, 0, nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
        CHECK(held != INVALID_HANDLE_VALUE && Read("World\\Loose.txt") == "(none)" && SFile::WasUnreadable());
        CloseHandle(held);
    }

    // ---- A path with an accent, in the code page of the system or in UTF-8; and one that is not there.
    const std::string plain = FOLDER + "\\\xE9t\xE9";
    const std::filesystem::path accent = Casc::PathOf(plain);
    CHECK(Casc::PathOf(Casc::TextOf(accent)) == accent && Casc::PathOf("").empty() && Casc::TextOf({}).empty());
    std::filesystem::create_directories(accent / "loose");
    std::filesystem::copy(FOLDER + "\\www", accent / "www", std::filesystem::copy_options::recursive);
    std::ofstream(accent / "loose" / "Accent.txt", std::ios::binary) << "accent";

    for (const std::string& folder : { plain, Casc::TextOf(accent) }) {
        CHECK(StorageFiles::Open(folder + "\\www", "", folder + "\\list", error) && std::filesystem::exists(accent / "list"));
        StorageFiles::Mount(Casc::LANGUAGE_EN_US, { folder + "\\loose" });
        CHECK(Read("World\\Long.txt") == "0123456789" && Read("Accent.txt") == "accent");
        CHECK(!StorageFiles::Open(folder + "\\nothing", "", "", error) && error.find(Casc::TextOf(accent.filename())) != std::string::npos);
    }

    CHECK(Open(Casc::LANGUAGE_EN_US, {}));
    // One that cannot be opened leaves nothing of the one before.
    CHECK(!StorageFiles::Open("casc-test\\nothing", "", "", error) && !StorageFiles::IsOpen() && !Exists("World\\Long.txt"));
    return s_failed;
}
