<p align="center">
  <img src="icon.svg" width="128" alt="GHBrews">
</p>

<h1 align="center">GHBrews</h1>

<p align="center">
  Find, download and keep Nintendo Switch homebrew up to date straight from GitHub, on the console.
</p>

---

GHBrews is a Switch homebrew app that uses the GitHub API to find homebrew repositories, browse their releases and download their `.nro` and `.nsp` files to the SD card. It then keeps track of what you installed and tells you when a new version is out.

## Features

- **Popular**: the most starred homebrew, taken from repositories with the `nintendo-switch-homebrew` and `switch-homebrew` topics, with the latest release of each. They show up one at a time as they are checked; the last list is saved and refreshed with `X`. The ones you already have are marked, with a notice when a new version is available.
- **Search**: search by name with the system keyboard, with results sorted by most recent release. Typing `owner/repo` or a github.com link opens that repository directly.
- **Runnable homebrew only**: both Popular and Search keep only repositories with at least one `.nro` or `.nsp` in their latest release.
- **Releases and files**: for every repository it lists the releases (prereleases included) and the files of each one: by default only `.nro` and `.nsp`, press `Y` to see them all.
- **Background downloads**: downloads are queued and fetched one at a time while you keep browsing. Hide the progress dialog with `B` or *Hide*; in Installed a row shows the running download and `A` reopens it (also to cancel it).
- **Installed**: the list of what you downloaded, with update checks and one-button updates. Results appear as they come in and are kept between sessions. If the new release has several candidate files, the app lets you choose.
- **From the repository page**: if the repository is installed, `R` marks the selected release as the installed one, `ZR` launches the `.nro` and `-` deletes the file.
- **SD scan**: matches the `.nro` files already on your SD card with their GitHub repositories, reading name, author and version from the NACP, so they stay up to date even if you did not download them with the app.
- **Direct launch**: launches an installed `.nro` without going back to hbmenu.
- **Previews**: for every repository it shows the `.nro` icon (or the first image of the README, or else the author's avatar) and a summary of the README. Everything is cached on the SD card.
- **Languages**: English, and Italian when the console is set to Italian.

### Shortcuts in Installed

`R`, `ZR` and `-` also work on the page of an installed repository.

| Button | Action |
|--------|--------|
| `X`    | check for updates |
| `Y`    | actions menu |
| `R`    | change the recorded release |
| `ZR`   | launch the `.nro` |
| `-`    | delete the file from the SD (and the entry from the list) |

## Where files go

| What | Path |
|------|------|
| `.nro` | `sdmc:/switch/<repo-name>/` |
| `.nsp` | `sdmc:/ghbrews/nsp/` |
| other files | `sdmc:/ghbrews/downloads/` |
| app data (installed list, cache, log, `crash.txt`) | `sdmc:/config/ghbrews/` |

App data lives outside `/switch` on purpose, so hbmenu does not list it. If the app finds the data folder of older versions (`sdmc:/config/ghbrowser` or `sdmc:/switch/ghbrowser`), it moves it automatically.

## Installation

Copy `ghbrews.nro` to `sdmc:/switch/` and launch it from hbmenu. **Launch** is only available when the app is started from hbmenu: with other loaders the option does not show up.

It is better to open hbmenu in application mode (hold `R` while starting a game) rather than from the album: if the app crashes you go back to Home, while in applet mode a crash may require rebooting the console. On a crash the app tries to write registers and backtrace to `sdmc:/config/ghbrews/crash.txt`.

## Building

You need [devkitPro](https://devkitpro.org/wiki/Getting_Started) with the Switch packages (`switch-dev`, `switch-curl` and the borealis dependencies, deko3d included).

```sh
git clone --recursive https://github.com/afe39/switch-ghbrews.git
cd switch-ghbrews
/opt/devkitpro/portlibs/switch/bin/aarch64-none-elf-cmake -B build -DPLATFORM_SWITCH=ON -DUSE_DEKO3D=ON
make -C build ghbrews.nro
```

`aarch64-none-elf-cmake` is usually not in the `PATH`, hence the full path. Sources are collected with a glob: after adding a `.cpp` file, run cmake again.

If you already cloned the repository without `--recursive`, fetch the library with `git submodule update --init`.

The GUI is built on [borealis](https://github.com/xfangfang/borealis), xfangfang's fork, included as a submodule in `library/borealis`. For now the app only builds for Switch.

### Translations

UI texts live in `resources/i18n/<locale>/app.json`. `en-US` is the default and the fallback for missing strings; `it` is used when the console language is Italian. To add a language, copy `en-US/app.json` into a folder named after the borealis locale (for example `fr`, `de`, `es`) and translate the values, keeping the `{}` placeholders.

### GitHub token (optional)

Without authentication the GitHub API allows only a few requests per hour, and searches and update checks hit the limit quickly. To raise it you can build the app with a [personal access token](https://github.com/settings/tokens), even one without any permission. There are two ways:

- the `GHB_TOKEN` environment variable;
- a `github_token.txt` file in the project root, with the token on the first line (the file is already in `.gitignore`).

The token is read when you run `cmake`, so run it again after changing it. The `GitHub token: included` message in the cmake output confirms the token was picked up.

> ⚠️ The token ends up inside the binary. Do not distribute an `.nro` built with your personal token.

## Console version

The `console/` folder holds an earlier, more minimal version of the app with a text interface (libnx + console). It builds with the standard devkitPro Makefile:

```sh
make -C console
```

## Project layout

```
source/core/   C: HTTP (libcurl), JSON, NRO/NACP reading, installed tracking, log
source/app/    C++: GitHub API, borealis UI, downloads, SD scan, previews
resources/     view XML, translations, images, deko3d shaders
console/       text version
library/       borealis (submodule)
```
