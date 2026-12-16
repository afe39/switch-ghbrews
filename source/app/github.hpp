#pragma once
// Accesso all'API GitHub. Tutte le funzioni sono bloccanti: vanno chiamate
// dal thread di lavoro (brls::async), mai dal thread della UI.

#include <functional>
#include <string>
#include <vector>

namespace gh {

struct Asset {
    std::string name, url;
    double size = 0;
    int downloads = 0;
};

struct Release {
    std::string tag, name, date, body;
    bool prerelease = false;
    std::vector<Asset> assets;
};

struct RepoHit {
    std::string fullName, description, language, url;
    int stars = 0;
    std::string relTag, relDate;  // ultima release
    int relState = 0;             // 1 = ok, 2 = nessuna release, -1 = errore
    int relWanted = 0;            // file .nro/.nsp nell'ultima release
};

// Esito di una chiamata: ok, oppure messaggio d'errore leggibile.
struct Status {
    bool ok = true;
    long http = 200;
    std::string error;
    bool rateLimited() const { return http == 403 || http == 429; }
};

Status releases(const std::string& repo, std::vector<Release>& out, int perPage = 50);
Status releaseByTag(const std::string& repo, const std::string& tag, Release& out);
// ultima release, prerelease comprese
Status latestRelease(const std::string& repo, Release& out, bool& none);

// Ricerca per nome; poi carica l'ultima release di ogni risultato e ordina
// dalla più recente. progress(i, n, nome) viene chiamata dal thread di lavoro.
Status search(const std::string& query, std::vector<RepoHit>& out, int& totalCount,
              const std::function<void(int, int, const std::string&)>& progress);

// Homebrew più popolari: repository con i topic degli homebrew Switch, per stelle,
// con l'ultima release di ognuno. onHit riceve ogni repo tenuto appena verificato;
// progress e onHit vengono chiamate dal thread di lavoro.
Status popular(std::vector<RepoHit>& out, const std::function<void(int, int, const std::string&)>& progress,
               const std::function<void(const RepoHit&)>& onHit);

// Solo la ricerca, senza release (per la scansione della SD)
Status searchRaw(const std::string& query, std::vector<RepoHit>& out, int perPage);

// "owner/repo" da testo libero o URL github.com; false se non valido
bool normalizeRepo(const std::string& in, std::string& out);

std::string fileExt(const std::string& name);  // minuscolo, senza punto
bool isWanted(const std::string& name);         // .nro / .nsp
std::string humanSize(double bytes);

// dove salvare un asset di un repo
std::string destDir(const std::string& repo, const std::string& assetName);

}  // namespace gh
