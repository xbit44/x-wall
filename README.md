# X-Wall

A local one-liner wall for Windows, Linux and FreeBSD BBSs. Callers can leave a short message, preview pipe colors as they type, and read the latest posts from other callers.

**Original LolWall by Craig Hendricks (CodeFenix) of [ConstructiveChaos BBS](https://conchaos.synchro.net).** The original design, JavaScript implementation, animated wall, live editor and message format are his work. X-Wall is an independent C++17 port of [LolWall for Synchronet](https://github.com/codefenix-dev/LolWall-sbbs), maintained by xbit with assistance from OpenAI Codex.

![X-Wall in SyncTERM with Add something? and No selected](screens/wall.png)

## Install

Package revision **1.0.1-r1** contains the same executable as 1.0.1. Existing 1.0.1 installations need no update. For BBS file lists, use the attached platform archive or the flat `X-Wall-1.0.1-r1-Source.zip`. Each includes `FILE_ID.DIZ` at the root.

1. [Download a release](https://github.com/xbit44/x-wall/releases/latest) for your BBS host. Windows uses x86. Linux and FreeBSD each have i386 and amd64 builds. Choose amd64 on 64-bit Unix hosts without 32-bit compatibility.
2. Create `Doors\x-wall` on Windows or `doors/x-wall` on Linux and FreeBSD. Extract the platform archive directly into that folder and keep the `art/` subdirectory. Give the BBS account write access to the x-wall directory. Use a separate drop-file directory for each node.
3. For a local preview, run `x-wall.exe /L` on Windows or `./x-wall /L` on Unix from the extracted folder. Local mode can write real posts. Never configure /L for callers.

For Spitfire-X, add a native door under **SFXConfig → Doors → Main Doors**. Choose Socket, DOOR32.SYS, Node Directory, Binary I/O off and Command shell off.

| Host | Start-up directory | Command |
| --- | --- | --- |
| Windows | `Doors\x-wall` | `x-wall.exe --drop "%D\DOOR32.SYS"` |
| Linux and FreeBSD | `doors/x-wall` | `x-wall --drop "%D/DOOR32.SYS"` |

Add the door to a menu. For automatic display before the main menu, select **Run automatically on → Logon**. Turn on **Event only** to hide the manual entry. The [Sysop guide](SYSOP.txt) covers standard I/O, DOORDROP.INI, other BBS launchers, compatible drop files, and moving existing LolWall posts. Other BBSs must supply a supported drop format and a working I/O stream.

## Post a line

Press **Y** to write or **Enter** to skip. Use arrows, Space or Tab to move the blue highlight between fixed answers. The first prompt defaults to No and the final confirmation defaults to Yes. Pipe colors such as `|09` and `|14` do not count against the default 60 visible characters. Press **Enter** to review, then **Enter** to save or **N** to cancel.

![The live color preview in SyncTERM](screens/editor.png)

The wall shows the latest 14 entries by default and keeps older posts in `x-wall.dat`. Back up that file before upgrading. Edit [x-wall.ini](x-wall.ini) for access levels, read-only aliases, colors and row limits. To customize the artwork, supply a complete CP437 ANSI or MSG frame or replace just the header or box. The door reads changes on its next launch.

## Source and credits

See [build and test instructions](BUILD.txt), [credits](CREDITS.txt), the [original MIT license](LICENSE) and the [native support license](LICENSE-support). The [upstream folder](upstream) preserves CodeFenix's original source and documentation for reference. X-Wall runs without Synchronet, JavaScript or an SFX SDK.
