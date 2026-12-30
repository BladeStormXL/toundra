#include "game/app/ServerPrograms.h"
#include <chrono>
#include <cstdio>
#include <format>
#include <fstream>
#include <memory>
#include <optional>
#include <system_error>
#include <thread>
#include <utility>
#include <vector>
#include "ClientVersion.h"
#include "engine/casc/NameHash.h"
#include "engine/casc/Storage.h"
#include "engine/casc/Utf8Path.h"
#include "engine/casc/download/ServerSource.h"
#include "engine/core/files/SFile2-Core.h"
#include "engine/platform/ChoiceDialog.h"
#include "engine/platform/StartWindow.h"
#include "engine/programs/Disk.h"
#include "engine/programs/ProgramFolder.h"
#include "engine/programs/ProgramList.h"
#include "engine/programs/ServerTrust.h"
#include "engine/programs/Signature.h"
#include "game/app/ClientStorage.h"
#include "game/app/StorageTexts.h"
#include "game/ecs/Ecs.h"
#include "game/ecs/ext_api.h"
#include "GameVersion.h"
#include <windows.h>

using namespace std::chrono_literals;
using Programs::ProgramFolder;
using Programs::ProgramList;

/// In the storage.
static constexpr std::string_view FOLDER = "Client\\";
static constexpr std::string_view LIST_FILE = "Client\\files.txt";
static constexpr std::string_view SIGNATURE_FILE = "Client\\files.sig";
/// How often the programs are put right in one start: something else may change them meanwhile.
static constexpr int ROUNDS = 3;
/// After this long without a byte the window says that the server is silent.
static constexpr auto SILENCE = 5s;

namespace {

/** The set of a storage, once its signature was found right. */
struct SignedList {
    ProgramList list;
    std::string text;
    Programs::Digest digest;
    /// The fingerprint of the key.
    Programs::Digest key;
};

} // namespace

/// Never destroyed, as the threads of the client may outlive it. It holds the programs from their check until they are loaded.
static ProgramFolder* s_folder;
static std::vector<std::string>& s_log = *new std::vector<std::string>;

static std::filesystem::path ProgramPlace() {
    std::wstring program(32768, L'\0');
    program.resize(GetModuleFileNameW(nullptr, program.data(), static_cast<DWORD>(program.size())));
    return std::filesystem::path(program).parent_path();
}

/// Without the way to the folder of the client, which may name the player.
static void Log(std::string text) {
    for (const std::filesystem::path& folder : { ProgramPlace(), Casc::PathOf(SFile::m_basePath) }) {
        text = Programs::Disk::WithoutFolder(text, folder, "the folder of the game");
    }

    fprintf(stderr, "programs: %s\n", text.c_str());
    s_log.push_back(std::move(text));
}

/// The folder of the program, where the client and the host look for them. Nothing when the client was told to use another one for its files.
static std::optional<std::filesystem::path> ClientFolder() {
    const std::filesystem::path folder = ProgramPlace();
    std::error_code failed;
    return std::filesystem::equivalent(folder, Casc::PathOf(SFile::m_basePath), failed) && !failed ? std::optional(folder) : std::nullopt;
}

/// The same lines in a file of the folder of the server's programs, once it is there: the log of an extension host may keep errors only.
static void KeepLog(const std::filesystem::path& client) {
    constexpr uintmax_t MOST_LOG = 1 << 20;
    const std::filesystem::path path = ProgramFolder::OwnPlace(client) / "log.txt";
    std::error_code failed;
    std::string kept;

    if (s_log.empty() || !Programs::Disk::IsFolder(path.parent_path())) {
        return;
    }

    if (const uintmax_t size = std::filesystem::file_size(path, failed); !failed && size > MOST_LOG) {
        // The last half of it, from the start of a line.
        if (const auto bytes = Programs::Disk::ReadSmall(path, size)) {
            kept.assign(bytes->begin() + static_cast<ptrdiff_t>(bytes->size() / 2), bytes->end());
            kept.erase(0, kept.find('\n') + 1);
        }

        std::filesystem::remove(path, failed);
    }

    std::ofstream file(path, std::ios::app | std::ios::binary);
    file << kept << std::format("{:%F %T} UTC\n", std::chrono::floor<std::chrono::seconds>(std::chrono::system_clock::now()));

    for (const std::string& line : s_log) {
        file << "  " << line << '\n';
    }
}

