# Working on Toundra

[Back to the presentation](README.md) · [Installing](INSTALL.md)

[INSTALL.md](INSTALL.md) lists the tools and the build in one command. This page is for those who change the client or write for it.

## Building by hand

```bash
cmake -G Ninja -S . -B build/x64 -DCMAKE_BUILD_TYPE=Release --toolchain cmake/toolchain/llvm-mingw-x86_64.cmake
cmake --build build/x64 --target Toundra
```

`./build.sh --help` lists what the script does more: configuration, clean build, extra options, archive. A build inside the sources is
refused. The Vulkan SDK gives DXC, 1.9.2602 or later, for the client's own shaders. `LLVM_MINGW_ROOT` names another folder for the compiler.

| Configuration | Program, in `bin/Win` | For |
|---|---|---|
| `Release` | `Toundra.exe` | Players. No terminal, and no file in `Logs` while all goes well |
| `Debug` | `Toundra-debug.exe` | Development. A terminal, every log in `Logs`, the developer commands |

When the client crashes, both write a report and a dump in `Errors`: the error, the calls that led to it with the module of each, the
settings, the loaded modules. The report of `Toundra.exe` ends with the first and the last lines of its logs, which it kept in memory;
`Toundra.map`, made with it, gives the functions at its addresses. `Toundra-debug.exe` also writes `Logs/crash.log` and `Logs/crash.dmp`,
with functions and lines.

## Options

| CMake option | Default | Effect |
|---|---|---|
| `TOUNDRA_NAME` | `Toundra` | The name of the program: its files, its window, what it says at the login and in its messages. The finished program may also be renamed: it finds its files, its hooks and its reports by its own path |
| `TOUNDRA_THIN_LTO` | `ON` | Optimize across files and libraries at the link of a Release build. `OFF`: the frame takes longer, but a changed file links in a second instead of five |
| `TOUNDRA_LTO_CACHE` | empty | Folder of the ThinLTO cache, which several build directories may share; also read from the environment variable of the same name. Empty: `lto-cache` in the build directory |
| `TOUNDRA_HOOKS` | `ON` | An extension can put a function of its own in front of nearly any function of the client, by its name. `cmake/Hooks.cmake` says which are left out |

## Extensions

