# Installing Toundra

[Back to the presentation](README.md)

There is no ready-made package yet, so you build the program yourself. It takes four tools and one command. You do not need to know how to
program.

## 1. What you need

**To play**

- Windows 10 or 11, 64 bits
- A graphics card and a driver with **Vulkan 1.3**. Update your driver first
- Your own World of Warcraft **3.3.5a (build 12340)** client

**To build**

| Tool | Where to put it |
|---|---|
| [Git for Windows](https://gitforwindows.org/) | Default choices. It brings *Git Bash*, used below |
| [CMake](https://cmake.org/download/) 3.21 or newer | Let the installer add it to the `PATH` |
| [Ninja](https://github.com/ninja-build/ninja/releases) | Unpack it in `%LOCALAPPDATA%\Programs\ninja` |
| [llvm-mingw](https://github.com/mstorsjo/llvm-mingw/releases), the `ucrt-x86_64` archive | Unpack it so that you have `%LOCALAPPDATA%\Programs\llvm-mingw\bin` |
| [Vulkan SDK](https://vulkan.lunarg.com/sdk/home) | Default choices |

`%LOCALAPPDATA%` is a folder of your Windows account: type it as it is in the address bar of the file explorer.

## 2. Build the program

Open **Git Bash** in the folder where you want the sources, then:

```bash
git clone <address of this repository> toundra
cd toundra
./build.sh
```

The address is under the green **Code** button of the project's page. At the end, the folder `bin/Win` holds the program:

| File | |
|---|---|
| `Toundra.exe` | The game |
| `Toundra.map` | Makes a crash report readable. Keep it beside the program |
| `XvidDecoder.dll` | Plays the game's films |

## 3. Put it with your game

1. **Make a copy of your 3.3.5a folder.** Toundra gets a folder of its own and your old client stays as it is.
2. Copy the three files above into that copy, beside the `Data` folder.
3. Open `Data\<language>\realmlist.wtf` (`enUS`, `frFR`...) with Notepad and write the address of your server:

   ```
   SET realmList "address.of.your.server"
   ```

4. Start `Toundra.exe`.

At the first start, a window prepares the programs of your graphics card. It is done once, and again after some updates. Let it finish.

## 4. Extensions (optional)

Without extensions the client plays the 3.3.5a game. To use some, put `WarcraftXL64.dll` beside `Toundra.exe` and each extension in the
`Extensions` folder. Only extensions made for 64 bits work; those of the 32-bit client do not.

## Your own name

You may rename `Toundra.exe`, for instance to `MyServer.exe`: nothing depends on its name. The window still says Toundra. To change that
too, build with the name: `./build.sh -DTOUNDRA_NAME=MyServer` makes `MyServer.exe` and `MyServer.map`.

## Updating

```bash
cd toundra
git pull
./build.sh
```

Then copy the three files again. Your settings, addons and screenshots are not touched.

## When something goes wrong

| What you see | What to do |
|---|---|
| The game says that it found no card with Vulkan 1.3 | Update the driver of your graphics card. If it does not help, the card is too old |
| "No server is set" | Write the address in `realmlist.wtf`, step 3 |
| `Ninja not found`, or the compiler is not found | Look at the folders of step 1 |
| The game closes by itself | The folder `Errors` holds a report. Join it to your message, with what you were doing. Read it first: it names your folders and settings |

Going back is simple: your old client is still in its own folder.
