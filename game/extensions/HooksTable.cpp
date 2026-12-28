#include "game/extensions/Common.h"
#include <algorithm>
#include <bit>
#include <cstring>
#include <windows.h>
#include <tlhelp32.h>
#include "engine/storm/MachineState.h"
#include "game/ecs/Ecs.h"
#include "game/extensions/HookListFormat.h"

// The table "hooks": a function of an extension in the place of one of the client. cmake/Hooks.cmake says how the functions are compiled
// for it, tools/hook-list makes the list of their names.
//
// Before each function there are 16 free bytes and at its entry, on a multiple of 16, one instruction of two bytes that does nothing:
//
//     entry - 16   the address of the first hook, 8 bytes on a multiple of 8
//     entry - 8    jmp [entry - 16]
//     entry        nop, or a jump of two bytes to entry - 8
//     entry + 2    the function, which nothing changes: what the last hook calls
//
// Each of the two writes that other threads can meet, the address and the entry, is one aligned write.

namespace ExtensionTables {
    namespace {
        using Code = void (*)();

        struct Hook {
            uint32_t number;
            int32_t order;
            std::string who;
            Code mine;
            Code* next;
        };

        // A function with hooks, or that had some. The first of the list is the one the client calls.
        struct Place {
            uint8_t* entry;
            const char* name;
            const char* file;
            uint32_t line;
            std::vector<Hook> hooks;
        };

        // The list beside the program, seen in memory: nothing is read of it but what a search touches.
        struct List {
            const HookList::Header* head = nullptr;
            const HookList::Entry* entries = nullptr;
            const char* texts = nullptr;
            bool wasSought = false;
        };

        List s_list;
        std::vector<std::unique_ptr<Place>> s_places;
        std::vector<HMODULE> s_modules; // those a hook came from
        uint32_t s_lastNumber;

        // An address of the program is code, or bytes of code: the one place where one becomes the other.
        Code AsCode(const uint8_t* address) {
            return reinterpret_cast<Code>(const_cast<uint8_t*>(address));
        }

        uint8_t* AsBytes(Code code) {
            return reinterpret_cast<uint8_t*>(code);
        }

        uint8_t* Program() {
            return static_cast<uint8_t*>(static_cast<void*>(GetModuleHandleW(nullptr)));
        }

        template <class T> const T* Seen(const void* base, size_t offset) {
            return static_cast<const T*>(static_cast<const void*>(static_cast<const uint8_t*>(base) + offset));
        }

        // What the linker wrote in the program about its debug information: the identity of this very build.
        bool IsOfThisProgram(const HookList::Header& head) {
            struct Identity {
                uint32_t kind;
                uint8_t guid[16];
                uint32_t age;
            };

            const uint8_t* const base = Program();
            const auto* const pe = Seen<IMAGE_NT_HEADERS>(base, Seen<IMAGE_DOS_HEADER>(base, 0)->e_lfanew);
            const IMAGE_DATA_DIRECTORY& debug = pe->OptionalHeader.DataDirectory[IMAGE_DIRECTORY_ENTRY_DEBUG];

            for (uint32_t i = 0; i < debug.Size / sizeof(IMAGE_DEBUG_DIRECTORY); i++) {
                const auto* const one = Seen<IMAGE_DEBUG_DIRECTORY>(base, debug.VirtualAddress + i * sizeof(IMAGE_DEBUG_DIRECTORY));

                if (one->Type == IMAGE_DEBUG_TYPE_CODEVIEW && one->SizeOfData >= sizeof(Identity)) {
                    const auto* const identity = Seen<Identity>(base, one->AddressOfRawData);
                    return !memcmp(identity->guid, head.identity, sizeof(head.identity)) && identity->age == head.age;
                }
            }

            return false;
        }

        void Say(int32_t level, const std::string& text) {
            Ecs::ExtensionHostLog(level, ("hooks: " + text).c_str());
        }

