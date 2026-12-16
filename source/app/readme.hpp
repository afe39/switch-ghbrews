#pragma once
// Pure functions for READMEs and images (no network or UI, testable on a desktop too).

#include <string>
#include <vector>

namespace readme {

std::string base64Decode(const std::string& in);

// README images in order of appearance, with absolute URLs, without badges and SVGs.
// rawBase: folder of the README on raw.githubusercontent.com, with the trailing "/".
std::vector<std::string> images(const std::string& md, const std::string& rawBase, const std::string& repo,
                                size_t maxCount);

// First text paragraphs of the README, without markdown/HTML, at most maxChars characters.
std::string summary(const std::string& md, size_t maxChars);

// Resizes an RGBA image into a size x size square, centered, with transparent borders.
std::vector<unsigned char> fitSquare(const unsigned char* src, int w, int h, int size);

}  // namespace readme
