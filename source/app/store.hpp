#pragma once
// Stato condiviso dell'app (tracking degli installati) e operazioni che lo modificano.
// Tutte le funzioni qui vanno chiamate dal thread della UI.

#include <functional>
#include <string>
#include <vector>

#include "github.hpp"
#include "installed.h"
#include "ui.hpp"

namespace store {

void init();

// notifica le view interessate che il tracking è cambiato
void changed();
void listen(Alive alive, std::function<void()> cb);

// chiede conferma e scarica l'asset, poi aggiorna il tracking
void download(const std::string& repo, const std::string& tag, const gh::Asset& asset);

// download in background (in coda, uno alla volta)
struct DownloadInfo {
    std::string name, repo, text;  // quello in corso; text = avanzamento
    int queued = 0;                // altri in coda
};
bool downloadStatus(DownloadInfo& out);                       // false se nessun download
void listenDownloads(Alive alive, std::function<void()> cb);  // avanzamento, sul thread UI
void showDownload();                                          // riapre il dialog di quello in corso
int downloadsPending();
void stopDownloads();  // uscita: interrompe e attende il thread dei download

// se sulla SD c'è già un .nro del repo non tracciato, lo aggiunge al tracking
void adoptExisting(Alive alive, const std::string& repo, const std::vector<gh::Release>& releases);

// controlla gli aggiornamenti di tutti i tracciati; progress(i, n, repo) sul thread UI
void checkUpdates(Alive alive, std::function<void(int, int, const std::string&)> progress,
                  std::function<void(const std::string& error)> done);

// aggiorna una voce: se la nuova release ha un solo file con la stessa estensione lo scarica,
// altrimenti chiama chooseFrom con la release per far scegliere l'utente
void updateEntry(Alive alive, int index, std::function<void(const std::string&, const gh::Release&)> chooseFrom);

// aggiunge al tracking un .nro trovato sulla SD (chiamata sul thread UI)
void track(const std::string& repo, const std::string& tag, const std::string& file, const std::string& path,
           const std::string& ext);

// cambia la release registrata per una voce (repo, ext), lasciando il resto com'è
void retag(const std::string& repo, const std::string& ext, const std::string& tag);

// helper filesystem (thread qualsiasi)
void mkdirs(const std::string& path);
bool fileExists(const std::string& path);
std::string safeFilename(const std::string& name);

}  // namespace store
