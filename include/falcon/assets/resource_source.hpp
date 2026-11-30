#pragma once

#include "falcon/assets/resource_location.hpp"
#include "falcon/assets/zip_archive.hpp"

#include <filesystem>
#include <memory>
#include <optional>
#include <vector>

namespace falcon {

// One resource pack's files. A location like minecraft:textures/gui/title/minecraft.png is
// <pack>/assets/minecraft/textures/gui/title/minecraft.png inside the pack. Reading is thread-safe.
class ResourceSource {
public:
    virtual ~ResourceSource() = default;
    [[nodiscard]] virtual bool contains(const ResourceLocation& loc) const = 0;
    [[nodiscard]] virtual std::optional<std::vector<unsigned char>> read(
        const ResourceLocation& loc) const = 0;
};

// A pack that is a folder.
[[nodiscard]] std::shared_ptr<const ResourceSource> makeDirectoryPack(std::filesystem::path packRoot);
// A pack that is a .zip (see ZipArchive: nothing is loaded until a file is asked for). `prefix` is a folder inside the zip
// ("overlay_1/"), which is how an overlay of a pack is opened.
[[nodiscard]] std::shared_ptr<const ResourceSource> makeZipPack(ZipArchive zip, std::string prefix = {});
// A pack with its overlays: a file is looked for in the overlays first, the last of them first, and then in the pack itself
// (OverlayMetadata: an overlay replaces the files under it, for the pack formats it says it is for).
[[nodiscard]] std::shared_ptr<const ResourceSource> makeOverlayPack(std::vector<std::shared_ptr<const ResourceSource>> overlays,
                                                                    std::shared_ptr<const ResourceSource> base);

}  // namespace falcon
