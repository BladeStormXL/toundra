#include "game/app/ClientStorage.h"
#include <algorithm>
#include <atomic>
#include <chrono>
#include <condition_variable>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <memory>
#include <mutex>
#include <numeric>
#include <optional>
#include <string_view>
#include <system_error>
#include <thread>
#include <utility>
#include <vector>
#include "engine/casc/Utf8Path.h"
#include "engine/casc/download/ServerSource.h"
#include "engine/console/ConsoleVar.h"
#include "engine/console/IConsole.h"
#include "engine/console/Types.h"
#include "engine/core/files/SFile2-Core.h"
#include "engine/core/files/StorageFiles.h"
#include "engine/event/Event.h"
#include "engine/platform/ChoiceDialog.h"
#include "engine/platform/Gui.h"
#include "engine/platform/StartWindow.h"
#include "engine/services/AsyncFile.h"
#include "game/app/Client.h"
#include "game/app/DownloadScript.h"
#include "game/app/FirstFiles.h"
#include "game/app/ServerFile.h"
#include "game/app/ServerPrograms.h"
#include "game/app/StorageTexts.h"
#include "game/data/dbc/Locales.h"
#include "game/entities/manager/ObjectMgrClient.h"
#include "game/entities/players/Player.h"
#include "game/ui/chat/ChatFrame.h"
#include "GameVersion.h"

using namespace std::chrono_literals;
using Clock = std::chrono::steady_clock;

/// Made again when the build of the storage changes; it can be deleted at any time.
static const char CATALOGUE_FILE[] = "Cache\\Storage.catalogue";
/// The one the tools that make a storage give it, unless they are told another one.
static const char USUAL_PRODUCT[] = "wow_335";

/// In KB for each second; far below the least a server is taken for silent.
static constexpr CVarLimits SPEEDS = CVarLimits::Whole(64, 1'000'000).OrZero();
/// In GB.
static constexpr CVarLimits SIZES = CVarLimits::Whole(1, 2000).OrZero();

/// The speed of the first moments says nothing of the time it all takes.
static constexpr Clock::duration UNSURE = 4s;
/// After this long without a byte the window says that the server is silent. The download itself is more patient.
static constexpr Clock::duration SILENCE = 5s;
/// After this long without an obstacle it is said again.
static constexpr Clock::duration OBSTACLE_OVER = 60s;

namespace {

/** What `storageDownload` says. */
enum class DownloadMode : int32_t {
    WhenRead, ///< the game as soon as possible, then only what it reads
    InPlay, ///< the same, and all the rest while it is played
    BeforeStart, ///< everything, then the game
};

/** What a server and a download are to the client, from ReadSettings on. */
struct State {
    CVar* folder;
    CVar* product;
    CVar* looseFolders;
    CVar* address;
    CVar* download;
    CVar* speedLimit;
    CVar* sizeLimit;
    CVar* key;
    CVar* extensions;

    // For scripts to read.
    CVar* state;
    CVar* languages;
    CVar* done;
    CVar* total;
    CVar* speed;

    /// Null without a server, or before it was opened. The storage owns them, and the storage stays until the process ends.
    Casc::ServerSource* server = nullptr;
    const Casc::Storage* storage = nullptr;
    std::filesystem::path store;
    /// The bytes the store leaves to the player.
    uint64_t keepFree = 0;

    std::shared_ptr<Casc::FileGroup> programs;
    std::shared_ptr<Casc::FileGroup> start;
    /// All the others, when the player wants them; the lock is for it.
    std::shared_ptr<Casc::FileGroup> rest;
    std::mutex restLock;

    /// Shows in the window how it goes, while the main thread waits or prepares the programs.
    std::jthread watcher;
    /// Of the language of the window: only the main thread looks for a setting.
    const StorageTexts* texts = nullptr;
    // Of the watcher: when it began, and how much had come when it last grew.
    Clock::time_point watchedFrom;
    Clock::time_point receivedAt;
    uint64_t received = 0;
    /// Goes through the list of all the files.
    std::jthread planner;
    std::atomic<bool> isPlanning = false;
    /// The bytes of all the others when the disk has no room for them: they do not come then. 0 when it has, or nobody knows.
    std::atomic<uint64_t> restNeeds = 0;
    /// All the others are still to be planned: the planner may be at the end of what it did before.
    bool isRestAsked = false;
    bool isNoRoomTold = false;

    // Of the main thread while it waits for a file.
    std::thread::id mainThread;
    Clock::time_point nextLook;
    bool isClosing = false;

