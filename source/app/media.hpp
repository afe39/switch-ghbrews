#pragma once
// Repository image and description.
// Image: icon of the installed .nro, otherwise the first image of the README, otherwise
// the owner's avatar. Description: GitHub's one plus the first paragraphs of the README.
// Everything is kept in sdmc:/config/ghbrews/media, so it is downloaded only once.
// Call the functions from the UI thread; loading happens on the worker thread,
// one repository per job, so other work (releases, downloads) does not wait long in the queue.

#include <functional>
#include <string>

#include "ui.hpp"

namespace media {

static const int ICON_SIZE = 96;

// icon texture (0 if not ready yet or missing); the first use starts loading it
int repoIcon(const std::string& repo);

// starts loading with priority (repo page just opened)
void requestNow(const std::string& repo);

bool ready(const std::string& repo);  // description loaded (even if empty)
std::string description(const std::string& repo);
std::string summary(const std::string& repo);

// called on the UI thread every time something new arrives
void listen(Alive alive, std::function<void()> cb);

}  // namespace media