static ProgramFolder& Folder(const std::filesystem::path& client, const StorageTexts& texts) {
    if (!s_folder) {
        s_folder = new ProgramFolder(client, [&texts] {
            ClientStorage::GetWindow().ShowDownload({ .text = std::string(texts.otherCopy) });
            return !ClientStorage::GetWindow().Cancelled();
        });
    }

    return *s_folder;
}

// ---- From the server

/// @return false when the player stopped, or with a text when they cannot be had
static bool BringFiles(const ServerPrograms::Origin& origin, const StorageTexts& texts, const std::vector<Casc::CatalogueEntry>& files, std::string& error) {
    Casc::FileList list(origin.storage, UINT32_MAX);

    for (const Casc::CatalogueEntry& file : files) {
        list.Add(file);
    }

    const std::shared_ptr<Casc::FileGroup> group = origin.server.Plan(list);

    if (!group->GetPieces()) {
        return true;
    }

    // It would only wait for a server that did not answer a moment ago.
    if (origin.server.IsLastBuild()) {
        error = StorageTexts::Fill(texts.programsOffline, { origin.address });
        return false;
    }

    const auto refuseForRoom = [&](uint64_t bytes) {
        error = StorageTexts::Fill(texts.noRoom, { texts.Size(bytes), texts.Size(origin.server.GetRoom()) });
        return false;
    };

    if (group->GetBytes() > origin.server.GetRoom()) {
        return refuseForRoom(group->GetBytes());
    }

    StartWindow& window = ClientStorage::GetWindow();
    uint64_t received = 0;
    auto receivedAt = std::chrono::steady_clock::now();
    origin.server.Start(group, Casc::Priority::Now);

    while (!group->HasEnded()) {
        if (window.Cancelled()) {
            group->Cancel();
            origin.server.Stop();
            return false;
        }

        const Casc::DownloadStatus status = origin.server.GetStatus();

        // Another program took the room meanwhile.
        if (status.state == Casc::DownloadState::DiskFull) {
            group->Cancel();
            return refuseForRoom(group->GetBytes() - group->GetBytesDone());
        }

        if (std::exchange(received, status.bytesReceived) != status.bytesReceived) {
            receivedAt = std::chrono::steady_clock::now();
        }

        const bool isSilent = status.state == Casc::DownloadState::Unreachable || std::chrono::steady_clock::now() - receivedAt > SILENCE;
        const std::string amount = StorageTexts::Fill(isSilent ? texts.silent : texts.amount, { texts.Size(group->GetBytesDone()), texts.Size(group->GetBytes()) });
        window.ShowDownload({ group->GetBytesDone(), group->GetBytes(), StorageTexts::Fill(texts.programs, { amount }) });
        std::this_thread::sleep_for(20ms);
    }

    if (group->GetState() != Casc::GroupState::Here) {
        error = StorageTexts::Fill(texts.programsRefused, { origin.address, "they could not be downloaded: " + origin.server.GetTrouble() });
        return false;
    }

    return true;
}

/// A whole file that is here.
static bool ReadStored(const ServerPrograms::Origin& origin, const Casc::CatalogueEntry& entry, std::vector<uint8_t>& bytes) {
    const std::unique_ptr<Casc::PackedFile> file = origin.storage.OpenFile(entry);

    if (file->Check() != Casc::ReadResult::Read) {
        return false;
    }

    bytes.resize(entry.size);
    return file->Read(0, bytes) == Casc::ReadResult::Read;
}

static bool FindStored(const ServerPrograms::Origin& origin, std::string_view name, Casc::CatalogueEntry& entry) {
    return origin.storage.GetCatalogue().FindName(Casc::NameHash(name), UINT32_MAX, entry);
}