    // What Tick saw last.
    Clock::time_point nextTick;
    std::string lastTrouble;
    int32_t lastMode = 0;
    int32_t lastSpeedLimit = 0;
    int32_t lastSizeLimit = 0;
    ClientStorage::Obstacle told = ClientStorage::Obstacle::None;
    /// When it was last so.
    Clock::time_point toldTime;
};

} // namespace

/// Never destroyed: the client may end while its threads run.
static State& s_state = *new State;

static const char* TextOf(const CVar* setting) {
    return setting->m_stringValue.m_str ? setting->m_stringValue.m_str : "";
}

static CVar* RegisterSetting(const char* name, const char* help, const char* value = "", const std::optional<CVarLimits>& limits = std::nullopt) {
    return CVar::Register(name, help, CVAR_FLAGS::CVAR_ARCHIVE, value, nullptr, CATEGORY_DEFAULT, false, nullptr, false, limits);
}

/// One the client sets and a script reads. It has no line in the file of the settings.
static CVar* RegisterAnswer(const char* name, const char* help, const char* value, const std::optional<CVarLimits>& limits = std::nullopt) {
    CVar* const answer = CVar::Register(name, help, CVAR_FLAGS::CVAR_NONE, value, nullptr, CATEGORY_DEFAULT, false, nullptr, false, limits);
    answer->m_flags &= ~CVAR_FLAGS::CVAR_ARCHIVE;
    answer->SetReadOnly(true);
    return answer;
}

static void SetAnswer(CVar* answer, const std::string& value) {
    if (value != TextOf(answer)) {
        answer->SetReadOnly(false);
        answer->Set(value.c_str(), true, false, false, false);
        answer->SetReadOnly(true);
    }
}

static const StorageTexts& Texts() {
    s_state.texts = &StorageTexts::Of(TextOf(CVar::Lookup("locale")));
    return *s_state.texts;
}

StartWindow& ClientStorage::GetWindow() {
    static StartWindow& window = *new StartWindow(CLIENT_NAME);
    return window;
}

void ClientStorage::ReadSettings() {
    ServerFile::Read();
    s_state.product = CVar::Lookup("storageProduct");
    s_state.address = CVar::Lookup("storageAddress");
    s_state.key = CVar::Lookup("storageKey");
    s_state.folder = RegisterSetting("storageFolder", "Folder of a CASC storage to read the files of the game from in place of the MPQ archives, empty for storageAddress - changes require restart to take effect");
    s_state.looseFolders = RegisterSetting("storageLooseFolders", "Folders with files that go before those of the storage, separated by ';', the first one first - changes require restart to take effect");
    s_state.download = RegisterSetting("storageDownload", "What is downloaded of the files the game does not need to start: 0 those it reads, 1 all of them while it is played, 2 all of them before it starts", "0", CVarLimits::Whole(0, 2));
    s_state.speedLimit = RegisterSetting("storageSpeedLimit", "Most KB downloaded each second, from 64 to 1000000, 0 for no limit", "0", SPEEDS);
    s_state.sizeLimit = RegisterSetting("storageSizeLimit", "Most GB the downloaded files may take, up to 2000, 0 for no limit; past it only what the game reads is downloaded", "0", SIZES);
    s_state.extensions = RegisterSetting("storageExtensions", "Whether the extensions come from the server of the files: 1 yes, 0 the folder Extensions and WarcraftXL64.dll are left to the player - changes require restart to take effect", "1", CVarLimits::Whole(0, 1));
    s_state.state = RegisterAnswer("storageState", "How the download of the game's files goes: 0 they come from no server, 1 nothing is to come, 2 files are coming, 3 the server does not answer, 4 the disk has no room for them", "0", CVarLimits::Whole(0, 4));
    s_state.languages = RegisterAnswer("storageLanguages", "The languages the server has the game in, with a space between them: each is a value for the setting locale", "");
    // Measured, so without a most value.
    s_state.done = RegisterAnswer("storageDone", "MB of storageTotal that came", "0");
    s_state.total = RegisterAnswer("storageTotal", "MB of the files that are downloaded while the game is played", "0");
    s_state.speed = RegisterAnswer("storageSpeed", "KB downloaded each second", "0");
}

bool ClientStorage::HasServer() {
    return !*TextOf(s_state.folder) && *TextOf(s_state.address);
}

bool ClientStorage::UsesArchives() {
    return !*TextOf(s_state.folder) && !*TextOf(s_state.address);
}

static DownloadMode Mode() {
    return static_cast<DownloadMode>(s_state.download->m_intValue);
}

