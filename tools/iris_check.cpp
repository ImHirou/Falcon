// Preprocesses and compiles every program of an Iris/OptiFine shader pack, and says which ones the
// GLSL compiler accepts. The pack is read from its folder or .zip, in either of Iris's layouts.
//
//   falcon_iris_check <folder of shaderpacks> <pack name>
//
// It opens no visible window (the GL context is made hidden) and needs no world.
#include "falcon/gfx/gl.hpp"
#include "falcon/platform/window.hpp"
#include "falcon/shaderpacks/iris_programs.hpp"
#include "falcon/shaderpacks/shader_packs.hpp"

#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <string>
#include <vector>

namespace {

std::string log(const falcon::gl::GLuint object, bool shader) {
    falcon::gl::GLint length = 0;
    if (shader) {
        falcon::gl::GetShaderiv(object, falcon::gl::INFO_LOG_LENGTH, &length);
    } else {
        falcon::gl::GetProgramiv(object, falcon::gl::INFO_LOG_LENGTH, &length);
    }
    if (length <= 1) return {};
    std::string text(static_cast<std::size_t>(length), '\0');
    falcon::gl::GLsizei written = 0;
    if (shader) {
        falcon::gl::GetShaderInfoLog(object, length, &written, text.data());
    } else {
        falcon::gl::GetProgramInfoLog(object, length, &written, text.data());
    }
    text.resize(static_cast<std::size_t>(written > 0 ? written : 0));
    return text;
}

// The first lines of a compiler log, so a pack with many errors still gives a report.
std::string firstLines(const std::string& text, int count = 12) {
    std::string out;
    int line = 0;
    std::size_t start = 0;
    while (start < text.size() && line < count) {
        std::size_t end = text.find('\n', start);
        if (end == std::string::npos) end = text.size();
        if (!out.empty()) out.push_back('\n');
        out += "      " + text.substr(start, end - start);
        start = end + 1;
        ++line;
    }
    return out;
}

falcon::gl::GLuint compileShader(falcon::gl::GLenum type, const std::string& source, std::string& errors) {
    const falcon::gl::GLuint shader = falcon::gl::CreateShader(type);
    const char* text = source.c_str();
    falcon::gl::ShaderSource(shader, 1, &text, nullptr);
    falcon::gl::CompileShader(shader);
    falcon::gl::GLint ok = 0;
    falcon::gl::GetShaderiv(shader, falcon::gl::COMPILE_STATUS, &ok);
    if (ok == 0) {
        errors = log(shader, true);
        falcon::gl::DeleteShader(shader);
        return 0;
    }
    return shader;
}

bool linkProgram(falcon::gl::GLuint vertex, falcon::gl::GLuint fragment, std::string& errors) {
    const falcon::gl::GLuint program = falcon::gl::CreateProgram();
    falcon::gl::AttachShader(program, vertex);
    falcon::gl::AttachShader(program, fragment);
    falcon::gl::LinkProgram(program);
    falcon::gl::GLint ok = 0;
    falcon::gl::GetProgramiv(program, falcon::gl::LINK_STATUS, &ok);
    if (ok == 0) errors = log(program, false);
    falcon::gl::DeleteProgram(program);
    return ok != 0;
}

// With FALCON_DUMP_GLSL=<folder>, a source that failed to compile is written there, so the line a
// driver names can be read.
void dump(const falcon::IrisProgram& program, bool vertex) {
    const char* folder = std::getenv("FALCON_DUMP_GLSL");
    if (folder == nullptr) return;
    const std::string path = std::string(folder) + "/falcon_" + program.name + (vertex ? "_vert.glsl" : "_frag.glsl");
    std::ofstream out(path, std::ios::binary);
    out << falcon::irisProgramSource(program, vertex);
}

}  // namespace

int main(int argc, char** argv) {
    if (argc < 3) {
        std::fprintf(stderr, "usage: %s <shaderpacks folder> <pack name>\n", argv[0]);
        return 2;
    }
    falcon::Window window(64, 64, "Falcon shader check", true);
    falcon::gl::load();

    falcon::ShaderPacks packs(argv[1]);
    const falcon::ShaderPackInfo* pack = packs.find(argv[2]);
    if (pack == nullptr) {
        std::fprintf(stderr, "no shader pack called '%s' in %s\n", argv[2], argv[1]);
        return 2;
    }

    const std::vector<falcon::IrisProgram> programs = falcon::readIrisPrograms(packs, *pack);
    std::printf("%s: %zu programs\n", pack->name.c_str(), programs.size());

    int stages = 0;
    int links = 0;
    std::vector<std::string> failed;
    for (const falcon::IrisProgram& program : programs) {
        std::printf("\n%s%s\n", program.name.c_str(), program.shadow ? " (shadow)" : program.fullscreen ? " (full screen)" : "");
        for (const std::string& error : program.errors) std::printf("  preprocessor: %s\n", error.c_str());

        if (program.compute) {
            std::printf("  compute   skipped (a compute program needs OpenGL 4.3)\n");
            continue;
        }

        std::string vertexErrors;
        falcon::gl::GLuint vertex = 0;
        if (!program.vertexSource.empty()) {
            ++stages;
            vertex = compileShader(falcon::gl::VERTEX_SHADER, falcon::irisProgramSource(program, true), vertexErrors);
            std::printf("  vertex    %s\n", vertex != 0 ? "ok" : "FAILED");
            if (vertex == 0) {
                std::printf("%s\n", firstLines(vertexErrors).c_str());
                failed.push_back(program.name + " (vertex):\n" + firstLines(vertexErrors));
                dump(program, true);
            }
        }

        std::string fragmentErrors;
        falcon::gl::GLuint fragment = 0;
        if (!program.fragmentSource.empty()) {
            ++stages;
            fragment = compileShader(falcon::gl::FRAGMENT_SHADER, falcon::irisProgramSource(program, false), fragmentErrors);
            std::printf("  fragment  %s\n", fragment != 0 ? "ok" : "FAILED");
            if (fragment == 0) {
                std::printf("%s\n", firstLines(fragmentErrors).c_str());
                failed.push_back(program.name + " (fragment):\n" + firstLines(fragmentErrors));
                dump(program, false);
            }
        }

        if (fragment != 0) {
            falcon::gl::GLuint fullscreen = 0;
            if (vertex == 0 && program.vertexSource.empty()) {
                fullscreen = compileShader(falcon::gl::VERTEX_SHADER, falcon::irisFullscreenVertexSource(falcon::irisProgramSource(program, false)), vertexErrors);
            }
            std::string linkErrors;
            ++links;
            const bool linked = linkProgram(vertex != 0 ? vertex : fullscreen, fragment, linkErrors);
            std::printf("  link      %s\n", linked ? "ok" : "FAILED");
            if (!linked) {
                std::printf("%s\n", firstLines(linkErrors).c_str());
                failed.push_back(program.name + " (link):\n" + firstLines(linkErrors));
            }
            if (fullscreen != 0) falcon::gl::DeleteShader(fullscreen);
        }
        if (vertex != 0) falcon::gl::DeleteShader(vertex);
        if (fragment != 0) falcon::gl::DeleteShader(fragment);
    }

    std::printf("\n%zu programs, %d stages compiled, %d programs linked: %zu failed\n", programs.size(), stages, links,
                failed.size());
    for (const std::string& failure : failed) std::printf("\n%s\n", failure.c_str());
    return failed.empty() ? 0 : 1;
}
