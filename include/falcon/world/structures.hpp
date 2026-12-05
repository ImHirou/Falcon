#pragma once

#include "falcon/world/block_registry.hpp"
#include "falcon/world/chunk.hpp"
#include "falcon/worldgen/overworld_generator.hpp"

#include <cstdint>
#include <filesystem>
#include <functional>
#include <string>
#include <vector>

namespace falcon {

// Buildings on the generated terrain: the desert pyramid first, with the rest to follow in the same shape.
//
// This is this client's own approximation of the game's structures, NOT a port of them: the game builds its villages and temples
// from template files that live inside the game's jar, which this client does not read, so the buildings here are drawn in code. What
// IS taken from the game's data is where they go: every structure's `structure_set` file gives the spacing, separation and salt of the
// grid it sits on, and its biome tag gives the biomes it may stand in, so a world has about as many pyramids as the game's does and in
// the same kinds of place. Deterministic: the same seed always puts the same buildings in the same spots.
class Structures {
public:
    Structures(std::filesystem::path dataRoot, const worldgen::OverworldGenerator& generator, const BlockRegistry& registry, std::int64_t seed);

    // The blocks of every structure whose middle falls in this chunk. Applied after the decoration, so a building clears the grass
    // and trees where it stands.
    void decorate(Chunk& chunk, int chunkX, int chunkZ) const;

    // The kinds that were read from the data, for the log and the tests ("desert_pyramid", "igloo").
    [[nodiscard]] const std::vector<std::string>& kinds() const { return kindNames_; }

private:
    // One block of a building, in the chunk's own coordinates.
    struct Edit {
        std::uint8_t x, z;
        std::int16_t y;
        Block block;
        bool air;  // a hole: only where there is something to take away
    };

    // Where a structure may stand: the game's random-spread placement (spacing, separation, salt) filtered by its biome tag.
    struct Kind;

    // What a building writes through: blocks by the offset from the middle of its footprint, and the ground of a column.
    struct Placer {
        const Structures& self;
        Chunk& chunk;
        int chunkX, chunkZ;
        int ox, oy, oz;  // the middle of the footprint, at the ground level the building stands on
        std::vector<Edit> edits;

        [[nodiscard]] int groundAt(int lx, int lz) const { return self.generator_.surfaceHeightAt(ox + lx, oz + lz); }
        [[nodiscard]] bool biomeIs(int lx, int lz, const std::string& name) const;
        void put(int lx, int ly, int lz, Block block) const;
        void clear(int lx, int ly, int lz) const;
        void box(int x0, int y0, int z0, int x1, int y1, int z1, Block block) const;
        void hollow(int x0, int y0, int z0, int x1, int y1, int z1) const;
        // Writes into the chunk's sections, once, when the whole building is drawn.
        void apply();
    };

    struct Kind {
        std::string name;  // the game's structure id, "desert_pyramid"
        std::string set;   // the structure_set file it is placed by
        std::uint64_t salt = 0;
        int spacing = 32, separation = 8;
        std::vector<std::string> biomes;  // fully qualified, from tags/worldgen/biome/has_structure/<name>
        std::function<void(const Structures&, Placer&)> build;
    };

    void pyramid(Placer& at) const;
    void igloo(Placer& at) const;

    [[nodiscard]] std::vector<std::string> readBiomeTag(const std::string& structure) const;
    [[nodiscard]] bool readSet(Kind& kind) const;

    std::filesystem::path root_;
    const worldgen::OverworldGenerator& generator_;
    const BlockRegistry& registry_;
    std::int64_t seed_ = 0;
    std::vector<Kind> kinds_;
    std::vector<std::string> kindNames_;
};

}  // namespace falcon
