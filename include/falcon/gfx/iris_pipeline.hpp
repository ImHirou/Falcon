#pragma once

#include "falcon/gfx/gl.hpp"
#include "falcon/render/camera.hpp"
#include "falcon/shaderpacks/iris_programs.hpp"
#include "falcon/shaderpacks/iris_uniforms.hpp"

#include <array>
#include <map>
#include <string>
#include <vector>

namespace falcon {

// What a frame gives the shaders of an Iris/OptiFine pack.
struct IrisFrame {
    Matrix4f view = Matrix4f::identity();
    Matrix4f projection = Matrix4f::identity();
    std::array<float, 3> camera{};
    std::array<float, 3> fogColor{};
    std::array<float, 3> skyColor{};
    float time = 0.0f;         // seconds the world has been open
    float frameTime = 0.02f;   // seconds the last frame took
    float sunAngle = 0.0f;     // radians: 0 at sunrise, pi/2 at noon
    float shadowAngle = 0.0f;
    float rainStrength = 0.0f;
    float wetness = 0.0f;
    float nearPlane = 0.05f;
    float farPlane = 512.0f;
    int frameCounter = 0;
    int worldTime = 0;   // ticks of the day (0 to 24000)
    int worldDay = 0;
    int eyeSkyLight = 15;
    int eyeBlockLight = 0;
    bool eyeInWater = false;
};

// One quad vertex of a pack's non-chunk geometry (the clouds; later the weather and the hand):
// camera-relative, with the pack's standard attribute stream.
struct IrisCloudVertex {
    float position[3];
    float uv[2];
    float normal[3];
    float color[4];
    float light[2];
};

// Runs an Iris/OptiFine pack: the colortex/depth/shadow/noise buffers it declares, the chunks
// through its gbuffers_terrain/water programs, the other gbuffers over the world, then its
// deferred*, composite* and final programs in order, each writing the buffers it names with
// /* DRAWBUFFERS:... */ and reading the ones it samples.
class BlockModels;

class IrisPipeline {
public:
    IrisPipeline() = default;
    ~IrisPipeline();
    IrisPipeline(const IrisPipeline&) = delete;
    IrisPipeline& operator=(const IrisPipeline&) = delete;

    // Compiles the pack's programs. False, with `error`, when none of them could be built.
    bool load(const std::vector<IrisProgram>& programs, const std::string& packName, std::string& error);
    void setCustomTextures(const std::vector<IrisTexture>& textures);
    void clear();

    [[nodiscard]] bool active() const { return !passes_.empty() || geometryActive(); }
    [[nodiscard]] const std::string& error() const { return error_; }
    [[nodiscard]] const std::string& packName() const { return packName_; }

    // Makes the pack's colortex0 and depthtex0 the place the frame is drawn (and clears them).
    void beginScene(int width, int height);
    // Runs the pack's programs in order over the frame, ending on the window.
    void finishScene(int width, int height, const IrisFrame& frame);

    // The camera and time the next frame's programs are given (the world renderer draws the chunks
    // through the pack's geometry programs between beginGeometry and finishScene).
    void setFrame(const IrisFrame& frame);
    // The pack's own computed uniforms: shaders.properties' variable./uniform. lines, worked out for
    // this frame (BSL's timeAngle and timeBrightness are what its sky and lighting are built on).
    void setComputedValues(const std::vector<IrisComputedValue>& values);

    // ---- the world's geometry, drawn through the pack's own programs ----
    // Whether the pack draws the chunks itself (it has a gbuffers_terrain program).
    [[nodiscard]] bool geometryActive() const { return terrain_.program != 0; }
    // Whether the pack draws the clouds itself (it has a gbuffers_clouds program). Then the game
    // hands it the cloud quads instead of drawing its own flat cloud sprites.
    [[nodiscard]] bool cloudsActive() const { return clouds_.program != 0; }
    // Draws `count` cloud vertices (IrisCloudVertex) through the pack's gbuffers_clouds program,
    // sampling `texture` as the pack's `texture` (the game's cloud picture).
    void drawClouds(gl::GLuint texture, const IrisCloudVertex* vertices, std::size_t count);
    // Binds what the pack's gbuffers programs draw into (its colortex and scene depth), clears it,
    // and makes the pack's block atlas from `models`. `lightmap` is the game's light map picture.
    bool drawSky(int width, int height);
    void beginGeometry(int width, int height, BlockModels& models, gl::GLuint lightmap);
    // The shadow map pass: the pack's shadow program over shadowtex0 and shadowcolor0.
    void beginShadow();
    // Binds the program the chunks are drawn with next (gbuffers_terrain, or gbuffers_water for the
    // translucent layer; the shadow program in the shadow pass).
    bool useTerrain(bool translucent);
    bool useShadow(bool translucent);
    // Where the section being drawn is, relative to the camera (the pack's chunkOffset).
    void setChunkOffset(float x, float y, float z);
    // Ends the shadow pass or the geometry pass (unbinds the pack's framebuffer and programs).
    void copyShadowOpaqueDepth();
    void endShadow();
    // Copies opaque depth to depthtex1 and runs deferred* passes before translucent terrain.
    void runDeferred();
    void endGeometry();

private:
    struct Pass {
        std::string name;
        gl::GLuint program = 0;
        std::vector<int> targets;  // the colortex each fragment output goes to (DRAWBUFFERS)
        gl::GLuint fbo = 0;
        bool geometry = false;     // drawn over the world's own vertices, with the scene depth attached
        gl::GLuint texture0 = 0;   // the picture bound as `texture` (0: the block atlas)
        std::map<std::string, gl::GLint> uniforms;
    };

