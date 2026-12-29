# Toundra

**A modern 64-bit client for World of Warcraft 3.3.5a, made to be modded.**

Toundra plays the game you know from Wrath of the Lich King (build 12340) on an engine that belongs to today: 64 bits, Vulkan, every core of
the processor, and doors made on purpose for those who want to change the game.

**[Install it](INSTALL.md)** · [Work on it](DEVELOPMENT.md) · [Where it comes from](#where-it-comes-from) · [What is in place](#what-is-in-place)

> Toundra holds no game data. You need your own World of Warcraft 3.3.5a (12340) client.

## Where it comes from

In 2010, Wrath of the Lich King ran on a 32-bit program made for the computers of its time.

**[wowdecomp](https://github.com/T1ti/wowdecomp)**, by T1ti and its contributors, reconstructed the source code of that program, function by
function, from the program itself. It is a decompilation, and it made a complete and playable client. Toundra starts from there and would not
exist without that work.

From that base we took another road. wowdecomp shows how the client was; Toundra turns it into the client it could be today. Part after part,
the old code gives way to code of our own, and what is replaced is deleted. Much of the original structure is still there, and many names in
the sources are still those of 2010.

## What is in place

### The engine

- **64 bits only.** The memory limit of the old client is gone.
- **Vulkan** in place of Direct3D 9 and OpenGL.
- **The work is shared between the cores**: animations, particles, and what units ask of the world when they move.
- **An entity system** holds players, creatures and objects, and extensions can build on it.
- **A sound engine of our own**, with 3D placement and reverb, from stereo to 7.1.
- **Reports you can read** when something goes wrong: a crash says where it happened, and in which extension.

### The picture

- **Newer files are read as they are.** Models, buildings, terrain and data tables of much later versions of the game work beside those of
  3.3.5a. Nothing is converted.
- **Modern lighting**, shadows, water, fog and smooth edges, with levels of detail that fade instead of jumping.
- **It is up to you.** The effects have their settings, from a small card to a large one.

### Made to be modded

- **Extensions** plug into the client through [WarcraftXL](https://github.com/WarcraftXL): interface, network messages, items, spells, sounds,
  characters, scenes, data of their own on any unit.
- **Hooks by name.** An extension can stand in front of nearly any function of the client and never writes an address. What draws the world
  and what protects the player from addons stay closed.
- **Addons of 3.3.5a** keep working, with the same protections.

## On the way

- **A game that downloads while you play**, from a server that each community can host for itself. The client already starts from an empty
  folder this way; what is left is to make the wait invisible in the game.
- **Every graphics choice in the game's own settings window.**
- **More old code replaced by new.**

## Is it for me?

| You are | Start here |
|---|---|
| A player | [INSTALL.md](INSTALL.md). There is no ready-made package yet: the guide shows how to build the program, step by step |
| A server owner | The same guide, then [Your own name](INSTALL.md#your-own-name) |
| A modder | [Extensions and hooks](DEVELOPMENT.md#extensions) |
| A developer | [DEVELOPMENT.md](DEVELOPMENT.md) |

Toundra is young and changes every day. Expect rough edges, keep your old client beside it, and tell us what breaks.

## Thanks

- **T1ti** and everyone behind [wowdecomp](https://github.com/T1ti/wowdecomp), and its [Discord](https://discord.gg/DsZMGUD8aT)
- [binana](https://github.com/thunderbrewhq/binana), [thunderbrew](https://github.com/thunderbrewhq/thunderbrew) and
  [whoa](https://github.com/whoahq/whoa)
- TOMRUS, for the initial IDB
- The authors of the libraries in `third-party/`, each with its licence beside it ([more](DEVELOPMENT.md#third-party-software))
- Everyone who has reported bugs, and the WoW modding community

## Good to know

Toundra is an independent project made by fans. It is not made, approved or supported by Blizzard Entertainment. World of Warcraft and
Wrath of the Lich King are trademarks of Blizzard Entertainment, Inc.

No licence has been chosen yet for the code of the project. The libraries keep their own.