static uint64_t SpeedLimit() {
    return static_cast<uint64_t>(s_state.speedLimit->m_intValue) << 10;
}

/// In bytes; 0 for none.
static uint64_t SizeLimit() {
    return static_cast<uint64_t>(s_state.sizeLimit->m_intValue) << 30;
}

/// The address as people read it.
static std::string AddressText() {
    Casc::ServerAddress address;
    std::string error;

    if (!Casc::ServerAddress::Parse(TextOf(s_state.address), address, error)) {
        return TextOf(s_state.address);
    }

    const std::string text = address.Text();
    return text.starts_with("https://") ? text.substr(8) : text;
}

// ---- The window

/// Whether a group is still to come. Null, or without a piece, for one that was not started.
static bool IsComing(const std::shared_ptr<Casc::FileGroup>& group) {
    return group && group->GetPieces() && !group->HasEnded();
}

static std::shared_ptr<Casc::FileGroup> GetRest() {
    const std::scoped_lock lock(s_state.restLock);
    return s_state.rest;
}

/// Calls `look` again and again until it is stopped.
static void Watch(void (*look)()) {
    Texts();
    s_state.watchedFrom = s_state.receivedAt = Clock::now();
    s_state.watcher = std::jthread([look](const std::stop_token& stop) {
        std::mutex lock;
        std::condition_variable_any woken;
        std::unique_lock held(lock);

        do {
            look();
        } while (!woken.wait_for(held, stop, 100ms, [&stop] { return stop.stop_requested(); }));
    });
}

static void EndWatch() {
    // The assignment stops the one that runs and waits for its end.
    s_state.watcher = {};
}

/// While the lists of the storage are had.
static void LookAtOpening() {
    StartWindow& window = ClientStorage::GetWindow();
    const StorageTexts& texts = *s_state.texts;
    const uint64_t received = s_state.server->GetStatus().bytesReceived;

    if (window.Cancelled()) {
        s_state.server->Stop();
    }

    window.ShowDownload({ .text = received ? StorageTexts::Fill(texts.list, { texts.Size(received) }) : std::string(texts.looking) });
}

static void LookAtDownload() {
    StartWindow& window = ClientStorage::GetWindow();
    const StorageTexts& texts = *s_state.texts;
    const std::shared_ptr<Casc::FileGroup> rest = GetRest();
    const bool isReady = !IsComing(s_state.programs) && !IsComing(s_state.start);

    if (window.Cancelled() && !isReady) {
        s_state.server->Stop();
    }

    StartWindow::Work work;

    for (const std::shared_ptr<Casc::FileGroup>& group : { s_state.programs, s_state.start, rest }) {
        work.done += group ? group->GetBytesDone() : 0;
        work.total += group ? group->GetBytes() : 0;
    }

    if (!isReady || IsComing(rest)) {
        const Casc::DownloadStatus status = s_state.server->GetStatus();
        const Clock::time_point now = Clock::now();

        if (std::exchange(s_state.received, status.bytesReceived) != status.bytesReceived) {
            s_state.receivedAt = now;
        }

        const std::string done = texts.Size(work.done);
        const std::string total = texts.Size(work.total);
        std::string amount;

        if (status.state == Casc::DownloadState::DiskFull) {
            // Not GetRoom: it does not say how far the disk is below what the store leaves free.
            std::error_code failed;
            const std::filesystem::space_info disk = std::filesystem::space(s_state.store, failed);
            const uint64_t needed = work.total - work.done + s_state.keepFree;
            const uint64_t free = failed ? 0 : disk.available;
            // With enough of it the download is about to go on.
            amount = needed > free ? StorageTexts::Fill(texts.full, { done, total, texts.Size(needed - free) }) : StorageTexts::Fill(texts.amount, { done, total });
        } else if (status.state == Casc::DownloadState::Unreachable || now - s_state.receivedAt > SILENCE) {
            amount = StorageTexts::Fill(texts.silent, { done, total });
        } else if (status.bytesPerSecond && now - s_state.watchedFrom > UNSURE) {
            amount = StorageTexts::Fill(texts.amountAndTime, { done, total, texts.Size(status.bytesPerSecond), texts.Time((work.total - work.done) / status.bytesPerSecond) });
        } else {
            amount = StorageTexts::Fill(texts.amount, { done, total });
        }

        work.text = StorageTexts::Fill(isReady ? texts.rest : texts.start, { amount });
    }

    window.SetCancelLabel(std::string(isReady ? texts.play : texts.stop));
    window.ShowDownload(std::move(work));
}