        bool ListOpen() {
            if (s_list.wasSought) {
                return s_list.head != nullptr;
            }

            s_list.wasSought = true;
            std::wstring path(32768, L'\0');
            path.resize(GetModuleFileNameW(nullptr, path.data(), static_cast<DWORD>(path.size())));
            path = path.substr(0, path.rfind(L'.')) + L".hooks";
            const HANDLE file = CreateFileW(path.c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr, OPEN_EXISTING, 0, nullptr);

            if (file == INVALID_HANDLE_VALUE) {
                Say(EXT_LOG_ERROR, "the list of the functions is not beside the program: no hook by name");
                return false;
            }

            LARGE_INTEGER size{};
            GetFileSizeEx(file, &size);
            const HANDLE mapping = CreateFileMappingW(file, nullptr, PAGE_READONLY, 0, 0, nullptr);
            const void* const view = mapping ? MapViewOfFile(mapping, FILE_MAP_READ, 0, 0, 0) : nullptr;

            if (mapping) {
                CloseHandle(mapping);
            }

            CloseHandle(file);
            const auto* const head = static_cast<const HookList::Header*>(view);
            const uint64_t whole = static_cast<uint64_t>(size.QuadPart);

            if (!view || whole < sizeof(*head) || memcmp(head->magic, HookList::MAGIC, sizeof(head->magic)) || sizeof(*head) + head->entries * uint64_t{ sizeof(HookList::Entry) } + head->textSize != whole || !IsOfThisProgram(*head)) {
                Say(EXT_LOG_ERROR, "the list of the functions beside the program is that of another build: no hook by name");

                if (view) {
                    UnmapViewOfFile(view);
                }

                return false;
            }

            s_list.head = head;
            s_list.entries = Seen<HookList::Entry>(view, sizeof(*head));
            s_list.texts = Seen<char>(view, sizeof(*head) + head->entries * sizeof(HookList::Entry));
            return true;
        }

        std::pair<const HookList::Entry*, const HookList::Entry*> Named(const char* name) {
            const HookList::Entry* const end = s_list.entries + s_list.head->entries;
            const uint64_t hash = HookList::Hash(name);
            const HookList::Entry* const first = std::lower_bound(s_list.entries, end, hash, [](const HookList::Entry& entry, uint64_t value) { return entry.name < value; });
            return { first, std::find_if(first, end, [hash](const HookList::Entry& entry) { return entry.name != hash; }) };
        }

        const char* NameOf(const HookList::Entry& entry) {
            return s_list.texts + entry.text;
        }

        const char* SignatureOf(const HookList::Entry& entry) {
            return NameOf(entry) + strlen(NameOf(entry)) + 1;
        }

        const char* FileOf(const HookList::Entry& entry) {
            return SignatureOf(entry) + strlen(SignatureOf(entry)) + 1;
        }

        uint32_t StateOf(const HookList::Entry& entry) {
            return entry.flags & HookList::KEPT ? EXT_HOOK_KEPT : entry.flags & HookList::NO_PLACE ? EXT_HOOK_NO_PLACE : entry.flags & HookList::COPIED ? EXT_HOOK_COPIED : entry.flags & HookList::VARIADIC ? EXT_HOOK_VARIADIC : EXT_HOOK_CAN;
        }

        uint32_t Find(const char* name, uint64_t signature, const HookList::Entry*& found) {
            found = nullptr;

            if (!OnMainThread()) {
                return EXT_HOOK_NOT_NOW;
            }

            if (!name) {
                return EXT_HOOK_ARGUMENT;
            }

            if (!ListOpen()) {
                return EXT_HOOK_NO_LIST;
            }

            const auto [first, last] = Named(name);
            uint32_t several = 0;

            for (const HookList::Entry* entry = first; entry != last; entry++) {
                if (entry->signature == signature) {
                    found = entry;
                    several++;
                }
            }

            return first == last ? EXT_HOOK_NO_NAME : !found ? EXT_HOOK_CHANGED : several > 1 ? EXT_HOOK_SEVERAL : StateOf(*found);
        }

