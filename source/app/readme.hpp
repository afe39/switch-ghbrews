#pragma once
// Funzioni pure per README e immagini (senza rete né UI, provabili anche sul Mac).

#include <string>
#include <vector>

namespace readme {

std::string base64Decode(const std::string& in);

// Immagini del README in ordine di apparizione, con URL assoluti, senza badge e SVG.
// rawBase: cartella del README su raw.githubusercontent.com, con la "/" finale.
std::vector<std::string> images(const std::string& md, const std::string& rawBase, const std::string& repo,
                                size_t maxCount);

// Primi paragrafi di testo del README, senza markdown/HTML, al massimo maxChars caratteri.
std::string summary(const std::string& md, size_t maxChars);

// Ridimensiona un'immagine RGBA dentro un quadrato size x size, centrata, bordi trasparenti.
std::vector<unsigned char> fitSquare(const unsigned char* src, int w, int h, int size);

}  // namespace readme
