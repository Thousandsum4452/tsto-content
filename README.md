# TSTO Content 2.1

Gets the content files for The Simpsons: Tapped Out onto a PS Vita for [TSTO Vita](https://github.com/Thousandsum4452/tsto-vita). It downloads them **the way your own downloader script says**
(`downloadDlcs.py`), or puts files in place that you copied to the card yourself, and says which are missing or damaged. There is nothing of the game in it,
nothing of the script, and no address: that comes from your script.

## Download

1. Get `tsto-content-2.1.vpk` from the [download page](https://github.com/Thousandsum4452/tsto-content/releases) and install it with VitaShell. It takes the place of an older TSTO Content.
2. Get `downloadDlcs.py` from [DLC-Downloader](https://github.com/TappedOutReborn/DLC-Downloader) by TappedOutReborn and copy it to `ux0:data/tsto-vita`. **When a newer script comes out, copy it over the old one.** The app needs no update for that.
3. Put the Vita on Wi-Fi and start the app. The top line shows the script it found. Choose what to download, the languages, then **Start the download**.

Version 2.1 was tried on a real PS Vita: with Lite all 1048 files came down (773 MB), none failed, and TSTO Vita found them all.

| Choice | What comes |
| --- | --- |
| Lite | what the game needs on the Vita, about 800 MB |
| As the script says | every version, in the languages and sizes set at the top of your script |
| Full | every version in every size, up to 30 GB; the game uses no more of it than Lite brings |

- **Get the missing files** downloads only what TSTO Vita, or the check in this app, found to be missing.
- Files that are there already: the app asks whether to keep or replace them. Damaged ones are always downloaded again.
- Stopped halfway, it goes on from there the next time. Without Wi-Fi it waits.
- Triangle turns the screen off while it downloads, any button turns it on again. Don't press the PS button: the download runs only in the app.
- The script isn't run. The app reads these settings from it: `BASE_URL`, `LANGUAGE`, `TIER`, `ALL_LANGUAGES`, `ALL_TIERS`. The address has to begin with `http://`;
  with `https://` the app says that it can't.

## Your own files

1. Copy your files to any folder in `ux0:data/tsto-vita`, as `.zip` files, not unpacked: `DLCIndex.zip`, the index of version 4.69 (`DLCIndex-v4_69_...zip`)
   and the packages. The folders they are in don't matter. (A folder beside it works too when its name has "tsto", "simpsons", "tapped" or "dlc" in it.)
2. Start the app and choose **Put my files in place**. **Only check them** does the same without moving anything.

What a file is, the index says: its name, and the checksum of the list inside it. So a file with a wrong name or half a file isn't taken for a good one.

- Nothing is deleted. A damaged file that is in the way goes to `ux0:data/tsto-vita/_damaged/`. Second copies and files that the game doesn't use on the Vita stay where they are.
- The game takes menus of the size "iphone" and pictures of the size "25" there. If you only have a missing package in another size, the app says so.
- `missing-content.txt` lists what is missing, `content-report.txt` what was done with each file, `content-log.txt` is the log. All are in `ux0:data/tsto-vita`.

## Building

`make VITASDK=/path/to/vitasdk` (needs zlib). `sh tests/run.sh` runs the tests on a PC (gcc, zlib, Python 3).

| File | What it does |
| --- | --- |
| `src/script.c` | reads the settings out of the user's script |
| `src/wants.c`, `src/job.c` | which files a choice means; the download, on its own threads |
| `src/http.c`, `src/md5.c` | downloading a file, checking it |
| `src/download.c` | the screens of the download |
| `src/arrange.c` | the user's own files: find, recognise, move, list what is missing |
| `src/index.c`, `src/zip.c` | read the index and zip files; the same as in TSTO Vita |
| `src/main.c`, `src/ui.c` | the screens |

## Credits

- **[DLC-Downloader](https://github.com/TappedOutReborn/DLC-Downloader)** by **TappedOutReborn** (GPL 3) is what the download in this app is based on. Thank you for making it, and for keeping it up to date! You bring its script, `downloadDlcs.py`, yourself, and the app does what the script says. Nothing of the script is in this app.
- The font is DejaVu Sans Mono.

TappedOutReborn didn't make or check TSTO Content. Please don't take problems with it to them.

## Licence

Our own code is under the [MIT licence](LICENSE).

**This is an unofficial, free fan project.** *The Simpsons: Tapped Out* and The Simpsons belong to Electronic Arts and Disney. They didn't make, approve or support this project. PS Vita is a trademark of Sony Interactive Entertainment. No code, pictures, sounds or other files of the game are in this project.