        // Writes what a thread may be running over: whole, or not at all.
        template <class T> void WriteCode(uint8_t* at, T value) {
            DWORD before = 0;
            VirtualProtect(at, sizeof(T), PAGE_EXECUTE_READWRITE, &before);
            static_cast<std::atomic<T>*>(static_cast<void*>(at))->store(value);
            VirtualProtect(at, sizeof(T), before, &before);
            FlushInstructionCache(GetCurrentProcess(), at, sizeof(T));
        }

        constexpr uint16_t NOTHING = 0x9066;   // 66 90
        constexpr uint16_t JUMP_BACK = 0xF6EB; // EB F6, to entry - 8
        constexpr uint64_t JUMP = 0x9066FFFFFFF225FFull; // FF 25 F2 FF FF FF, by the address at entry - 16

        void Aim(const Place& place, Code first) {
            WriteCode(place.entry - 16, std::bit_cast<uint64_t>(first));
        }

        // Each hook goes on to the one after it, the last to the function. From the last to the first, so that a call that comes in the
        // meantime finds its way.
        void Chain(Place& place) {
            Code next = AsCode(place.entry + 2);

            for (auto hook = place.hooks.rbegin(); hook != place.hooks.rend(); ++hook) {
                std::atomic_ref<Code>(*hook->next).store(next);
                next = hook->mine;
            }

            Aim(place, next);
        }

        HMODULE ModuleOf(const void* address) {
            HMODULE module = nullptr;
            GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT, static_cast<const wchar_t*>(address), &module);
            return module;
        }

        void SayHooks(const Place& place) {
            std::string line = std::string(place.name) + " (" + place.file + ":" + std::to_string(place.line) + "): ";

            for (const Hook& hook : place.hooks) {
                line += hook.who + " (" + std::to_string(hook.order) + "), then ";
            }

            Say(EXT_LOG_INFO, line + "the client");
        }

        const char* Reason(uint32_t why) {
            switch (why) {
                case EXT_HOOK_NO_NAME: return "the client has no function of this name";
                case EXT_HOOK_CHANGED: return "its signature is another one in this client";
                case EXT_HOOK_NO_PLACE: return "it is in a part of the client without places for hooks";
                case EXT_HOOK_KEPT: return "it decides what the script of an addon may do";
                case EXT_HOOK_COPIED: return "it is written inline, and some of its callers may hold a copy of it";
                case EXT_HOOK_SEVERAL: return "functions of several files have this name, write File.cpp!name";
                case EXT_HOOK_VARIADIC: return "it takes a varying number of arguments";
                case EXT_HOOK_NO_LIST: return "there is no list of the functions";
                case EXT_HOOK_NOT_NOW: return "not on this thread, or not at this moment";
                default: return "an argument is missing, or there are too many hooks";
            }
        }

        // ---- The functions of the table

        uint32_t ApiFind(const char* name, uint64_t signature) {
            const HookList::Entry* found;
            return Find(name, signature, found);
        }

        Place* PlaceAt(const uint8_t* entry) {
            const auto found = std::find_if(s_places.begin(), s_places.end(), [entry](const std::unique_ptr<Place>& place) { return place->entry == entry; });
            return found == s_places.end() ? nullptr : found->get();
        }

        int ApiDescribe(const char* name, uint32_t which, ext_hook_function* out) {
            if (!OnMainThread() || !name || !out || !ListOpen()) {
                return 0;
            }

            const auto [first, last] = Named(name);

            if (which >= static_cast<size_t>(last - first)) {
                return 0;
            }

            const HookList::Entry& entry = first[which];
            const Place* const place = PlaceAt(Program() + entry.address);
            *out = { entry.signature, entry.layout, NameOf(entry), SignatureOf(entry), FileOf(entry), entry.line, entry.flags & HookList::POINT ? EXT_HOOK_POINT : 0u, StateOf(entry), place ? static_cast<uint32_t>(place->hooks.size()) : 0u, StateOf(entry) == EXT_HOOK_CAN ? AsCode(Program() + entry.address) : nullptr };
            return 1;
        }

