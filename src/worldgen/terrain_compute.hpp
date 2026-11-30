#pragma once

#include "falcon/gfx/gl.hpp"

#include <string>
#include <vector>

namespace falcon {
namespace worldgen {

// GPU compute pipeline for terrain generation
class TerrainCompute {
public:
    TerrainCompute();
    ~TerrainCompute();

    // Initialize the compute shader program
    bool init();

    // Generate terrain for a chunk column (16x256x16)
    // Returns true if successful, false if compute shaders not available
    bool generateChunk(int chunkX, int chunkZ, int seed, std::vector<uint16_t>& outBlocks);

    // Check if compute shaders are available
    static bool available();

private:
    gl::GLuint program_ = 0;
    gl::GLuint paramsBuffer_ = 0;      // Uniform buffer for chunk parameters
    gl::GLuint densityParamsBuffer_ = 0; // Uniform buffer for density parameters
    gl::GLuint blocksBuffer_ = 0;       // SSBO for output block states
    bool initialized_ = false;

    // Compile compute shader
    bool compileShader(const std::string& source, std::string& error);
};

}  // namespace falcon::worldgen