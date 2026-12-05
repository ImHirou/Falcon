#include "falcon/world/structures.hpp"

#include "falcon/util/log.hpp"

#include <nlohmann/json.hpp>

#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <fstream>
#include <map>

namespace falcon {
namespace {

constexpr int kSeaLevel = 63;

std::uint64_t mix64(std::uint64_t z) {
    z += 0x9E3779B97F4A7C15ULL;
    z = (z ^ (z >> 30)) * 0xBF58476D1CE4E5B9ULL;
    z = (z ^ (z >> 27)) * 0x94D049BB133111EBULL;
    return z ^ (z >> 31);
}

int floorDiv(int a, int b) { return a >= 0 ? a / b : -(((-a) + b - 1) / b); }

std::optional<nlohmann::json> readJson(const std::filesystem::path& path) {
    std::ifstream in(path, std::ios::binary);
    if (!in) return std::nullopt;
    nlohmann::json doc = nlohmann::json::parse(in, nullptr, false, true);
    if (doc.is_discarded() || !doc.is_object()) return std::nullopt;
    return doc;
}

}  // namespace

Structures::Structures(std::filesystem::path dataRoot, const worldgen::OverworldGenerator& generator, const BlockRegistry& registry, std::int64_t seed)
    : root_(std::move(dataRoot)), generator_(generator), registry_(registry), seed_(seed) {
    // The kinds drawn here, each with the structure_set the game places it by and the tag naming the biomes it may stand in.
    struct Entry {
        const char* name;
        const char* set;
    };
    for (const Entry& entry : {Entry{"desert_pyramid", "desert_pyramids"}, Entry{"igloo", "igloos"}}) {
        Kind kind;
        kind.name = entry.name;
        kind.set = entry.set;
        if (!readSet(kind)) {
            falcon::log::line("the placement of %s cannot be read; it will not be placed\n", entry.name);
            continue;
        }
        kind.biomes = readBiomeTag(entry.name);
        if (kind.biomes.empty()) {
            falcon::log::line("the biomes of %s cannot be read; it will not be placed\n", entry.name);
            continue;
        }
        const std::string name = entry.name;
        kind.build = [name](const Structures& self, Placer& at) {
            if (name == "desert_pyramid") self.pyramid(at);
            else self.igloo(at);
        };
        kindNames_.push_back(name);
        kinds_.push_back(std::move(kind));
    }
    falcon::log::line("structures: %zu kinds read from %s\n", kinds_.size(), root_.string().c_str());
}

std::vector<std::string> Structures::readBiomeTag(const std::string& structure) const {
    std::vector<std::string> names;
    const auto doc = readJson(root_ / "data" / "minecraft" / "tags" / "worldgen" / "biome" / "has_structure" / (structure + ".json"));
    if (!doc) return names;
    const auto values = doc->find("values");
    if (values == doc->end() || !values->is_array()) return names;
    for (const auto& value : *values) {
        if (!value.is_string()) continue;
        std::string name = value.get<std::string>();
        if (!name.empty() && name[0] == '#') continue;  // (a tag of tags: none of the ones read here have one)
        if (name.rfind("minecraft:", 0) != 0) name = "minecraft:" + name;
        names.push_back(std::move(name));
    }
    return names;
}

bool Structures::readSet(Kind& kind) const {
    const auto doc = readJson(root_ / "data" / "minecraft" / "worldgen" / "structure_set" / (kind.set + ".json"));
    if (!doc) return false;
    const auto placement = doc->find("placement");
    if (placement == doc->end() || !placement->is_object()) return false;
    if (placement->value("type", std::string()) != "minecraft:random_spread") return false;
    kind.salt = placement->value("salt", std::uint64_t{0});
    kind.spacing = std::max(1, placement->value("spacing", 32));
    kind.separation = std::clamp(placement->value("separation", 8), 0, kind.spacing - 1);
    return true;
}

bool Structures::Placer::biomeIs(int lx, int lz, const std::string& name) const {
    const int wx = ox + lx, wz = oz + lz;
    const auto id = self.generator_.biomeAt(wx, self.generator_.surfaceHeightAt(wx, wz), wz);
    return self.generator_.biomes().name(id) == name;
}

void Structures::Placer::put(int lx, int ly, int lz, Block block) const {
    const int x = ox + lx - chunkX * 16, z = oz + lz - chunkZ * 16;
    if (x < 0 || x > 15 || z < 0 || z > 15 || ly < kMinY || ly >= kMaxY) return;
    const_cast<Placer*>(this)->edits.push_back({static_cast<std::uint8_t>(x), static_cast<std::uint8_t>(z), static_cast<std::int16_t>(ly), block, false});
}

void Structures::Placer::clear(int lx, int ly, int lz) const {
    const int x = ox + lx - chunkX * 16, z = oz + lz - chunkZ * 16;
    if (x < 0 || x > 15 || z < 0 || z > 15 || ly < kMinY || ly >= kMaxY) return;
    const_cast<Placer*>(this)->edits.push_back({static_cast<std::uint8_t>(x), static_cast<std::uint8_t>(z), static_cast<std::int16_t>(ly), Block::Air, true});
}

void Structures::Placer::box(int x0, int y0, int z0, int x1, int y1, int z1, Block block) const {
    for (int y = std::min(y0, y1); y <= std::max(y0, y1); ++y) {
        for (int z = std::min(z0, z1); z <= std::max(z0, z1); ++z) {
            for (int x = std::min(x0, x1); x <= std::max(x0, x1); ++x) put(x, y, z, block);
        }
    }
}

void Structures::Placer::hollow(int x0, int y0, int z0, int x1, int y1, int z1) const {
    for (int y = std::min(y0, y1); y <= std::max(y0, y1); ++y) {
        for (int z = std::min(z0, z1); z <= std::max(z0, z1); ++z) {
            for (int x = std::min(x0, x1); x <= std::max(x0, x1); ++x) clear(x, y, z);
        }
    }
}

// One rebuilt section for every section the building touched, lowest first.
void Structures::Placer::apply() {
    if (edits.empty()) return;
    std::sort(edits.begin(), edits.end(), [](const Edit& a, const Edit& b) { return sectionOf(a.y) < sectionOf(b.y); });
    std::size_t i = 0;
    while (i < edits.size()) {
        const int sy = sectionOf(edits[i].y);
        SectionBuilder builder;
        builder.load(chunk.sections[static_cast<std::size_t>(sy)]);
        for (; i < edits.size() && sectionOf(edits[i].y) == sy; ++i) {
            const Edit& e = edits[i];
            const int ly = (e.y - kMinY) & 15;
            if (e.air && self.registry_.isAir(builder.get(e.x, ly, e.z))) continue;
            builder.set(e.x, ly, e.z, e.block);
        }
        chunk.sections[static_cast<std::size_t>(sy)] = builder.build();
    }
}

// The desert pyramid (the game's is 21 blocks square, three tiers of sandstone steps, a hidden room under it): a stepped block of
// sandstone on levelled ground, a treasure room at its foot with four chests, and a shaft from the top down into it.
void Structures::pyramid(Placer& at) const {
    const Block sandstone = registry_.parse("sandstone").value_or(Block::Air);
    const Block cut = registry_.parse("cut_sandstone").value_or(sandstone);
    const Block chiseled = registry_.parse("chiseled_sandstone").value_or(cut);
    const Block chest = registry_.parse("chest").value_or(Block::Air);
    if (registry_.isAir(sandstone)) return;
    // The ground under the footprint: the pyramid stands on the LOWEST of it and the terrain above is left alone. Levelling every
    // column to one height used to cut a hillside down to the base (a cliff around a flat plateau) and to raise a sandstone plinth
    // where the ground fell away. A site whose foot would be buried too deep in a slope is not built on at all.
    constexpr int kMaxRelief = 4;  // (blocks of ground variation the pyramid's foot may sink into)
    int oy = at.groundAt(0, 0), highest = oy;
    for (int z = -10; z <= 10; ++z) {
        for (int x = -10; x <= 10; ++x) {
            const int ground = at.groundAt(x, z);
            oy = std::min(oy, ground);
            highest = std::max(highest, ground);
        }
    }
    if (highest - oy > kMaxRelief) return;
    // Three tiers: 21 wide and three blocks tall, 15 wide, 9 wide, then a small cap.
    at.box(-10, oy, -10, 10, oy + 2, 10, sandstone);
    at.box(-7, oy + 3, -7, 7, oy + 5, 7, sandstone);
    at.box(-4, oy + 6, -4, 4, oy + 8, 4, cut);
    at.box(-2, oy + 9, -2, 2, oy + 10, 2, cut);
    at.box(-1, oy + 11, -1, 1, oy + 11, 1, chiseled);
    // The cut edges of each tier, so the steps read as steps.
    for (const int tier : {3, 6, 9}) {
        const int half = tier == 3 ? 7 : tier == 6 ? 4 : 2;
        for (int i = -half; i <= half; ++i) {
            at.put(i, oy + tier, -half, cut);
            at.put(i, oy + tier, half, cut);
            at.put(-half, oy + tier, i, cut);
            at.put(half, oy + tier, i, cut);
        }
    }
    // The treasure room: a 7 by 7 chamber in the foot of the pyramid, with a chest in each corner.
    at.hollow(-3, oy + 1, -3, 3, oy + 3, 3);
    at.box(-3, oy, -3, 3, oy, 3, sandstone);
    if (!registry_.isAir(chest)) {
        for (const auto& [x, z] : {std::pair{-2, -2}, std::pair{2, -2}, std::pair{-2, 2}, std::pair{2, 2}}) at.put(x, oy + 1, z, chest);
    }
    // The shaft: three blocks square from the top of the pyramid down into the room, with its neck one block wide at the top.
    at.hollow(0, oy + 4, 0, 0, oy + 11, 0);
    at.hollow(-1, oy + 4, -1, 1, oy + 4, 1);
    at.box(0, oy + 12, 0, 0, oy + 12, 0, chiseled);  // (the cap, broken open by the shaft)
    at.clear(0, oy + 12, 0);
}

// The igloo (the game's is a dome of snow seven blocks round, 4 high, with a room under its floor reached by a ladder against the
// wall): a snow dome with a doorway, a floor, and a small cellar under it with a chest and a ladder up to the opening.
void Structures::igloo(Placer& at) const {
    const Block snow = registry_.parse("snow_block").value_or(Block::Air);
    const Block chest = registry_.parse("chest").value_or(Block::Air);
    const Block ladder = registry_.parse("ladder").value_or(Block::Air);
    if (registry_.isAir(snow)) return;
    const int oy = at.oy;
    for (int z = -3; z <= 3; ++z) {
        for (int x = -3; x <= 3; ++x) {
            if (std::abs(x) == 3 && std::abs(z) == 3) continue;  // (the corners cut away, as a round dome has none)
            const int ground = at.groundAt(x, z);
            for (int y = std::max(ground + 1, oy - 6); y <= oy; ++y) at.put(x, y, z, snow);
            for (int y = oy + 1; y <= ground; ++y) at.clear(x, y, z);
        }
    }
    // Walls 2 high round a 5 by 5 inside, then a ring of snow stepping in for the roof.
    at.box(-3, oy + 1, -3, 3, oy + 2, 3, snow);
    at.hollow(-2, oy + 1, -2, 2, oy + 2, 2);
    at.box(-2, oy + 3, -2, 2, oy + 3, 2, snow);
    at.box(-1, oy + 4, -1, 1, oy + 4, 1, snow);
    at.hollow(-1, oy + 3, -1, 1, oy + 3, 1);
    // The doorway, on the south side.
    at.clear(0, oy + 1, 3);
    at.clear(0, oy + 2, 3);
    // The floor, with the way down in the middle of the north wall, and the cellar under it.
    at.box(-2, oy, -2, 2, oy, 2, snow);
    at.clear(0, oy, -2);
    at.hollow(-2, oy - 3, -2, 2, oy - 1, 2);
    at.box(-2, oy - 4, -2, 2, oy - 4, 2, snow);
    if (!registry_.isAir(ladder)) {
        const Block against = registry_.with(ladder, "facing", "south");  // (a ladder in the shaft, its back to the north wall)
        for (int y = oy - 3; y <= oy; ++y) at.put(0, y, -2, against);
    }
    if (!registry_.isAir(chest)) at.put(1, oy - 3, 1, chest);
}

void Structures::decorate(Chunk& chunk, int chunkX, int chunkZ) const {
    for (const Kind& kind : kinds_) {
        // (in chunks: a start this many chunks away may still spill into this one, and the chunk it spills into draws it)
        constexpr int kMargin = 2;
        const int cellX0 = floorDiv(chunkX - kMargin, kind.spacing), cellX1 = floorDiv(chunkX + kMargin, kind.spacing);
        const int cellZ0 = floorDiv(chunkZ - kMargin, kind.spacing), cellZ1 = floorDiv(chunkZ + kMargin, kind.spacing);
        const int range = std::max(1, kind.spacing - kind.separation);
        for (int cellX = cellX0; cellX <= cellX1; ++cellX) {
            for (int cellZ = cellZ0; cellZ <= cellZ1; ++cellZ) {
                const std::uint64_t h = mix64(static_cast<std::uint64_t>(seed_) ^ kind.salt ^
                                              (static_cast<std::uint64_t>(static_cast<std::uint32_t>(cellX)) * 341873128712ULL) ^
                                              (static_cast<std::uint64_t>(static_cast<std::uint32_t>(cellZ)) * 132897987541ULL));
                const int sx = cellX * kind.spacing + static_cast<int>(h % static_cast<std::uint64_t>(range));
                const int sz = cellZ * kind.spacing + static_cast<int>((h >> 32) % static_cast<std::uint64_t>(range));
                if (std::abs(sx - chunkX) > kMargin || std::abs(sz - chunkZ) > kMargin) continue;
                const int ox = sx * 16 + 8;
                const int oz = sz * 16 + 8;
                const int oy = generator_.surfaceHeightAt(ox, oz);
                if (oy <= kSeaLevel || oy >= 200) continue;  // not in the sea, not on a peak
                // Every corner of the footprint has to be one of its biomes, so a pyramid never straddles a border into the sea.
                std::size_t inside = 0;
                for (const auto& [dx, dz] : {std::pair{-12, -12}, std::pair{12, -12}, std::pair{-12, 12}, std::pair{12, 12}, std::pair{0, 0}}) {
                    for (const std::string& biome : kind.biomes) {
                        if (generator_.biomes().name(generator_.biomeAt(ox + dx, generator_.surfaceHeightAt(ox + dx, oz + dz), oz + dz)) == biome) {
                            ++inside;
                            break;
                        }
                    }
                }
                if (inside < 5) continue;
                Placer at{*this, chunk, chunkX, chunkZ, ox, oy, oz, {}};
                kind.build(*this, at);
                if (at.edits.empty()) continue;  // (a building that found the site unfitting writes nothing)
                at.apply();
                if (std::getenv("FALCON_STRUCTURE_LOG") != nullptr) falcon::log::line("[structure] %s at %d %d %d\n", kind.name.c_str(), ox, oy, oz);
            }
        }
    }
}

}  // namespace falcon
