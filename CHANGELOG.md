# Changelog

## 0.3.0

- Renamed from GH Browser to GHBrews: the app is now `ghbrews.nro`, its data lives in `sdmc:/config/ghbrews` (moved automatically from `sdmc:/config/ghbrowser`) and new downloads go to `sdmc:/ghbrews/`.
- The UI is now in English, with Italian as a second language chosen from the console language (borealis i18n, `resources/i18n/<locale>/app.json`).
- The console version picks English or Italian the same way.
- Source comments, logs and documentation are in English.

## 0.2.0

First public release.

- Popular, Search and Installed tabs.
- Release and file browsing, background download queue.
- Update checks and one-button updates for tracked homebrew.
- SD scan to match existing `.nro` files with their GitHub repositories.
- Direct launch of installed `.nro` files from hbmenu.
- Repository icons and README summaries, cached on the SD card.