        uint32_t ApiAttach(const char* who, const char* name, uint64_t signature, int32_t order, Code mine, Code* next, uint32_t* hook) {
            const HookList::Entry* found = nullptr;
            size_t most = 0;

            for (const std::unique_ptr<Place>& place : s_places) {
                most += place->hooks.size();
            }

            uint32_t answer = !mine || !next || most >= EXT_HOOKS_MOST ? EXT_HOOK_ARGUMENT : Find(name, signature, found);
            const std::string by = who && *who ? who : "an extension without a name";

            if (answer != EXT_HOOK_CAN) {
                if (OnMainThread()) {
                    Say(EXT_LOG_WARNING, by + " is not put on " + (name ? name : "?") + ": " + Reason(answer));
                }

                return answer;
            }

            uint8_t* const entry = Program() + found->address;
            Place* place = PlaceAt(entry);

            if (!place) {
                SetCallNotes({ HookAt, HookOn });
                place = s_places.emplace_back(new Place{ entry, NameOf(*found), FileOf(*found), found->line, {} }).get();
                // Nobody jumps here yet.
                Aim(*place, AsCode(entry + 2));
                WriteCode(entry - 8, JUMP);
            }

            const auto at = std::find_if(place->hooks.begin(), place->hooks.end(), [order](const Hook& one) { return one.order >= order; });
            const Hook& made = *place->hooks.insert(at, { ++s_lastNumber, order, by, mine, next });
            const uint32_t number = made.number;

            if (const HMODULE module = ModuleOf(AsBytes(mine)); module && std::find(s_modules.begin(), s_modules.end(), module) == s_modules.end()) {
                s_modules.push_back(module);
            }

            Chain(*place);

            if (place->hooks.size() == 1) {
                WriteCode(entry, JUMP_BACK);
            }

            if (hook) {
                *hook = number;
            }

            SayHooks(*place);
            return EXT_HOOK_CAN;
        }

        void Leave(Place& place) {
            Chain(place);

            // A thread between the entry and the jump still finds the function at the address.
            if (place.hooks.empty()) {
                WriteCode(place.entry, NOTHING);
            }
        }

        int ApiDetach(uint32_t number) {
            if (!OnMainThread()) {
                return 0;
            }

            for (const std::unique_ptr<Place>& place : s_places) {
                const auto found = std::find_if(place->hooks.begin(), place->hooks.end(), [number](const Hook& hook) { return hook.number == number; });

                if (found != place->hooks.end()) {
                    place->hooks.erase(found);
                    Leave(*place);
                    SayHooks(*place);
                    return 1;
                }
            }

            return 0;
        }

        // ---- When the DLL goes