/// The list, when it is signed, whole and for this server. @return false as BringFiles
static bool TakeList(const ServerPrograms::Origin& origin, const StorageTexts& texts, const Casc::CatalogueEntry& entry, SignedList& set, std::string& error) {
    const auto refuse = [&](const std::string& reason) {
        error = StorageTexts::Fill(texts.programsRefused, { origin.address, reason });
        return false;
    };
    Casc::CatalogueEntry signatureEntry;

    if (!FindStored(origin, SIGNATURE_FILE, signatureEntry)) {
        return refuse("their list has no signature");
    }

    if (entry.size > ProgramList::MOST_BYTES || signatureEntry.size > Programs::Signature::MOST_BYTES) {
        return refuse("their list is too large");
    }

    if (!BringFiles(origin, texts, { entry, signatureEntry }, error)) {
        return false;
    }

    std::vector<uint8_t> bytes;
    std::vector<uint8_t> signatureBytes;
    Programs::Signature signature;

    if (!ReadStored(origin, entry, bytes) || !ReadStored(origin, signatureEntry, signatureBytes)) {
        return refuse("their list cannot be read");
    }

    // Before anything of the list is looked at.
    if (!Programs::Signature::Parse(std::string(signatureBytes.begin(), signatureBytes.end()), signature) || !signature.Fits(bytes) || !signature.GetFingerprint(set.key) || !Programs::Digest::Of(bytes, set.digest)) {
        return refuse("the signature of their list is wrong");
    }

    set.text.assign(bytes.begin(), bytes.end());

    if (std::string reason; !ProgramList::Parse(set.text, set.list, reason)) {
        return refuse(reason);
    }

    return set.list.IsFor(origin.host) || refuse("their list is the one of another server");
}

// ---- The trust

static std::filesystem::path RecordPath(const ServerPrograms::Origin& origin) {
    return origin.folder / "programs";
}

/// Nothing for a server that is new. False with a text when there is a record that cannot be read: it is no first time then.
static bool ReadRecord(const ServerPrograms::Origin& origin, const StorageTexts& texts, std::optional<Programs::ServerRecord>& record, std::string& error) {
    const std::filesystem::path path = RecordPath(origin);

    // Somebody may have the file for a moment.
    for (int tries = 0; tries < 20 && Programs::Disk::IsThere(path); tries++) {
        Programs::ServerRecord read;

        if (const auto bytes = Programs::Disk::ReadSmall(path, Programs::ServerRecord::MOST_BYTES); bytes && Programs::ServerRecord::Parse(std::string(bytes->begin(), bytes->end()), read)) {
            record = read;
            return true;
        }

        std::this_thread::sleep_for(50ms);
    }

    if (!Programs::Disk::IsThere(path)) {
        return true;
    }

    error = StorageTexts::Fill(texts.programsNoRecord, { origin.address, Casc::TextOf(path) });
    return false;
}

static void WriteRecord(const ServerPrograms::Origin& origin, const Programs::ServerRecord& record) {
    std::string reason;

    if (!Programs::Disk::MakeFolder(origin.folder, reason) || !Programs::Disk::WriteWhole(RecordPath(origin), record.Text(), reason)) {
        Log(reason);
    }
}

/// The one place where a key begins to be trusted. False when the player does not want programs from this server.
/// @param former  the key that was trusted before, null for none
static bool AskPlayer(const ServerPrograms::Origin& origin, const StorageTexts& texts, const Programs::Digest& key, const Programs::Digest* former) {
    ClientStorage::GetWindow().Close();
    ChoiceDialog::Question question;
    question.title = CLIENT_NAME;
    question.question = StorageTexts::Fill(texts.programsQuestion, { origin.address });
    question.text = (former ? StorageTexts::Fill(texts.programsNewKey, { former->Spaced() }) : std::string()) + StorageTexts::Fill(texts.programsAbout, { key.Spaced() });
    question.choices.emplace_back(texts.programsAccept);
    question.isCloseDefault = true;
    question.plain = StorageTexts::Fill(texts.plainOne, { question.question, question.text, question.choices[0] });
    return ChoiceDialog::Ask(question).has_value();
}