The client loads one DLL by itself, `WarcraftXL64.dll`, from the folder of the program, and gives it its tables of C functions. Extensions are
written against [WarcraftXL](https://github.com/WarcraftXL), which hands these services on.

| Header | What it gives |
|---|---|
| `game/ecs/ext_host_api.h` | How the DLL is loaded, its stages, how it asks for a table |
| `game/ecs/ext_api.h` | The entities of the world: who is there, their position, auras and casts, data and systems of your own |
| `game/extensions/ext_tables.h` | Lua, interface, network, files, drawing, characters, spells, items, sound, scenes, hooks... |

A table keeps its members, their order and their meaning. What is new comes at its end, and its size tells.

### Hooks

An extension can put a function of its own in front of nearly any function of the client, by its name: to look, to change an argument or
a result, or to do the work instead. Left out are the drawing of the world and what is under it, and what decides what the script of an addon
may do; every reader of files is in. The program holds the list the client searches. The build writes the same for people, `Toundra.hooks.txt`,
and `third-party/hook-list` makes a C header of the functions you name. The table "hooks" of `game/extensions/ext_tables.h` says how to use them and what to respect.

For an extension in C++, `cmake --build build/x64 --target HookHeaders` makes the headers of all these functions, `bin/Toundra-hooks-<commit>.zip`.
They are those of this very build: one header for each source file, `wxl/hooks/<file>.hpp`, with the type, the name and the numbers of each
function. When several source files have one name, the folders above it that tell them apart come before: `wxl/hooks/win64/Log.hpp`.
`third-party/hook-list/headers-check.sh` checks them.

## Files from a storage

The files of the game can also come from a CASC storage, laid out as a TACT web server gives it (`v2/products/...` and the data
below it): from such a server, or from a folder. No MPQ archive is opened then. `storageFolder` goes before `storageAddress`,
and without both the client reads its archives. All are settings of `WTF/Config.wtf`, except `storageAddress`, `storageProduct` and
`storageKey`, which are kept in `realmlist.wtf` beside the program and nowhere else: without their line they are empty. The client writes a new
value back there, and one of `realmList` too, and leaves the other lines. In the world the settings that say where the files come
from are read only; the interface may change them at the login screen.

| Setting | Meaning |
|---|---|
| `storageFolder` | The folder that holds `v2`, a full path or one from the folder of the client |
| `storageAddress` | The web server, as `files.example.org` (https) or `http://127.0.0.1:8080`. What it gives is kept in `Data` |
| `storageProduct` | The product of the storage; empty when a folder has only one, or for `wow_335` of a server |
| `storageKey` | The fingerprint of the key the extensions of the server are signed with, 64 digits from 0 to f. Empty: the key the player accepted at the first start |
| `storageExtensions` | 1 (default): the extensions come from the server, when it has any. 0: `WarcraftXL64.dll` and `Extensions` are left to the player |
| `storageLooseFolders` | Folders with files that go before those of the storage, separated by `;`, the first one first. Each holds the tree of the game (`Interface\...`, `World\...`) |
| `storageDownload` | What is downloaded of the files the game does not need to start. 0 (default): those it reads. 1: all of them, while it is played. 2: all of them before it starts. With 1 and 2 they come only when the disk has room for all of them |
| `storageSpeedLimit` | Most KB downloaded each second, from 64 to 1000000; 0 (default): no limit |
| `storageSizeLimit` | Most GB the downloaded files may take, from 1 to 2000; 0 (default): no limit. Past it only what the game reads is downloaded; nothing is deleted |

The client sets these for a script to read, about once a second; they are not saved:

| Setting | Meaning |
|---|---|
| `storageState` | 0: the files come from no server. 1: nothing is to come. 2: files are coming. 3: the server does not answer. 4: the disk has no room for them; they come by themselves once it has |
| `storageDone`, `storageTotal` | MB that came, and MB in all, of the files that are downloaded while the game is played, or that would be with more room |
| `storageSpeed` | KB downloaded each second |
| `storageLanguages` | The languages of the storage, with a space between them. Each is a value for `locale`, which counts at the next start |

A script of the login screen or of the game has these too, about once a second at most:

| Event | Arguments |
|---|---|
| `STREAMING_ICON` | When it changes, what `GetFileStreamingStatus()` returns |
| `STORAGE_DOWNLOAD_UPDATE` | When something of it changed: `storageState`, `storageDone`, `storageTotal`, `storageSpeed` |

| Function | Returns |
|---|---|
| `GetFileStreamingStatus()` | 0: nothing comes. 1: files are coming. 2: something around the player waits for its file. 3: it waits, and the server is silent or the disk is full |
| `GetBackgroundLoadingStatus()` | 1 while the rest of the game comes, else 0 |
| `GetDownloadedPercentage()` | From 0 to 1, the share of `storageTotal` that came; 1 when nothing is to come |
| `GetAvailableBandwidth()` | What is downloaded now, in megabits a second |

`storageDownload`, `storageSpeedLimit` and `storageSizeLimit` count at once; the others at the next start. The files that must
be there before the login screen are chosen by the table of `game/app/FirstFiles.cpp`.

### Extensions from the server

A server can give `WarcraftXL64.dll` and the folders of `Extensions` with the game, as `Client\...` in its storage. The list
`Client\files.txt` names each one with its size and SHA-256, and `Client\files.sig` is its signature (ECDSA, P-256). `engine/programs`
says exactly what both look like; the client does nothing with a storage that has no list, nor with archives or `storageFolder`.

They are brought, checked and loaded in one start, after the storage is open and before `ext_host_start`:

- Nothing of the list is looked at before its signature is right, and it has to name the server and a build this client has reached.
  The player is asked once for each key. Another key, or an older set than the last one, stops the start with a text.
- Every file is checked at every start, and nobody can write to it from the check until it is loaded. The programs of the set are
  those of the list, all of them, or the start does not go on; what else the player has in `Extensions` is loaded beside them.
- `least-build` of the list counts commits: it is held against the number of the client, which is `git rev-list --count HEAD` where it
  was built and stands on the login screen. Build what you give to players from a whole clone: a shallow one has a smaller number, and
  a copy without git has 0, so that such a client is too old for every set.
- A set is replaced in one step: all files wait beside, checked, before the first one moves, and a change that was cut is ended or taken
  back before anything is loaded. When it cannot be, the start does not go on. What a former set had and this one does not goes in that step.
- A `.ini` is put there when there is none and belongs to the player from then on.
- `Extensions` and `Data\Extensions.server` have to be real folders. A link in the place of a folder of the set is moved away, and nothing is
  written or deleted where it leads.
- What the player had put in the place of a file of the set lies in `Data\Extensions.server\kept` afterwards, with a line in
  `Data\Extensions.server\log.txt`. Other folders of `Extensions` are not touched. Who works on an extension of the set uses `storageExtensions` 0.

The game is played while files are still to come. `SFile::WhereIs` says of each file whether there is none, it is not here yet, or it
is here, and once the login screen shows the main thread waits for none but those of a whole interface:

- The loading screen stays until the ground, the buildings and what one bumps into around the character are here, and its own body.
  Its bar follows the bytes, and Escape leads back to the character list.
- It comes back when the character gets ahead of the land or into a building that is still on its way, and for a floor that is a model,
  as a bridge or a transport, in two cases only: where the server puts the character, and where it is about to walk onto one that the
  game knows the size of (`game/app/ArrivalHold.cpp`). Who jumps or falls is never held for a model. While the server is silent or the
  disk is full, who stands on something is not held, nor is anybody for a model when there is land below. Escape asks for the logout;
  after three refusals the client leaves the realm.
- What the threads that load files need waits aside (`AsyncFileRead`) and goes on by itself when its bytes are here: a texture is
  missing or neutral until then, a creature or an object is not drawn, with its name and its health bar.
- A sound is not heard late; music and what is heard all the time start when their file is here. A film is skipped; the ways of the
  camera in the films of the engine are there before the login screen.
- Any other read of the main thread fails with `STORM_ERROR_NOT_READY` and has the file come for the next one who asks. The one that
  failed for want of an answer is asked for again after some minutes, the one no server has is not.
- An extension gets `EXT_FILE_COMING` from the files table for such a file on the main thread, and waits for it on another one.
- What the loading screen waits for comes first, then what is near, what is far, what the server says next, and the rest of
  `storageDownload` 1. What nobody wants any more is taken out (`game/world/map/GroundArrival.cpp`).

When the server does not answer, what is on the disk goes on being read and the rest comes when it answers again, without a new
start. `storageState` is 3 meanwhile, or 4 when the disk is full, and the player is told once which of the two, in the chat window or
on the loading screen. A player who closes the game does not wait for a file: the download is stopped first.

What no server names any more leaves the disk by itself (`engine/casc/download/StoreCleaner.h`): from ten minutes after the start, while nothing
is downloaded or read, a data file of `Data` that is dead for a quarter or more is emptied, 1 MB at a time, and the next start deletes it. It
takes 16 MB to win in all, and the room of one data file meanwhile, with 256 MB left beside it. Nothing is done when the server did not answer
at the start, when the lists of one of the servers in `Data\servers` are not whole, or when `Data` is a link. While another client of this
computer uses the folder nothing is emptied; an older client, or one on another computer, is not seen. What keeps their files safe is not
that count: a file is only emptied, and only deleted, by a client that can open it for itself alone. Only the numbered files of the store
ever go (`0000.data`, `0000.index`), and one stays when a file with its copies is missing or too short. The files of a server the player no longer uses stay: deleting its folder in
`Data\servers` gives them up.

At a first start without a `locale` line the language is the one of the system if the server has the game in it, else enUS if it
has that, else the first one it has.

`CascDownloadTest --serve <folder> [--port 8080] [--speed <KB/s for each connection>] [--damage <n>] [--hold <file>]` serves such a
folder on this computer; with `--damage`, one answer in n is damaged, and with `--hold`, the files named in that text file are late
until their names leave it. In a build with `TOUNDRA_DEBUG_FEATURES`, the environment variable
`WOW_STORAGE_KEEP_FREE` gives the MB the client leaves free on the disk, to see a full one, and `WOW_PLAIN_QUESTION` has the
question of the first start asked in the plain box of a system without the large buttons.

## Sound

The sound engine is in `engine/audio`: its own mixer for one to eight speakers, 3D placement, distance curve, limits,
effects and reverb, with
[miniaudio](https://github.com/mackron/miniaudio) 0.11.26 (public domain or MIT No Attribution, in
`third-party/miniaudio`) for the output device, the list of devices and the WAV, MP3, FLAC and Ogg Vorbis decoders.
`engine/audio/Audio.h` is the whole interface; `engine/audio/specification.md` says what the game asks of it and what
was measured. `engine/sound` is the layer the game talks to (handles, volume groups, fades, the cache of decoded
files). There is no voice chat capture or playback.

The sound can be checked without a sound device, through the environment:

| Variable | Effect |
|---|---|
| `WOW_SOUND_OUTPUT` | `null`: mix and drop; `wav:<path>`: mix into a WAV file; `devices:<path>`: the output devices are the names in that file, one a line, read again twice a second, and such a device drops the sound. No real device is opened |
| `WOW_SOUND_CHANNELS` | 1 to 8: the output channels of `null` and `wav:`; two without it |
| `WOW_SOUND_TRACE` | `<path>`: one line for each sound created, played, stopped and ended, with its time |
| `WOW_SOUND_REPLAY` | `<path>`: a list of sound commands with their times (format in `engine/sound/SoundProbe.cpp`) |
| `WOW_SOUND_AUDIT`, `WOW_SOUND_AUDIT_OUT` | a list of file names; each is decoded whole and described in the output file, then the client ends |

`AudioTest` (`cmake --build <build dir> --target AudioTest`) checks the engine alone: without arguments its own
checks, `bench [channels]` the mixing time, `scene [channels]` one number for the output of a fixed scene,
`decode <files>` the decoders, `compare <a.wav> <b.wav>` two recordings, `levels <a.wav>` each channel of one,
`starve <queue ms> <0|1> <seconds>` the frames a stand-in device lacks on two busy processors.

## Layout

| Path | Contents |
|---|---|
| `engine/` | The engine, one folder a part: `base`, `memory`, `math`, `platform`, `storm`, `core` (files, MPQ archives, threads), `casc` (storages in Blizzard's network format), `event`, `console`, `services`, `models` (M2), `audio`, `sound` |
| `engine/graphics/` | The Gx device and its Vulkan back end (`device/`), fonts, images, textures, particles, post effects, screen layers |
| `engine/ui/` | Frames, regions, widgets, animations, FrameScript (`script`), FrameXML (`xml`) |
| `game/app/` | Start-up, the client loop, hardware detection, the loading screen, the console, `WinMain` |
| `game/data/` | The tables of the game (`Tables.h` says how to ask and how to add one): the .dbc files, and the rows of newer tables an extension gives (`NewerTables.h`), the caches of server queries, names |
| `game/entities/` | Objects, units, players, items, game objects, movement, vehicles, their effects, the object manager |
| `game/network/` | Connection, login, Battle.net, downloads, Warden |
| `game/sound/`, `game/spells/` | Game sounds; spells, casts and their visuals |
| `game/ui/` | One folder a topic: `chat`, `quests`, `group`, `trade`, `map`, `character`, `action-bars`, `login`, ... |
| `game/world/` | The map, terrain, buildings, doodads, liquid, weather, lighting, shadows, visibility, queries, cameras, time |
| `third-party/` | Libraries linked from their upstream sources, `xvid-decoder` (x64 movie decoder that replaces the original 32-bit `DivxDecoder.dll`) and `hook-list` (makes the list of the functions that can be hooked) |
| `resources/`, `cmake/` | The executables' icon; the toolchain file and the build's scripts |

The CMake libraries keep the names of the original client's modules (`Storm`, `Gx`, `WorldClient`, ...) and do not
follow the folders one to one: the `CMakeLists.txt` of each engine library and `game/CMakeLists.txt` say which
folders and files a library takes.

## Third-party software

What is in `third-party/` keeps its own licence, in its folder. Among them, libexpat reads the XML of the interface, FreeType draws the
letters, PCRE2 matches the names and the chat, and libjpeg-turbo writes the screenshots.

This software is based in part on the work of the Independent JPEG Group.

Portions of this software are copyright © 2026 The FreeType Project (https://freetype.org). All rights reserved.