        // Whether another thread is in the code of one of these modules, or will come back to it: any address of it on its stack counts, so
        // that the answer errs on the side of keeping the code.
        bool IsInUse(const std::vector<HMODULE>& modules) {
            std::vector<std::pair<uint64_t, uint64_t>> ranges;

            for (const HMODULE module : modules) {
                const auto* const base = static_cast<const uint8_t*>(static_cast<const void*>(module));
                const auto* const pe = Seen<IMAGE_NT_HEADERS>(base, Seen<IMAGE_DOS_HEADER>(base, 0)->e_lfanew);
                const uint64_t start = std::bit_cast<uint64_t>(module);
                ranges.push_back({ start, start + pe->OptionalHeader.SizeOfImage });
            }

            const HANDLE threads = CreateToolhelp32Snapshot(TH32CS_SNAPTHREAD, 0);
            THREADENTRY32 one{};
            one.dwSize = sizeof(one);
            bool inUse = false;

            for (BOOL more = Thread32First(threads, &one); more && !inUse; more = Thread32Next(threads, &one)) {
                if (one.th32OwnerProcessID != GetCurrentProcessId() || one.th32ThreadID == GetCurrentThreadId()) {
                    continue;
                }

                const HANDLE thread = OpenThread(THREAD_SUSPEND_RESUME | THREAD_GET_CONTEXT, FALSE, one.th32ThreadID);

                if (!thread) {
                    continue;
                }

                // Nothing between the two calls may take a lock the thread could hold: no allocation.
                if (SuspendThread(thread) != static_cast<DWORD>(-1)) {
                    CONTEXT context{};
                    context.ContextFlags = CONTEXT_CONTROL;

                    if (GetThreadContext(thread, &context)) {
                        MEMORY_BASIC_INFORMATION stack{};
                        VirtualQuery(std::bit_cast<const void*>(context.Rsp), &stack, sizeof(stack));
                        const uint64_t end = std::bit_cast<uint64_t>(stack.BaseAddress) + stack.RegionSize;
                        const auto within = [&ranges](uint64_t value) {
                            for (const auto& [from, to] : ranges) {
                                if (value >= from && value < to) {
                                    return true;
                                }
                            }

                            return false;
                        };
                        inUse = within(context.Rip);

                        for (uint64_t at = context.Rsp & ~uint64_t{ 7 }; at + 8 <= end && !inUse && stack.State == MEM_COMMIT; at += 8) {
                            inUse = within(*std::bit_cast<const uint64_t*>(at));
                        }
                    }

                    ResumeThread(thread);
                }

                CloseHandle(thread);
            }

            CloseHandle(threads);
            return inUse;
        }
    }

    void HooksForget() {
        StopServing();

        for (const std::unique_ptr<Place>& place : s_places) {
            if (!place->hooks.empty()) {
                place->hooks.clear();
                Leave(*place);
            }
        }

        // A call that began before ends in a moment; one that waits for something does not.
        for (int i = 0; !s_modules.empty() && IsInUse(s_modules); i++) {
            if (i == 100) {
                Ecs::ExtensionHostKeepLoaded("a hook of the extension host still runs on another thread: left loaded");
                break;
            }

            Sleep(10);
        }
    }

    // For the report of a crash: which hook this address of code is in. No lock and no allocation: the client is failing.
    bool HookAt(const void* address, char* out, size_t size) {
        DWORD64 base = 0;
        const RUNTIME_FUNCTION* function = RtlLookupFunctionEntry(std::bit_cast<uint64_t>(address), &base, nullptr);

        // A function that calls nothing and keeps nothing on the stack has no entry: a short way before the address is near enough.
        const uint8_t* const at = static_cast<const uint8_t*>(address);
        const uint8_t* const start = function ? std::bit_cast<const uint8_t*>(base + function->BeginAddress) : at - 64;
        const uint8_t* const end = function ? std::bit_cast<const uint8_t*>(base + function->EndAddress) : at + 1;

        for (const std::unique_ptr<Place>& place : s_places) {
            for (const Hook& hook : place->hooks) {
                const uint8_t* const mine = AsBytes(hook.mine);

                if (mine >= start && mine < end) {
                    snprintf(out, size, "this is the hook of %s on %s", hook.who.c_str(), place->name);
                    return true;
                }
            }
        }

        return false;
    }

    bool HookOn(size_t which, char* out, size_t size) {
        for (const std::unique_ptr<Place>& place : s_places) {
            if (which < place->hooks.size()) {
                snprintf(out, size, "hook: %s on %s", place->hooks[which].who.c_str(), place->name);
                return true;
            }

            which -= place->hooks.size();
        }

        return false;
    }

    const ext_hooks_api g_hooks = {
        sizeof(ext_hooks_api),
        EXT_HOOKS_VERSION,
        ApiFind,
        ApiDescribe,
        ApiAttach,
        ApiDetach,
    };
}
