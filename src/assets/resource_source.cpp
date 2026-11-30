#include "falcon/assets/resource_source.hpp"

#include <fstream>
#include <iterator>
#include <system_error>

namespace falcon {
namespace fs = std::filesystem;
namespace {

class DirectoryPack final : public ResourceSource {
public:
    explicit DirectoryPack(fs::path root) : root_(std::move(root)) {}

    bool contains(const ResourceLocation& loc) const override {
        std::error_code ec;
        return fs::is_regular_file(path(loc), ec);
    }

    std::optional<std::vector<unsigned char>> read(const ResourceLocation& loc) const override {
        std::ifstream in(path(loc), std::ios::binary);
        if (!in) return std::nullopt;
        return std::vector<unsigned char>(std::istreambuf_iterator<char>(in),
                                          std::istreambuf_iterator<char>());
    }

private:
    [[nodiscard]] fs::path path(const ResourceLocation& loc) const {
        return root_ / "assets" / loc.ns / fs::path(loc.path);
    }

    fs::path root_;
};

class ZipPack final : public ResourceSource {
public:
    ZipPack(ZipArchive zip, std::string prefix) : zip_(std::move(zip)), prefix_(std::move(prefix)) {}

    bool contains(const ResourceLocation& loc) const override { return zip_.contains(name(loc)); }

    std::optional<std::vector<unsigned char>> read(const ResourceLocation& loc) const override {
        return zip_.read(name(loc));
    }

private:
    [[nodiscard]] std::string name(const ResourceLocation& loc) const {
        return prefix_ + "assets/" + loc.ns + "/" + loc.path;
    }

    ZipArchive zip_;
    std::string prefix_;
};

// A pack and its overlays: OverlayMetadata puts an overlay's files over the pack's own for the formats it is for, and the
// overlays later in the list win over the earlier ones.
class OverlayPack final : public ResourceSource {
public:
    OverlayPack(std::vector<std::shared_ptr<const ResourceSource>> overlays, std::shared_ptr<const ResourceSource> base)
        : overlays_(std::move(overlays)), base_(std::move(base)) {}

    bool contains(const ResourceLocation& loc) const override {
        for (const auto& overlay : overlays_) {
            if (overlay->contains(loc)) return true;
        }
        return base_->contains(loc);
    }

    std::optional<std::vector<unsigned char>> read(const ResourceLocation& loc) const override {
        for (auto it = overlays_.rbegin(); it != overlays_.rend(); ++it) {
            if (auto bytes = (*it)->read(loc)) return bytes;
        }
        return base_->read(loc);
    }

private:
    std::vector<std::shared_ptr<const ResourceSource>> overlays_;
    std::shared_ptr<const ResourceSource> base_;
};

}  // namespace

std::shared_ptr<const ResourceSource> makeDirectoryPack(fs::path packRoot) {
    return std::make_shared<DirectoryPack>(std::move(packRoot));
}

std::shared_ptr<const ResourceSource> makeZipPack(ZipArchive zip, std::string prefix) {
    return std::make_shared<ZipPack>(std::move(zip), std::move(prefix));
}

std::shared_ptr<const ResourceSource> makeOverlayPack(std::vector<std::shared_ptr<const ResourceSource>> overlays,
                                                      std::shared_ptr<const ResourceSource> base) {
    if (overlays.empty()) return base;
    return std::make_shared<OverlayPack>(std::move(overlays), std::move(base));
}

}  // namespace falcon
