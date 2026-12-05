#pragma once

#include <functional>
#include <string>
#include <vector>

class wxFrame;

namespace neoupdate {
using RestartDecision = std::function<void(bool)>;
using PrepareRestart = std::function<void(RestartDecision)>;

struct Package {
    // An empty name uses the application/repository name, as in existing tools.
    std::string application;
    // Exact filenames beside the Windows GUI that must update with it.
    std::vector<std::string> windowsCompanions;
};

void install(wxFrame& frame, const char* application, const char* version,
             PrepareRestart prepareRestart = {}, Package package = {});
}
