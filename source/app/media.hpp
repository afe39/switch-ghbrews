#pragma once
// Immagine e descrizione dei repository.
// Immagine: icona dell'.nro installato, altrimenti la prima immagine del README, altrimenti
// l'avatar dell'owner. Descrizione: quella di GitHub più i primi paragrafi del README.
// Tutto resta in sdmc:/config/ghbrowser/media, così si scarica una volta sola.
// Le funzioni vanno chiamate dal thread della UI; il caricamento avviene sul thread di lavoro,
// un repository per job, così gli altri lavori (release, download) non restano in coda a lungo.

#include <functional>
#include <string>

#include "ui.hpp"

namespace media {

static const int ICON_SIZE = 96;

// texture dell'icona (0 se non ancora pronta o assente); al primo uso ne avvia il caricamento
int repoIcon(const std::string& repo);

// avvia il caricamento con precedenza (pagina del repo appena aperta)
void requestNow(const std::string& repo);

bool ready(const std::string& repo);  // descrizione caricata (anche se vuota)
std::string description(const std::string& repo);
std::string summary(const std::string& repo);

// chiamata sul thread della UI ogni volta che arriva qualcosa di nuovo
void listen(Alive alive, std::function<void()> cb);

}  // namespace media