// ---- The folder of the client

/// False with what the player reads, or without when they stopped it.
static bool Explain(ProgramFolder::Outcome outcome, const ProgramFolder& folder, const std::filesystem::path& client, const StorageTexts& texts, const std::string& reason, std::string& error) {
    if (outcome == ProgramFolder::Outcome::NoRoom) {
        std::error_code failed;
        const std::filesystem::space_info disk = std::filesystem::space(client, failed);
        error = StorageTexts::Fill(texts.noRoom, { texts.Size(folder.GetNeeded()), texts.Size(failed ? 0 : disk.available) });
    } else if (outcome == ProgramFolder::Outcome::Failed) {
        error = StorageTexts::Fill(texts.programsNotWritten, { Casc::TextOf(client), reason });
    }

    return outcome == ProgramFolder::Outcome::Done;
}

/// Has the folder be what the list says, and holds it.
static bool PutRight(const ServerPrograms::Origin& origin, const StorageTexts& texts, const std::filesystem::path& client, const SignedList& set, std::string& error) {
    ProgramFolder& folder = Folder(client, texts);
    std::string wrong;

    for (int round = 0; round < ROUNDS; round++) {
        const ProgramFolder::Verdict verdict = folder.Check(set.list, wrong);

        if (verdict == ProgramFolder::Verdict::Stopped) {
            return false;
        }

        if (verdict == ProgramFolder::Verdict::Unusable) {
            return Explain(ProgramFolder::Outcome::Failed, folder, client, texts, wrong, error);
        }

        if (verdict == ProgramFolder::Verdict::Right || (verdict == ProgramFolder::Verdict::Unrecorded && round)) {
            return true;
        }

        std::vector<Casc::CatalogueEntry> entries(set.list.files.size());

        // All of them: what is here already is not asked for again.
        for (size_t i = 0; verdict == ProgramFolder::Verdict::Wrong && i < entries.size(); i++) {
            const Programs::ListedFile& file = set.list.files[i];

            if (!FindStored(origin, std::string(FOLDER) + file.path, entries[i]) || entries[i].size != file.size) {
                error = StorageTexts::Fill(texts.programsRefused, { origin.address, "the server does not have " + file.path + " as its list names it" });
                return false;
            }
        }

        if (verdict == ProgramFolder::Verdict::Wrong && !BringFiles(origin, texts, entries, error)) {
            return false;
        }

        const auto read = [&](const Programs::ListedFile& file, std::vector<uint8_t>& bytes, std::string& reason) {
            reason = file.path + " cannot be read from the downloaded files";
            Casc::CatalogueEntry entry;
            return FindStored(origin, std::string(FOLDER) + file.path, entry) && entry.size == file.size && ReadStored(origin, entry, bytes);
        };
        std::string reason;
        const ProgramFolder::Outcome outcome = folder.Install(set.list, set.text, read, reason);

        for (std::string& note : folder.TakeNotes()) {
            Log(std::move(note));
        }

        if (outcome == ProgramFolder::Outcome::Done) {
            Log("set " + std::to_string(set.list.number) + " of " + origin.host + " is installed, " + std::to_string(set.list.files.size()) + " files");
        } else if (verdict == ProgramFolder::Verdict::Unrecorded && outcome != ProgramFolder::Outcome::Stopped) {
            // The programs are right, and only the record of it cannot be written.
            Log(reason);
        } else {
            return Explain(outcome, folder, client, texts, reason, error);
        }
    }

    // Something puts another file there each time, or takes it away.
    error = StorageTexts::Fill(texts.programsNotWritten, { Casc::TextOf(client), wrong + " does not stay as it was installed" });
    return false;
}

