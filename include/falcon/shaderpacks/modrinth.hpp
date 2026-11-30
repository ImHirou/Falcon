#pragma once

#include "falcon/assets/image.hpp"

#include <filesystem>
#include <memory>
#include <string>
#include <utility>
#include <vector>

namespace falcon {

// One shader project of Modrinth's catalogue: what the Shaders page shows in a card.
struct ShaderListing {
    std::string projectId;
    std::string title;
    std::string description;
    std::string iconUrl;
    std::string bannerUrl;
    long long downloads = 0;
};

// The Modrinth catalogue's shader projects and their downloads, on a thread of its own so the
// screen never waits on the network: a search or an install is asked for, and its result is taken
// (once) on the screen's thread. Pictures come back decoded and are uploaded to the GPU by the
// screen, which is the only place with a GL context.
class ModrinthShaders {
public:
    ModrinthShaders();
    ~ModrinthShaders();
    ModrinthShaders(const ModrinthShaders&) = delete;
    ModrinthShaders& operator=(const ModrinthShaders&) = delete;

    // The most downloaded shader projects matching `query` (empty: the most downloaded of all).
    void search(std::string query);
    // Downloads the project's newest version into `directory`; takeInstall() reports its file name.
    void install(const ShaderListing& listing, std::filesystem::path directory);

    // True once, when a search has finished: its hits, or the reason it failed.
    bool takeResults(std::vector<ShaderListing>& out, std::string& error);
    // True once, when an install has finished: the pack's file name in the folder, or the error.
    bool takeInstall(std::string& installedId, std::string& error);
    // The pictures downloaded since the last call: URL and pixels, to be uploaded by the screen.
    std::vector<std::pair<std::string, Image>> takeImages();
    // A search or an install is still running.
    [[nodiscard]] bool busy() const;

private:
    struct State;
    std::shared_ptr<State> state_;
};

}  // namespace falcon