static void Tell(const std::string& text) {
    OsGuiMessageBox(nullptr, OSGUI_MESSAGE_STYLE_OK, text.c_str(), CLIENT_NAME);
}

// ---- The start

/// What is kept of the server, but its files.
static std::filesystem::path ServerFolder() {
    return Casc::PathOf(s_state.server->GetCataloguePath()).parent_path();
}

static bool OpenFolder(std::string& error) {
    std::string reason;

    if (!StorageFiles::Open(TextOf(s_state.folder), TextOf(s_state.product), CATALOGUE_FILE, reason)) {
        error = std::string("The files of the game cannot be read from the storage in\n\n") + Casc::TextOf(Casc::PathOf(TextOf(s_state.folder))) + "\n\n" + reason + "\n\nIts place is the setting storageFolder of WTF\\Config.wtf.";
        return false;
    }

    return true;
}

/// Called by each thread that waits for a file. Meanwhile the main one takes no message of its window, but behind a loading screen: a player
/// who closes it does not wait on.
static bool GoesOnWaiting() {
    const Clock::time_point now = Clock::now();

    if (std::this_thread::get_id() != s_state.mainThread || now < s_state.nextLook) {
        return true;
    }

    s_state.nextLook = now + 50ms;

    if (!s_state.isClosing && (EventIsClosing() || OsGuiIsCloseAsked())) {
        s_state.isClosing = true;
        s_state.server->Stop();
    }

    return !s_state.isClosing;
}

static bool OpenServer(std::string& error) {
    s_state.store = Casc::PathOf(SFile::m_basePath) / "Data";
    Casc::ServerOptions options;
    options.address = TextOf(s_state.address);
    options.product = *TextOf(s_state.product) ? TextOf(s_state.product) : USUAL_PRODUCT;
    options.store.folder = s_state.store;
    options.goesOn = GoesOnWaiting;
    s_state.mainThread = std::this_thread::get_id();

#ifdef TOUNDRA_DEBUG_FEATURES
    // Debug feature: the environment variable WOW_STORAGE_KEEP_FREE gives the MB left free on the disk, to see a full one.
    if (const char* const asked = getenv("WOW_STORAGE_KEEP_FREE"); asked && atoi(asked) > 0) {
        options.store.keepFree = static_cast<uint64_t>(atoi(asked)) << 20;
    }
#endif

    s_state.keepFree = options.store.keepFree;
    auto source = std::make_unique<Casc::ServerSource>(std::move(options));
    s_state.server = source.get();
    s_state.lastSpeedLimit = s_state.speedLimit->m_intValue;
    s_state.server->SetLimit(SpeedLimit());
    auto storage = std::make_unique<Casc::Storage>(std::move(source));
    StartWindow& window = ClientStorage::GetWindow();
    window.SetCancelLabel(std::string(Texts().stop));
    std::string reason;
    Watch(LookAtOpening);
    const bool isOpen = storage->Open(s_state.server->GetCataloguePath(), reason);
    EndWatch();

    if (window.Cancelled()) {
        s_state.server = nullptr;
        return false;
    }

    if (!isOpen) {
        if (const std::string trouble = s_state.server->GetTrouble(); !trouble.empty() && reason.find(trouble) == std::string::npos) {
            reason += " (" + trouble + ")";
        }

        s_state.server = nullptr;
        window.Close();
        error = StorageTexts::Fill(Texts().notOpened, { AddressText(), reason });
        return false;
    }

    s_state.storage = storage.get();
    StorageFiles::Take(std::move(storage), s_state.server);

    if (const uint64_t bytes = s_state.server->GetGivenBack()) {
        fprintf(stderr, "storage: %llu MB of files the server no longer has are gone from the disk\n", static_cast<unsigned long long>(bytes >> 20));
    }

    s_state.server->StartCleaning({}, [](uint64_t emptied, const std::string& reason) {
        if (emptied) {
            fprintf(stderr, "storage: %llu MB of files the server no longer has go at the next start\n", static_cast<unsigned long long>(emptied >> 20));
        }

        if (!reason.empty()) {
            fprintf(stderr, "storage: files the server no longer has stay for now: %s\n", reason.c_str());
        }
    });
    // The main thread also waits for files that others read.
    AsyncFileReadSetWaitCallback([] { GoesOnWaiting(); });
    return true;
}