bool ServerPrograms::Bring(const Origin& origin, const StorageTexts& texts, std::string& error) {
    Casc::CatalogueEntry entry;

    if (!FindStored(origin, LIST_FILE, entry)) {
        return ServerPrograms::FinishChange(texts, false, error);
    }

    const std::optional<std::filesystem::path> client = ClientFolder();

    if (!client) {
        Log("the files of the client are in another folder than its program: the programs of the server are not used");
        return true;
    }

    SignedList set;

    if (!TakeList(origin, texts, entry, set, error)) {
        return false;
    }

    Programs::Digest given;

    if (!origin.givenKey.empty() && !Programs::Digest::ParseTyped(origin.givenKey, given)) {
        error = StorageTexts::Fill(texts.programsRefused, { origin.address, "the line storageKey of realmlist.wtf is not the fingerprint of a key, which is 64 digits from 0 to 9 and a to f" });
        return false;
    }

    std::optional<Programs::ServerRecord> known;

    if (!ReadRecord(origin, texts, known, error)) {
        return false;
    }

    const Programs::KeyVerdict verdict = Programs::JudgeKey(set.key, known ? &*known : nullptr, origin.givenKey.empty() ? nullptr : &given);

    if (verdict == Programs::KeyVerdict::Other) {
        error = StorageTexts::Fill(texts.programsOtherKey, { origin.address, (origin.givenKey.empty() ? known->key : given).Spaced(), set.key.Spaced() });
        return false;
    }

    if (set.list.leastBuild > CLIENT_BUILD) {
        error = StorageTexts::Fill(texts.programsNeedClient, { std::to_string(set.list.leastBuild), CLIENT_BUILD_STRING });
        return false;
    }

    if (verdict == Programs::KeyVerdict::Ask) {
        if (!AskPlayer(origin, texts, set.key, known ? &known->key : nullptr)) {
            return false;
        }

        // The numbers count for one key.
        known = Programs::ServerRecord{ .key = set.key };
        WriteRecord(origin, *known);
    }

    if (Programs::IsOld(set.list, set.digest, &*known)) {
        // Fine when it is what lies here already: nothing becomes older.
        std::string wrong;
        const ProgramFolder::Verdict here = Folder(*client, texts).Check(set.list, wrong);

        if (here == ProgramFolder::Verdict::Right || here == ProgramFolder::Verdict::Unrecorded) {
            return true;
        }

        if (here == ProgramFolder::Verdict::Unusable) {
            return Explain(ProgramFolder::Outcome::Failed, *s_folder, *client, texts, wrong, error);
        }

        if (here != ProgramFolder::Verdict::Stopped) {
            error = StorageTexts::Fill(texts.programsOld, { origin.address, std::to_string(set.list.number), std::to_string(known->number) });
        }

        return false;
    }

    if (!PutRight(origin, texts, *client, set, error)) {
        return false;
    }

    if (known->number != set.list.number || known->list != set.digest) {
        known->number = set.list.number;
        known->list = set.digest;
        WriteRecord(origin, *known);
    }

    return true;
}

bool ServerPrograms::FinishChange(const StorageTexts& texts, bool isTheirs, std::string& error) {
    const std::optional<std::filesystem::path> client = ClientFolder();

    if (!client) {
        return true;
    }

    ProgramFolder& folder = Folder(*client, texts);
    std::string reason;
    const ProgramFolder::Outcome outcome = folder.Finish(reason);

    for (std::string& note : folder.TakeNotes()) {
        Log(std::move(note));
    }

    if (outcome != ProgramFolder::Outcome::Done && !reason.empty()) {
        Log(reason);
    }

    if (outcome == ProgramFolder::Outcome::Failed && !isTheirs) {
        error = StorageTexts::Fill(texts.programsCut, { Casc::TextOf(*client), reason });
    }

    return outcome == ProgramFolder::Outcome::Done || (isTheirs && outcome != ProgramFolder::Outcome::Stopped);
}

void ServerPrograms::TellLog() {
    if (const std::optional<std::filesystem::path> client = ClientFolder()) {
        KeepLog(*client);
    }

    for (const std::string& line : std::exchange(s_log, {})) {
        Ecs::ExtensionHostLog(EXT_LOG_INFO, line.c_str());
    }
}

void ServerPrograms::LetGo() {
    if (s_folder) {
        s_folder->LetGo();
    }
}