    struct Target {
        gl::GLuint texture = 0;
        gl::GLuint altTexture = 0;
        gl::GLenum internal = 0;
        gl::GLenum format = 0;
        gl::GLenum type = 0;
        int width = 0;
        int height = 0;
    };

    struct CopyPass {
        gl::GLuint program = 0;
        gl::GLint color = -1;
    };

    void release();
    void ensureTargets(int width, int height);
    void ensureFbo(Pass& pass);
    void runFullscreenPass(Pass& pass, const IrisFrame& frame, bool toScreen);
    bool buildPass(const IrisProgram& program, Pass& pass, std::string& error, bool fullscreen, bool sprite = false);
    void bindTextures(const Pass& pass);
    void setUniforms(Pass& pass, const IrisFrame& frame, bool shadow = false);
    void setChunkOffsetOf(const Pass& pass);
    void ensureAtlas(BlockModels& models);
    void ensureShadowFbo();
    void ensureCloudVao();
    [[nodiscard]] bool use(Pass& pass, bool shadow);
    void drawFullscreen();
    [[nodiscard]] gl::GLint uniform(const Pass& pass, const std::string& name) const;
    [[nodiscard]] gl::GLuint textureOf(const std::string& sampler) const;
    [[nodiscard]] gl::GLuint customTextureOf(const std::string& passName, const std::string& sampler) const;

    struct CustomTexture {
        std::string stage;
        std::string sampler;
        gl::GLuint texture = 0;
    };

    std::vector<Pass> passes_;
    std::vector<CustomTexture> customTextures_;
    std::array<Target, 16> colortex_{};
    std::array<bool, 16> colortexClear_{};
    std::map<std::string, Target> targets_;  // depthtex*, shadowtex*, shadowcolor*, noisetex
    gl::GLuint sceneFbo_ = 0;
    gl::GLuint sceneDepth_ = 0;
    gl::GLuint opaqueDepth_ = 0;
    gl::GLuint opaqueDepthFbo_ = 0;
    gl::GLuint targetsFbo_ = 0;  // (for clearing a map before it is first read)
    gl::GLuint compositeFbo_ = 0;  // (for ping-ponged fullscreen passes)
    CopyPass copyPass_;
    gl::GLuint emptyVao_ = 0;
    gl::GLuint skyVao_ = 0;
    gl::GLuint skyVbo_ = 0;
    gl::GLuint cloudVao_ = 0;
    gl::GLuint cloudVbo_ = 0;
    gl::GLuint vertexShader_ = 0;
    int width_ = 0;
    int height_ = 0;
    Pass skybasic_;      // gbuffers_skybasic: sky, sun, moon and stars
    Pass terrain_;       // gbuffers_terrain: the solid and cutout blocks
    Pass water_;         // gbuffers_water: the translucent blocks
    Pass clouds_;        // gbuffers_clouds: the clouds the game's own cloud quads are drawn through
    Pass shadow_;        // shadow: the shadow map
    Pass shadowWater_;   // shadow_water, when the pack has one
    IrisFrame frame_;
    std::vector<IrisComputedValue> computed_;
    std::vector<double> computedNow_;
    Matrix4f shadowView_ = Matrix4f::identity();
    Matrix4f shadowProjection_ = Matrix4f::identity();
    gl::GLuint shadowFbo_ = 0;
    gl::GLuint shadowDepth1Fbo_ = 0;
    gl::GLuint atlas_ = 0;
    gl::GLuint lightmap_ = 0;
    std::size_t atlasLayers_ = 0;
    int atlasTile_ = 0;
    int atlasRows_ = 32;
    float chunkOffset_[3] = {0.0f, 0.0f, 0.0f};
    bool inShadow_ = false;
    Pass* current_ = nullptr;  // the geometry program the chunks are being drawn with
    std::string error_;
    std::string packName_;
};

}  // namespace falcon