bool ClientStorage::Open(std::string& error) {
    if (ClientStorage::UsesArchives()) {
        if (!CheckDataFilesExist()) {
            error = StorageTexts::Fill(Texts().noFiles, { SFile::m_basePath });
            return false;
        }

        return true;
    }

    if (!(ClientStorage::HasServer() ? OpenServer(error) : OpenFolder(error))) {
        return false;
    }

    std::string languages;

    for (const char* const locale : g_localeNames) {
        if (StorageFiles::GetLanguages() & Casc::LanguageOf(locale)) {
            languages += (languages.empty() ? "" : " ") + std::string(locale);
        }
    }

    SetAnswer(s_state.languages, languages);
    fprintf(stderr, "storage: %s\n", StorageFiles::Describe().c_str());
    return true;
}

bool ClientStorage::BringPrograms(std::string& error) {
    const bool isTheirs = !s_state.extensions->m_intValue;
    Casc::ServerAddress address;
    std::string refusal;

    if (isTheirs || !s_state.server || !Casc::ServerAddress::Parse(TextOf(s_state.address), address, refusal)) {
        return ServerPrograms::FinishChange(Texts(), isTheirs, error);
    }

    const ServerPrograms::Origin origin = { *s_state.server, *s_state.storage, address.host, AddressText(), TextOf(s_state.key), ServerFolder() };
    const bool isRight = ServerPrograms::Bring(origin, Texts(), error);

    if (!error.empty()) {
        ClientStorage::GetWindow().Close();
    }

    return isRight;
}

const char* ClientStorage::ChooseLanguage(const char* wanted) {
    const uint32_t languages = StorageFiles::GetLanguages();
    const auto has = [languages](const char* locale) { return (languages & Casc::LanguageOf(locale)) != 0; };

    for (const char* const locale : { wanted, "enUS" }) {
        if (has(locale)) {
            return locale;
        }
    }

    const auto first = std::ranges::find_if(g_localeNames, has);
    return first != std::end(g_localeNames) ? *first : wanted;
}

