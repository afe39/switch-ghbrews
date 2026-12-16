<p align="center">
  <img src="icon.svg" width="128" alt="GH Browser">
</p>

<h1 align="center">GH Browser</h1>

<p align="center">
  Cerca, scarica e tieni aggiornati gli homebrew per Nintendo Switch direttamente da GitHub, dalla console.
</p>

---

GH Browser è un'app homebrew per Switch che usa l'API di GitHub per trovare i repository degli homebrew, sfogliarne le release e scaricarne i file `.nro` e `.nsp` sulla SD. Poi tiene traccia di ciò che hai installato e ti avvisa quando esce una versione nuova.

## Funzionalità

- **Popolari**: gli homebrew più stellati, presi dai repository con i topic `nintendo-switch-homebrew` e `switch-homebrew`, con l'ultima release di ognuno.
- **Cerca**: ricerca per nome con la tastiera di sistema. I risultati sono ordinati dalla release più recente.
- **Release e file**: per ogni repository mostra l'elenco delle release (prerelease comprese) e i file di ciascuna: di default solo `.nro` e `.nsp`, con `Y` si vedono tutti.
- **Download in background**: i download vanno in coda e si scaricano uno alla volta mentre continui a navigare.
- **Installati**: l'elenco di ciò che hai scaricato, con il controllo degli aggiornamenti e l'aggiornamento con un tasto. Se la nuova release ha più file candidati, l'app ti fa scegliere.
- **Scansione della SD**: abbina ai repository GitHub gli `.nro` che hai già sulla SD, leggendo nome, autore e versione dal NACP, così li tiene aggiornati anche se non li hai scaricati con l'app.
- **Avvio diretto**: avvia un `.nro` installato senza tornare all'hbmenu.
- **Anteprime**: per ogni repository mostra l'icona dell'`.nro` (oppure la prima immagine del README, o in mancanza l'avatar dell'autore) e un riassunto del README. Tutto resta in cache sulla SD.

### Scorciatoie negli Installati

| Tasto | Azione |
|-------|--------|
| `X`   | controlla gli aggiornamenti |
| `Y`   | menu delle azioni |
| `R`   | cambia la release registrata |
| `ZR`  | avvia l'`.nro` |
| `-`   | rimuove dal tracciamento |

## Dove salva i file

| Cosa | Percorso |
|------|----------|
| `.nro` | `sdmc:/switch/<nome-repo>/` |
| `.nsp` | `sdmc:/ghbrowser/nsp/` |
| altri file | `sdmc:/ghbrowser/downloads/` |
| dati dell'app (installati, cache, log) | `sdmc:/config/ghbrowser/` |

I dati dell'app stanno fuori da `/switch` apposta, così l'hbmenu non li elenca. Se trova la vecchia cartella `sdmc:/switch/ghbrowser`, l'app la sposta in automatico.

## Installazione

Copia `ghbrowser.nro` in `sdmc:/switch/` e avvialo dall'hbmenu. Per usare **Avvia** bisogna lanciare l'app dall'hbmenu: con altri loader l'opzione non compare.

## Compilazione

Serve [devkitPro](https://devkitpro.org/wiki/Getting_Started) con i pacchetti per Switch (`switch-dev`, `switch-curl` e le dipendenze di borealis, deko3d compreso).

```sh
git clone --recursive <url-del-repo>
cd switch-ghbrowser
aarch64-none-elf-cmake -B build -DPLATFORM_SWITCH=ON -DUSE_DEKO3D=ON
make -C build ghbrowser.nro
```

Se hai già clonato il repository senza `--recursive`, scarica la libreria con `git submodule update --init`.

La GUI si appoggia a [borealis](https://github.com/xfangfang/borealis), nella versione di xfangfang, che è incluso come submodule in `library/borealis`. Per ora l'app si compila solo per Switch.

### Token GitHub (facoltativo)

Senza autenticazione l'API di GitHub permette poche richieste all'ora, e con la ricerca e il controllo degli aggiornamenti il limite arriva presto. Per alzarlo puoi compilare l'app con un [personal access token](https://github.com/settings/tokens), anche senza alcun permesso. Hai due modi per farlo:

- la variabile d'ambiente `GHB_TOKEN`;
- un file `github_token.txt` nella root del progetto, con il token sulla prima riga (il file è già in `.gitignore`).

Il token viene letto quando lanci `cmake`, quindi se lo cambi devi rilanciarlo. Il messaggio `Token GitHub: incluso` nell'output di cmake conferma che il token è stato preso.

> ⚠️ Il token finisce dentro il binario. Non distribuire un `.nro` compilato con il tuo token personale.

## Versione console

La cartella `console/` contiene una versione precedente dell'app, più essenziale, con interfaccia testuale (libnx + console). Si compila con il Makefile standard di devkitPro:

```sh
make -C console
```

## Struttura del progetto

```
source/core/   C: HTTP (libcurl), JSON, lettura NRO/NACP, tracciamento degli installati, log
source/app/    C++: API GitHub, interfaccia borealis, download, scansione della SD, anteprime
resources/     XML delle viste, traduzioni, immagini, shader deko3d
console/       versione testuale
library/       borealis (submodule)
```
