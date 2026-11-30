#include "falcon/shaderpacks/modrinth.hpp"

#include "falcon/assets/image_decode.hpp"
#include "falcon/platform/http.hpp"
#include "falcon/util/log.hpp"

#include <nlohmann/json.hpp>

#include <algorithm>
#include <atomic>
#include <cctype>
#include <condition_variable>
#include <deque>
#include <fstream>
#include <functional>
#include <mutex>
#include <set>
#include <thread>

namespace falcon {
namespace {

// "https://host[:port]/path?query" taken apart (the launcher's own parser is not compiled on Windows).
struct Url {
    std::string host;
    std::string path = "/";
};

bool parseUrl(const std::string& url, Url& out) {
    const std::string scheme = "https://";
    if (url.compare(0, scheme.size(), scheme) != 0) return false;
    const std::string rest = url.substr(scheme.size());
    const std::size_t slash = rest.find('/');
    out.host = rest.substr(0, slash);
    out.path = slash == std::string::npos ? "/" : rest.substr(slash);
    const std::size_t colon = out.host.find(':');
    if (colon != std::string::npos) out.host.erase(colon);
    return !out.host.empty();
}

// Percent-encodes everything a query value cannot carry as it is.
std::string percentEncode(const std::string& text) {
    static const char* const kHex = "0123456789ABCDEF";
    std::string out;
    for (unsigned char c : text) {
        if (std::isalnum(c) != 0 || c == '-' || c == '_' || c == '.' || c == '~') {
            out.push_back(static_cast<char>(c));
        } else {
            out.push_back('%');
            out.push_back(kHex[c >> 4]);
            out.push_back(kHex[c & 15]);
        }
    }
    return out;
}

std::string descriptionOf(const nlohmann::json& hit) {
    if (!hit.contains("description") || !hit["description"].is_string()) return {};
    return hit["description"].get<std::string>();
}

}  // namespace

struct ModrinthShaders::State {
    std::mutex mutex;
    std::condition_variable wake;
    std::deque<std::function<void()>> jobs;
    std::vector<ShaderListing> results;
    bool resultsReady = false;
    std::string resultsError;
    std::string installedId;
    std::string installError;
    bool installReady = false;
    std::vector<std::pair<std::string, Image>> images;
    std::set<std::string> picturesAsked;  // URLs already downloaded (or being downloaded)
    int running = 0;
    bool stop = false;

