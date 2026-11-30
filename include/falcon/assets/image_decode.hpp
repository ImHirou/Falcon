#pragma once

#include "falcon/assets/image.hpp"

#include <optional>
#include <vector>

namespace falcon {

// Decodes a picture the bundled PNG/JPEG decoder does not read, such as the WebP pictures
// Modrinth serves (icons and gallery banners). Windows uses the system's imaging component, so
// whether WebP works depends on the codecs installed there; other systems, and a picture no
// installed codec reads, give nullopt.
[[nodiscard]] std::optional<Image> decodeImageWithSystem(const std::vector<unsigned char>& bytes);

}  // namespace falcon
