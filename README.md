# sit2chd
Turn retro Mac game archives into bootable CHDs for MAME.

Download: https://github.com/Starman99x/sit2chd/releases/latest

## SUPPORTED FORMATS: 

`.sit` `.hqx` `.bin` `.cpt`

*Uncompressed .chd files can also be given, to compress them.*

## REQUIREMENTS:

- Everything from [The Unarchiver's Windows command line tools](https://cdn.theunarchiver.com/downloads/unarWindows.zip).
- **chdman.exe** from the official [Windows MAME download](https://www.mamedev.org), or from [here](https://sourceforge.net/projects/openrom-binaries/files/windows/x86_64/chdman.exe/download) as a standalone download.
- The required tools can live in current **sit2chd** folder or any subfolder. *You can also set custom paths in **sit2chd.ini**.*
- For the template; you need a clean bootable Mac system disk (`mac750.chd` is recommended).
- Open **sit2chd.ini** and set `template=path/to/mac750.chd`.


## USAGE:

- Drag one or more files, or a folder of them, onto **sit2chd.exe**.
- Or open **sit2chd.exe**, paste (or drop) a path into the window and press Enter. *Put quotes around each path if you paste several at once*.

In the CHD modes each archive becomes its own CHD, named after the file.
A folder is converted in one batch (its subfolders are not searched).
CHDs are saved to the folder set by `output=path/to/output` in **sit2chd.ini**. If that is empty, an "output" folder is created next to **sit2chd.exe**.

### CHOICES:

*Asked after you give **sit2chd.exe** files, press Enter for option 1*

**Mode**:
1. Auto launch: new CHD, the game starts at boot.
2. Desktop: new CHD, the game folder is on the Mac desktop and does not auto launch.
3. Extract only: unpack into a folder per archive. No CHD, template or chdman needed.
   Mac resource forks are saved as separate .rsrc files, so extracted Mac apps
   cannot be run directly from that folder.

**Format** (modes 1 and 2):
1. Compressed CHD, ready to play.
2. Uncompressed CHD `Name.work.chd`, for installing into.

## INSTALLER GAMES:

*Games that require installation into the hdd after being uncompressed.*

1. Convert the Mac game archive with "**Desktop**" and "**Uncompressed**".
2. Boot `Name.work.chd` and run the installer. *See below for auto launch setup*.
3. Use Special > Shut Down.
4. Drop `Name.work.chd` onto **sit2chd.exe**. It writes a compressed `Name.chd` to the output folder (`Name-compressed.chd` if that name is taken). The work file stays.

### AUTO LAUNCH AFTER INSTALLING:

Compressing does not make the game start at boot. Do this inside the Mac emulation,
while still booted from `Name.work.chd`, before you compress:

1. Open the folder where the game was installed.
2. Click the game's application once (not the installer or a document).
3. Choose File > Make Alias.
4. Open the hard disk, then System Folder.
5. Drag the alias onto the Startup Items folder.
6. Choose Special > Restart and check that the game starts by itself.
7. Choose Special > Shut Down, or quit the game first and then shut down.

To turn auto launch off, move the alias out of Startup Items and into the Trash.
If you already compressed, make the alias in `Name.work.chd` and compress again.
Delete or rename the old `Name.chd` first to reuse its name, and delete its old
diff file (`MAME/diff`).

## NOTES:
- The template .chd is never modified. It should not already contain the game.
- Only changes stored inside the template .chd are copied, not those in MAME's diff folder.
- An existing CHD or extracted folder is never overwritten; delete or move it to convert again.
- If you rebuild a game, delete its old diff file first (MAME's diff folder).
- Installer-only games and copy protection are not handled.
- CLI options: --template --output --mode autolaunch|desktop|extract --compress yes|no --app --name (--name: single file only)
- The **sit2chd.exe** is unsigned, so Windows may warn before running it.

---

#### CREDITS:
- Includes **libhfs** (hfsutils 3.2.6, GPL v2).
- Made with **Claude** by **Starman99x**.