    void post(std::function<void()> job) {
        std::lock_guard<std::mutex> lock(mutex);
        jobs.push_back(std::move(job));
        wake.notify_one();
    }
};

ModrinthShaders::ModrinthShaders() : state_(std::make_shared<State>()) {
    // One worker, one request at a time: Modrinth asks for no more than a few requests a second.
    std::thread([state = state_] {
        for (;;) {
            std::function<void()> job;
            {
                std::unique_lock<std::mutex> lock(state->mutex);
                state->wake.wait(lock, [&] { return state->stop || !state->jobs.empty(); });
                if (state->stop) return;
                job = std::move(state->jobs.front());
                state->jobs.pop_front();
                ++state->running;
            }
            job();
            {
                std::lock_guard<std::mutex> lock(state->mutex);
                --state->running;
            }
        }
    }).detach();
}

ModrinthShaders::~ModrinthShaders() {
    std::lock_guard<std::mutex> lock(state_->mutex);
    state_->stop = true;
    state_->wake.notify_all();
}

void ModrinthShaders::search(std::string query) {
    // The pictures of the previous search are not the next one's; the screen keys its textures by URL.
    state_->post([state = state_, query = std::move(query)] {
        const std::string facets = percentEncode("[[\"project_type:shader\"]]");
        Url url;
        if (!parseUrl("https://api.modrinth.com", url)) return;
        url.path = "/v2/search?limit=12&index=downloads&facets=" + facets;
        if (!query.empty()) url.path += "&query=" + percentEncode(query);
        const HttpAnswer answer = httpsRequestPatient("GET", url.host, url.path);
        std::vector<ShaderListing> hits;
        std::string error;
        if (answer.status != 200) {
            error = answer.status == 0 ? (answer.error.empty() ? "Modrinth could not be reached." : answer.error)
                                       : "Modrinth answered " + std::to_string(answer.status) + ".";
            if (answer.status == 429 || answer.status >= 500) error = busyAnswerWords(answer);
        } else {
            const nlohmann::json json = nlohmann::json::parse(answer.body, nullptr, false);
            if (!json.is_object() || !json.contains("hits") || !json["hits"].is_array()) {
                error = "Modrinth's answer was not a list of shaders.";
            } else {
                for (const nlohmann::json& hit : json["hits"]) {
                    if (!hit.is_object() || !hit.contains("project_id") || !hit["project_id"].is_string()) continue;
                    ShaderListing listing;
                    listing.projectId = hit["project_id"].get<std::string>();
                    listing.title = hit.contains("title") && hit["title"].is_string() ? hit["title"].get<std::string>() : listing.projectId;
                    listing.description = descriptionOf(hit);
                    if (hit.contains("downloads") && hit["downloads"].is_number_integer()) listing.downloads = hit["downloads"].get<long long>();
                    if (hit.contains("icon_url") && hit["icon_url"].is_string()) listing.iconUrl = hit["icon_url"].get<std::string>();
                    // The first gallery picture is the project's banner (Modrinth's own card art).
                    // Modrinth returns gallery as an array of URL strings (not objects).
                    if (hit.contains("gallery") && hit["gallery"].is_array()) {
                        for (const nlohmann::json& picture : hit["gallery"]) {
                            std::string bannerUrl;
                            if (picture.is_string()) {
                                bannerUrl = picture.get<std::string>();
                            } else if (picture.is_object() && picture.contains("url") && picture["url"].is_string()) {
                                bannerUrl = picture["url"].get<std::string>();
                            } else {
                                continue;
                            }
                            if (listing.bannerUrl.empty()) listing.bannerUrl = std::move(bannerUrl);
                        }
                    }
                    hits.push_back(std::move(listing));
                    if (hits.size() >= 12) break;
                }
            }
        }
        {
            std::lock_guard<std::mutex> lock(state->mutex);
            state->results = std::move(hits);
            state->resultsError = std::move(error);
            state->resultsReady = true;
        }
        // The pictures of the cards, one request each, cached across searches.
        std::vector<std::pair<std::string, std::string>> wanted;  // URL, small first
        {
            std::lock_guard<std::mutex> lock(state->mutex);
            for (const ShaderListing& listing : state->results) {
                for (const std::string& imageUrl : {listing.iconUrl, listing.bannerUrl}) {
                    if (imageUrl.empty() || state->picturesAsked.contains(imageUrl)) continue;
                    state->picturesAsked.insert(imageUrl);
                    wanted.emplace_back(imageUrl, imageUrl == listing.iconUrl ? "icon" : "banner");
                }
            }
        }
        for (const auto& [imageUrl, kind] : wanted) {
            Url pictureUrl;
            if (!parseUrl(imageUrl, pictureUrl)) continue;
            const HttpAnswer picture = httpsRequest("GET", pictureUrl.host, pictureUrl.path);
            if (picture.status != 200) {
                falcon::log::line("modrinth: picture %s: status %d %s\n", imageUrl.c_str(), picture.status, picture.error.c_str());
                continue;
            }
            const std::vector<unsigned char> pictureBytes(picture.body.begin(), picture.body.end());
            auto decoded = decodePng(pictureBytes);
            if (!decoded || decoded->empty()) decoded = decodeImageWithSystem(pictureBytes);  // (WebP, JPEG)
            if (!decoded || decoded->empty()) continue;
            // Banners are drawn a third of their width: a huge one is a waste of memory, so it is halved until it fits.
            while (!decoded->empty() && (decoded->width > 512 || decoded->height > 512)) {
                Image half;
                half.width = std::max(1, decoded->width / 2);
                half.height = std::max(1, decoded->height / 2);
                half.rgba.assign(static_cast<std::size_t>(half.width) * static_cast<std::size_t>(half.height) * 4u, 0);
                for (int y = 0; y < half.height; ++y) {
                    for (int x = 0; x < half.width; ++x) {
                        const std::size_t from = (static_cast<std::size_t>(y * 2) * static_cast<std::size_t>(decoded->width) + static_cast<std::size_t>(x * 2)) * 4;
                        const std::size_t to = (static_cast<std::size_t>(y) * static_cast<std::size_t>(half.width) + static_cast<std::size_t>(x)) * 4;
                        std::copy(decoded->rgba.begin() + static_cast<std::ptrdiff_t>(from), decoded->rgba.begin() + static_cast<std::ptrdiff_t>(from + 4),
                                  half.rgba.begin() + static_cast<std::ptrdiff_t>(to));
                    }
                }
                *decoded = std::move(half);
            }
            (void)kind;
            std::lock_guard<std::mutex> lock(state->mutex);
            state->images.emplace_back(imageUrl, std::move(*decoded));
        }
    });
}

void ModrinthShaders::install(const ShaderListing& listing, std::filesystem::path directory) {
    state_->post([state = state_, listing, directory = std::move(directory)] {
        std::string error;
        std::string installed;
        Url versionsUrl;
        if (!parseUrl("https://api.modrinth.com", versionsUrl)) return;
        versionsUrl.path = "/v2/project/" + listing.projectId + "/version";
        const HttpAnswer versions = httpsRequestPatient("GET", versionsUrl.host, versionsUrl.path);
        if (versions.status != 200) {
            error = versions.status == 0 ? "Modrinth could not be reached." : "Modrinth answered " + std::to_string(versions.status) + ".";
            if (versions.status == 429 || versions.status >= 500) error = busyAnswerWords(versions);
        }
        std::string fileUrl;
        std::string fileName;
        if (error.empty()) {
            const nlohmann::json json = nlohmann::json::parse(versions.body, nullptr, false);
            if (json.is_array() && !json.empty() && json.front().contains("files") && json.front()["files"].is_array()) {
                for (const nlohmann::json& file : json.front()["files"]) {
                    if (!file.is_object() || !file.contains("url") || !file["url"].is_string()) continue;
                    fileUrl = file["url"].get<std::string>();
                    fileName = file.contains("filename") && file["filename"].is_string() ? file["filename"].get<std::string>() : listing.title + ".zip";
                    break;
                }
            }
            if (fileUrl.empty()) error = "the project has no downloadable version.";
        }
        if (error.empty()) {
            Url file;
            if (!parseUrl(fileUrl, file)) {
                error = "the download address is not an https one.";
            } else {
                const HttpAnswer download = httpsRequest("GET", file.host, file.path);
                if (download.status != 200) {
                    error = "the download failed (" + std::to_string(download.status) + ").";
                } else {
                    // A name that is safe on every file system, and a pack name if the file has none.
                    std::string name;
                    for (unsigned char c : fileName) {
                        if (c == '/' || c == '\\' || c == ':' || c < 32) continue;
                        name.push_back(static_cast<char>(c));
                    }
                    if (name.empty()) name = listing.title + ".zip";
                    std::error_code ec;
                    std::filesystem::create_directories(directory, ec);
                    const std::filesystem::path target = directory / name;
                    std::ofstream out(target, std::ios::binary | std::ios::trunc);
                    if (!out) {
                        error = "the pack could not be written to " + directory.string();
                    } else {
                        out.write(download.body.data(), static_cast<std::streamsize>(download.body.size()));
                        out.close();
                        if (!out) {
                            error = "the pack could not be written to " + directory.string();
                        } else {
                            installed = name;
                        }
                    }
                }
            }
        }
        std::lock_guard<std::mutex> lock(state->mutex);
        state->installedId = installed;
        state->installError = std::move(error);
        state->installReady = true;
    });
}

bool ModrinthShaders::takeResults(std::vector<ShaderListing>& out, std::string& error) {
    std::lock_guard<std::mutex> lock(state_->mutex);
    if (!state_->resultsReady) return false;
    out = state_->results;
    error = state_->resultsError;
    state_->resultsReady = false;
    return true;
}

bool ModrinthShaders::takeInstall(std::string& installedId, std::string& error) {
    std::lock_guard<std::mutex> lock(state_->mutex);
    if (!state_->installReady) return false;
    installedId = state_->installedId;
    error = state_->installError;
    state_->installReady = false;
    return true;
}

std::vector<std::pair<std::string, Image>> ModrinthShaders::takeImages() {
    std::lock_guard<std::mutex> lock(state_->mutex);
    std::vector<std::pair<std::string, Image>> out = std::move(state_->images);
    state_->images.clear();
    return out;
}

bool ModrinthShaders::busy() const {
    std::lock_guard<std::mutex> lock(state_->mutex);
    return state_->running > 0;
}

}  // namespace falcon