void ClientStorage::Mount(const char* locale) {
    std::vector<std::string> folders;
    std::string_view rest = TextOf(s_state.looseFolders);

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

/// What the downloaded files take, of all servers.
static uint64_t StoreSize() {
    uint64_t size = 0;
    std::error_code failed;

    for (std::filesystem::directory_iterator it(s_state.store, failed), end; !failed && it != end; it.increment(failed)) {
        std::error_code unknown;

        if (Casc::PieceStore::IsOwnFile(it->path()) && it->is_regular_file(unknown)) {
            size += it->file_size(unknown);
        }
    }

    return size;
}

namespace {

/** The files of the storage by what they are for, none of them asked for yet. */
struct Plan {
    std::shared_ptr<Casc::FileGroup> programs;
    std::shared_ptr<Casc::FileGroup> start;
    std::shared_ptr<Casc::FileGroup> rest;
    /// Of the programs that are not here, once they are unpacked.
    uint64_t programBytes = 0;
    /// Of all the files, here or not, whatever the limit.
    uint64_t gameBytes = 0;

    Plan(uint32_t language, bool hasRest, uint64_t limit, const std::stop_token& stop = {});
};

} // namespace

/// Each piece once: some files have two names.
static uint64_t SizeOf(std::vector<Casc::WantedPiece> pieces) {
    std::ranges::sort(pieces, {}, &Casc::WantedPiece::id);
    const auto twice = std::ranges::unique(pieces, {}, &Casc::WantedPiece::id);
    return std::accumulate(pieces.begin(), twice.begin(), uint64_t(0), [](uint64_t sum, const Casc::WantedPiece& piece) { return sum + piece.size; });
}

/// @param limit  what the store may take, for the rest; 0: anything
/// @param stop   ends it early; nobody uses the plan then
Plan::Plan(uint32_t language, bool hasRest, uint64_t limit, const std::stop_token& stop) {
    using FirstFiles::Part;
    Casc::FileList lists[] = { { *s_state.storage, language }, { *s_state.storage, language }, { *s_state.storage, language } };
    Casc::FileList all(*s_state.storage, language);
    uint64_t size = limit ? StoreSize() : 0;
    std::vector<Casc::CatalogueEntry> last;

    StorageFiles::EachStored([&](const std::string& name, const Casc::CatalogueEntry& entry) {
        all.Add(entry);

        if (s_state.storage->IsHere(entry)) {
            return !stop.stop_requested();
        }

        const Part part = FirstFiles::PartOf(name);

        if (part == Part::Rest) {
            if (hasRest) {
                last.push_back(entry);
            }

            return !stop.stop_requested();
        }

        lists[static_cast<size_t>(part)].Add(entry);
        size += entry.packedSize;
        this->programBytes += part == Part::Programs ? entry.size : 0;
        return !stop.stop_requested();
    });

    if (stop.stop_requested()) {
        return;
    }

    this->gameBytes = SizeOf(all.Get());

    for (const Casc::CatalogueEntry& entry : last) {
        size += entry.packedSize;

        if (limit && size > limit) {
            break;
        }

        lists[static_cast<size_t>(Part::Rest)].Add(entry);
    }

    this->programs = s_state.server->Plan(lists[static_cast<size_t>(Part::Programs)]);
    this->start = s_state.server->Plan(lists[static_cast<size_t>(Part::Start)]);
    this->rest = s_state.server->Plan(lists[static_cast<size_t>(Part::Rest)]);
}

static uint32_t Language() {
    return Casc::LanguageOf(TextOf(CVar::Lookup("locale")));
}

static void SetRest(std::shared_ptr<Casc::FileGroup> rest) {
    const std::scoped_lock lock(s_state.restLock);
    s_state.rest = std::move(rest);
}

static void StartGroup(const std::shared_ptr<Casc::FileGroup>& group, Casc::Priority priority) {
    if (group->GetPieces()) {
        s_state.server->Start(group, priority);
    }
}

/// Has all the rest come while the game is played, if the disk has room for it. The list of all the files takes a moment: on a thread of its
/// own. While that is still at its last one this does nothing, and Tick calls it again.
static void StartRest() {
    s_state.isRestAsked = true;

    if (s_state.isPlanning) {
        return;
    }

    s_state.isRestAsked = false;
    s_state.restNeeds = 0;
    s_state.isPlanning = true;
    // The one before has ended, or is about to.
    s_state.planner = std::jthread([language = Language(), limit = SizeLimit()](const std::stop_token& stop) {
        const Plan plan(language, true, limit, stop);
        {
            const std::scoped_lock lock(s_state.restLock);

            if (stop.stop_requested()) {
                // Somebody has asked for something else.
            } else if (plan.rest->GetBytes() > s_state.server->GetRoom()) {
                s_state.restNeeds = plan.rest->GetBytes();
            } else {
                s_state.rest = plan.rest;
                StartGroup(plan.rest, Casc::Priority::Rest);
            }
        }
        s_state.isPlanning = false;
    });
}

/// Does not wait for the planner.
static void EndRest() {
    std::shared_ptr<Casc::FileGroup> rest;
    {
        const std::scoped_lock lock(s_state.restLock);
        s_state.planner.request_stop();
        rest = std::exchange(s_state.rest, nullptr);
        s_state.restNeeds = 0;
    }

    if (rest) {
        rest->Cancel();
    }

    s_state.isRestAsked = false;
    s_state.isNoRoomTold = false;
}

/// When the rest does not fit on the disk: says so once, and has it come as soon as it fits.
static void LookForRoom() {
    const uint64_t needs = s_state.restNeeds;

    if (!needs) {
        return;
    }

    const uint64_t room = s_state.server->GetRoom();

    if (needs <= room) {
        StartRest();
    } else if (!std::exchange(s_state.isNoRoomTold, true)) {
        const StorageTexts& texts = StorageTexts::Of({});
        const std::string text = StorageTexts::Fill("The rest of the game is not downloaded: it takes {0} and the disk has room for {1}.", { texts.Size(needs), texts.Size(room) });
        ConsolePrintf("%s", text.c_str());
        fprintf(stderr, "storage: %s\n", text.c_str());
    }
}

/// The file that says that the player agreed to this server. Not a setting: a script could set that one.
static std::filesystem::path AgreementPath() {
    return ServerFolder() / "agreed";
}

/// False when the player does not want the game from this server.
static bool AskPlayer(const Plan& plan, uint64_t room) {
    const StorageTexts& texts = Texts();
    const uint64_t first = plan.programs->GetBytes() + plan.start->GetBytes();
    const uint64_t all = first + plan.rest->GetBytes();
    const bool hasRoomForAll = all <= room;
    const std::string limit = SizeLimit() ? StorageTexts::Fill(texts.limited, { texts.Size(SizeLimit()) }) : std::string();
    ChoiceDialog::Question question;
    question.title = CLIENT_NAME;
    question.question = StorageTexts::Fill(texts.question, { AddressText() });
    question.text = StorageTexts::Fill(texts.about, { texts.Size(plan.gameBytes), texts.Size(room), limit }) + std::string(hasRoomForAll ? "" : texts.noRoomForAll);
    question.choices.push_back(StorageTexts::Fill(texts.playFirst, { texts.Size(first) }));

    if (hasRoomForAll) {
        question.choices.push_back(StorageTexts::Fill(texts.everythingFirst, { texts.Size(all) }));
        question.option = texts.option;
        question.plain = StorageTexts::Fill(texts.plainTwo, { question.question, question.text, question.choices[0], question.choices[1] });
    } else {
        question.plain = StorageTexts::Fill(texts.plainOne, { question.question, question.text, question.choices[0] });
    }

    const std::optional<ChoiceDialog::Answer> answer = ChoiceDialog::Ask(question);

    if (!answer) {
        return false;
    }

    const DownloadMode mode = answer->choice ? DownloadMode::BeforeStart : answer->isOptionTicked ? DownloadMode::InPlay : DownloadMode::WhenRead;
    s_state.download->Set(static_cast<int32_t>(mode), true, false, false, true);
    // The client may end before the game is there.
    CVar::SaveAll();
    std::ofstream(AgreementPath(), std::ios::binary) << AddressText() << "\n";
    return true;
}

bool ClientStorage::Fetch(std::string& error) {
    StartWindow& window = ClientStorage::GetWindow();

    if (!s_state.server) {
        window.SetCancelLabel(std::string(Texts().cancel));
        return true;
    }

    std::error_code failed;
    const bool isNew = !std::filesystem::exists(AgreementPath(), failed);
    // The list of the names comes from the server too.
    Watch(LookAtOpening);
    const Plan plan(Language(), isNew || Mode() == DownloadMode::BeforeStart, SizeLimit());
    EndWatch();

    if (window.Cancelled()) {
        return false;
    }

    const uint64_t first = plan.programs->GetBytes() + plan.start->GetBytes();
    const uint64_t room = s_state.server->GetRoom();

    if (first > room) {
        window.Close();
        error = StorageTexts::Fill(Texts().noRoom, { Texts().Size(first), Texts().Size(room) });
        return false;
    }

    if (isNew) {
        window.Close();

        if (!AskPlayer(plan, room)) {
            return false;
        }
    }

    if (s_state.server->IsLastBuild() && !first) {
        window.Close();
        Tell(std::string(Texts().offline));
    }

    s_state.programs = plan.programs;
    s_state.start = plan.start;
    StartGroup(s_state.programs, Casc::Priority::Soon);
    StartGroup(s_state.start, Casc::Priority::Rest);

    // Without room for it the game starts, and WaitForStart has it told.
    if (Mode() == DownloadMode::BeforeStart && first + plan.rest->GetBytes() <= room) {
        SetRest(plan.rest);
        StartGroup(plan.rest, Casc::Priority::Rest);
    }

    if (IsComing(s_state.programs) || IsComing(s_state.start) || IsComing(GetRest())) {
        window.ExpectPreparation(plan.programBytes);
        Watch(LookAtDownload);
    } else {
        // Only the preparation may still need the window, and the game starts without it.
        window.CloseUnseen();
        window.ShowDownload({});
        window.SetCancelLabel(std::string(Texts().cancel));
    }

    return true;
}

/// Until it has ended or the player asks to stop. Whoever asks to stop before all is here ends the source, and with it every group.
static void WaitFor(const std::shared_ptr<Casc::FileGroup>& group) {
    while (IsComing(group) && !ClientStorage::GetWindow().Cancelled()) {
        std::this_thread::sleep_for(20ms);
    }
}

static bool IsStopped(const std::shared_ptr<Casc::FileGroup>& group) {
    return IsComing(group) || (group && group->GetState() == Casc::GroupState::Cancelled);
}

bool ClientStorage::WaitForPrograms() {
    WaitFor(s_state.programs);
    return !IsStopped(s_state.programs);
}

bool ClientStorage::WaitForStart() {
    if (!s_state.server) {
        return true;
    }

    WaitFor(s_state.start);

    if (IsStopped(s_state.start)) {
        return false;
    }

    // The player who does not wait for it any more plays, and it goes on coming.
    WaitFor(GetRest());
    EndWatch();
    const uint32_t missing = (s_state.programs ? s_state.programs->GetFailed() : 0) + (s_state.start ? s_state.start->GetFailed() : 0);

    if (missing) {
        fprintf(stderr, "storage: %u files could not be downloaded: %s\n", missing, s_state.server->GetTrouble().c_str());
        Tell(StorageTexts::Fill(Texts().missing, { std::to_string(missing) }));
    }

    s_state.lastMode = s_state.download->m_intValue;
    s_state.lastSizeLimit = s_state.sizeLimit->m_intValue;

    if (Mode() != DownloadMode::WhenRead && !GetRest()) {
        StartRest();
    }

    return true;
}

// ---- The game

static void FollowSettings() {
    if (std::exchange(s_state.lastSpeedLimit, s_state.speedLimit->m_intValue) != s_state.speedLimit->m_intValue) {
        s_state.server->SetLimit(SpeedLimit());
    }

    const bool isOtherSize = std::exchange(s_state.lastSizeLimit, s_state.sizeLimit->m_intValue) != s_state.sizeLimit->m_intValue;
    const bool isOtherMode = std::exchange(s_state.lastMode, s_state.download->m_intValue) != s_state.download->m_intValue;

    if (isOtherSize || isOtherMode) {
        EndRest();

        if (Mode() != DownloadMode::WhenRead) {
            StartRest();
        }
    }
}

/// Something of what is around the player has to come and cannot: said once in the chat, and again only after it was over for a while. A disk
/// that says it has room and takes nothing is full again at each try.
static void TellObstacle(ClientStorage::Obstacle obstacle) {
    const Clock::time_point now = Clock::now();

    if (obstacle == s_state.told) {
        s_state.toldTime = now;
    } else if (obstacle == ClientStorage::Obstacle::None) {
        if (now - s_state.toldTime > OBSTACLE_OVER) {
            s_state.told = obstacle;
        }
    } else if (AsyncFileReadComingCount() && ClntObjMgrGetActivePlayerObj()) {
        s_state.told = obstacle;
        s_state.toldTime = now;
        const std::string text(obstacle == ClientStorage::Obstacle::Silent ? Texts().silentInPlay : Texts().fullInPlay);
        CGChat::AddChatMessage(text.c_str(), CHAT_MSG_SYSTEM, nullptr, 0, nullptr, nullptr, nullptr, WOWGUID(), 0, WOWGUID(), 0, false, nullptr);
    }
}

ClientStorage::Obstacle ClientStorage::GetObstacle() {
    if (!s_state.server) {
        return Obstacle::None;
    }

    const Casc::DownloadStatus status = s_state.server->GetStatus();

    if (status.state == Casc::DownloadState::DiskFull) {
        return Obstacle::DiskFull;
    }

    return status.state == Casc::DownloadState::Unreachable || (s_state.server->IsLastBuild() && !status.bytesReceived) ? Obstacle::Silent : Obstacle::None;
}

bool ClientStorage::IsClosing() {
    return s_state.isClosing;
}

std::string ClientStorage::GetObstacleText(Obstacle obstacle) {
    return std::string(obstacle == Obstacle::None ? std::string_view() : obstacle == Obstacle::Silent ? Texts().silentLoading : Texts().fullLoading);
}

std::string ClientStorage::GetLeavingText() {
    return std::string(Texts().leaving);
}

void ClientStorage::Tick() {
    const Clock::time_point now = Clock::now();

    if (!s_state.server || now < s_state.nextTick) {
        return;
    }

    s_state.nextTick = now + 1s;
    FollowSettings();

    if (s_state.isRestAsked) {
        StartRest();
    }

    LookForRoom();

    if (std::string trouble = s_state.server->GetTrouble(); trouble != s_state.lastTrouble) {
        fprintf(stderr, "storage: %s\n", trouble.c_str());
        s_state.lastTrouble = std::move(trouble);
    }

    const Casc::DownloadStatus status = s_state.server->GetStatus();
    const std::shared_ptr<Casc::FileGroup> rest = GetRest();
    const Obstacle obstacle = ClientStorage::GetObstacle();
    TellObstacle(obstacle);
    DownloadScript::Progress progress;
    progress.state = obstacle == Obstacle::Silent ? 3 : obstacle == Obstacle::DiskFull || s_state.restNeeds ? 4 : IsComing(rest) || status.bytesPerSecond ? 2 : 1;
    progress.bytesDone = rest ? rest->GetBytesDone() : 0;
    progress.bytesTotal = rest ? rest->GetBytes() : s_state.restNeeds.load();
    progress.bytesPerSecond = status.bytesPerSecond;
    progress.isAwaited = AsyncFileReadComingCount() > 0;
    SetAnswer(s_state.state, std::to_string(progress.state));
    SetAnswer(s_state.done, std::to_string(progress.bytesDone >> 20));
    SetAnswer(s_state.total, std::to_string(progress.bytesTotal >> 20));
    SetAnswer(s_state.speed, std::to_string(progress.bytesPerSecond >> 10));
    DownloadScript::Tell(progress);
}

void ClientStorage::Stop() {
    EndWatch();

    if (s_state.server) {
        // First: the planner may wait for the list of the names.
        s_state.server->Stop();
    }

    s_state.planner = {};
}
