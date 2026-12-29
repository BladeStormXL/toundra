#include "game/extensions/Common.h"
#include <algorithm>
#include <bit>
#include <cstring>
#include <memory>
#include <ranges>
#include <span>
#include <windows.h>
#include <tlhelp32.h>
#include "engine/storm/MachineState.h"
#include "game/ecs/Ecs.h"
#include "game/extensions/HookListFormat.h"

// The table "hooks": a function of an extension in the place of one of the client. cmake/Hooks.cmake says how the functions are compiled
// for it, third-party/hook-list makes the list of their names.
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

        // The list in the program, where the system put it with the rest: nothing is read of it but what a search touches.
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
            return std::bit_cast<Code>(address);
        }

        uint8_t* AsBytes(Code code) {
            return std::bit_cast<uint8_t*>(code);
        }

        uint8_t* Program() {
            return std::bit_cast<uint8_t*>(GetModuleHandleW(nullptr));
        }

        template <class T> const T* Seen(const void* base, size_t offset) {
            return std::bit_cast<const T*>(static_cast<const uint8_t*>(base) + offset);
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

        // The sections of the program.
        std::span<const IMAGE_SECTION_HEADER> Sections() {
            const uint8_t* const base = Program();
            const size_t headers = Seen<IMAGE_DOS_HEADER>(base, 0)->e_lfanew;
            const auto* const pe = Seen<IMAGE_NT_HEADERS>(base, headers);
            return { Seen<IMAGE_SECTION_HEADER>(base, headers + offsetof(IMAGE_NT_HEADERS, OptionalHeader) + pe->FileHeader.SizeOfOptionalHeader), pe->FileHeader.NumberOfSections };
        }

        bool ListOpen() {
            if (s_list.wasSought) {
                return s_list.head != nullptr;
            }

            s_list.wasSought = true;
            const uint8_t* const base = Program();
            const auto sections = Sections();
            const auto section = std::ranges::find_if(sections, [](const IMAGE_SECTION_HEADER& one) { return !memcmp(one.Name, HookList::SECTION, sizeof(one.Name)); });

            if (section == sections.end()) {
                Say(EXT_LOG_ERROR, "there is no list of the functions in the program: no hook by name");
                return false;
            }

            const auto* const head = Seen<HookList::Header>(base, section->VirtualAddress);
            const uint64_t whole = section->Misc.VirtualSize;

            if (whole < sizeof(*head) || memcmp(head->magic, HookList::MAGIC, sizeof(head->magic)) || sizeof(*head) + head->entries * uint64_t{ sizeof(HookList::Entry) } + head->textSize != whole || !IsOfThisProgram(*head)) {
                Say(EXT_LOG_ERROR, "the list of the functions in the program is not whole, or is that of another build: no hook by name");
                return false;
            }

            s_list.head = head;
            s_list.entries = Seen<HookList::Entry>(head, sizeof(*head));
            s_list.texts = Seen<char>(head, sizeof(*head) + head->entries * sizeof(HookList::Entry));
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

        // Writes what a thread may be running over: whole, or not at all. False when Windows does not let it be written.
        template <class T> bool WriteCode(uint8_t* at, T value) {
            DWORD before = 0;

            if (!VirtualProtect(at, sizeof(T), PAGE_EXECUTE_READWRITE, &before)) {
                return false;
            }

            std::atomic_ref<T>(*std::bit_cast<T*>(at)).store(value);
            VirtualProtect(at, sizeof(T), before, &before);
            FlushInstructionCache(GetCurrentProcess(), at, sizeof(T));
            return true;
        }

        constexpr uint64_t UNTOUCHED = 0x9090909090909090ull; // the free bytes, as the compiler left them
        constexpr uint16_t NOTHING = 0x9066;   // 66 90
        constexpr uint16_t JUMP_BACK = 0xF6EB; // EB F6, to entry - 8
        constexpr uint64_t JUMP = 0x9066FFFFFFF225FFull; // FF 25 F2 FF FF FF, by the address at entry - 16

        template <class T> bool Holds(const uint8_t* at, T value) {
            return !memcmp(at, &value, sizeof(value));
        }

        // Whether the place at this entry holds what the build put there, or what our hooks did: another program may hook functions too, and
        // two that write over each other end in a crash.
        bool IsAsWeLeft(const uint8_t* entry, const Place* place) {
            const uint64_t address = entry - Program();
            const auto holds = [address](const IMAGE_SECTION_HEADER& one) {
                return one.Characteristics & IMAGE_SCN_MEM_EXECUTE && address >= one.VirtualAddress + 16ull && address + 2 <= uint64_t{ one.VirtualAddress } + one.Misc.VirtualSize;
            };

            if (address % 16 || std::ranges::none_of(Sections(), holds)) {
                return false;
            }

            return Holds(entry, place && !place->hooks.empty() ? JUMP_BACK : NOTHING) && Holds(entry - 8, place ? JUMP : UNTOUCHED) && (place || Holds(entry - 16, UNTOUCHED));
        }

        bool Aim(const Place& place, Code first) {
            return WriteCode(place.entry - 16, std::bit_cast<uint64_t>(first));
        }

        // Each hook goes on to the one after it, the last to the function. From the last to the first, so that a call that comes in the
        // meantime finds its way.
        bool Chain(Place& place) {
            Code next = AsCode(place.entry + 2);

            for (auto hook = place.hooks.rbegin(); hook != place.hooks.rend(); ++hook) {
                std::atomic_ref<Code>(*hook->next).store(next);
                next = hook->mine;
            }

            return Aim(place, next);
        }

        // Gives a place these hooks for those it has. False when its code cannot be written: then nothing has changed.
        bool SetHooks(Place& place, std::vector<Hook> hooks) {
            place.hooks.swap(hooks);
            const uint16_t before = hooks.empty() ? NOTHING : JUMP_BACK;
            const uint16_t after = place.hooks.empty() ? NOTHING : JUMP_BACK;

            // A thread between the entry and the jump still finds the function at the address. What another program wrote at the entry in the
            // meantime stays there.
            if (Chain(place) && (before == after || !Holds(place.entry, before) || WriteCode(place.entry, after))) {
                return true;
            }

            place.hooks.swap(hooks);
            Chain(place);
            return false;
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
                case EXT_HOOK_KEPT: return "it decides what the script of an addon may do, or draws the world";
                case EXT_HOOK_COPIED: return "it is written inline, and some of its callers may hold a copy of it";
                case EXT_HOOK_SEVERAL: return "functions of several files have this name, write File.cpp!name";
                case EXT_HOOK_VARIADIC: return "it takes a varying number of arguments";
                case EXT_HOOK_NO_LIST: return "there is no list of the functions";
                case EXT_HOOK_NOT_NOW: return "not on this thread, or not at this moment";
                case EXT_HOOK_ALTERED: return "its code is not as this client was built, or cannot be written: another program may have hooked it";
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

            const std::string by = who && *who ? who : "an extension without a name";
            const auto refuse = [&](uint32_t why) {
                if (OnMainThread()) {
                    Say(EXT_LOG_WARNING, by + " is not put on " + (name ? name : "?") + ": " + Reason(why));
                }

                return why;
            };

            if (const uint32_t why = !mine || !next || most >= EXT_HOOKS_MOST ? EXT_HOOK_ARGUMENT : Find(name, signature, found); why != EXT_HOOK_CAN) {
                return refuse(why);
            }

            uint8_t* const entry = Program() + found->address;
            Place* place = PlaceAt(entry);

            if (!IsAsWeLeft(entry, place)) {
                return refuse(EXT_HOOK_ALTERED);
            }

            if (!place) {
                SetCallNotes({ HookAt, HookOn });
                auto made = std::make_unique<Place>(entry, NameOf(*found), FileOf(*found), found->line);

                // Nobody jumps here yet.
                if (!Aim(*made, AsCode(entry + 2)) || !WriteCode(entry - 8, JUMP)) {
                    return refuse(EXT_HOOK_ALTERED);
                }

                place = s_places.emplace_back(std::move(made)).get();
            }

            std::vector<Hook> hooks = place->hooks;
            const auto at = std::find_if(hooks.begin(), hooks.end(), [order](const Hook& one) { return one.order >= order; });
            hooks.insert(at, { ++s_lastNumber, order, by, mine, next });

            if (!SetHooks(*place, std::move(hooks))) {
                return refuse(EXT_HOOK_ALTERED);
            }

            if (const HMODULE module = ModuleOf(AsBytes(mine)); module && std::find(s_modules.begin(), s_modules.end(), module) == s_modules.end()) {
                s_modules.push_back(module);
            }

            if (hook) {
                *hook = s_lastNumber;
            }

            SayHooks(*place);
            return EXT_HOOK_CAN;
        }

        int ApiDetach(uint32_t number) {
            if (!OnMainThread()) {
                return 0;
            }

            for (const std::unique_ptr<Place>& place : s_places) {
                std::vector<Hook> hooks = place->hooks;

                if (std::erase_if(hooks, [number](const Hook& hook) { return hook.number == number; })) {
                    const bool isOff = SetHooks(*place, std::move(hooks));
                    SayHooks(*place);
                    return isOff;
                }
            }

            return 0;
        }

        // ---- When the DLL goes

        // Whether another thread is in the code of one of these modules, or will come back to it: any address of it on its stack counts, so
        // that the answer errs on the side of keeping the code. So does a thread that cannot be looked at.
        bool IsInUse(const std::vector<HMODULE>& modules) {
            std::vector<std::pair<uint64_t, uint64_t>> ranges;

            for (const HMODULE module : modules) {
                const auto* const base = std::bit_cast<const uint8_t*>(module);
                const auto* const pe = Seen<IMAGE_NT_HEADERS>(base, Seen<IMAGE_DOS_HEADER>(base, 0)->e_lfanew);
                const uint64_t start = std::bit_cast<uint64_t>(module);
                ranges.push_back({ start, start + pe->OptionalHeader.SizeOfImage });
            }

            const HANDLE threads = CreateToolhelp32Snapshot(TH32CS_SNAPTHREAD, 0);

            if (threads == INVALID_HANDLE_VALUE) {
                return true;
            }

            THREADENTRY32 one{};
            one.dwSize = sizeof(one);
            BOOL more = Thread32First(threads, &one);
            bool inUse = !more;

            for (; more && !inUse; more = Thread32Next(threads, &one)) {
                if (one.th32OwnerProcessID != GetCurrentProcessId() || one.th32ThreadID == GetCurrentThreadId()) {
                    continue;
                }

                const HANDLE thread = OpenThread(THREAD_SUSPEND_RESUME | THREAD_GET_CONTEXT, FALSE, one.th32ThreadID);

                inUse = true;

                if (!thread) {
                    break;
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
        bool areOff = true;

        for (const std::unique_ptr<Place>& place : s_places) {
            areOff &= place->hooks.empty() || SetHooks(*place, {});
        }

        if (!areOff) {
            Ecs::ExtensionHostKeepLoaded("a hook of the extension host cannot be taken away: left loaded");
            return;
        }

        // A call that began before ends in a moment; one that waits for something does not.
        for (int i = 0; !s_modules.empty(); i++) {
            if (!IsInUse(s_modules)) {
                // Their code may go, and with it what the next look would read.
                s_modules.clear();
            } else if (i == 100) {
                Ecs::ExtensionHostKeepLoaded("a hook of the extension host still runs on another thread: left loaded");
                break;
            } else {
                Sleep(10);
            }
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
