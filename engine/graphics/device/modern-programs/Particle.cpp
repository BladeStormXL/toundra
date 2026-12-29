#include "engine/graphics/device/modern-programs/Particle.h"

#include <string_view>

namespace ModernPrograms {

namespace {

constexpr std::string_view VERTEX_THREE = "particle_color_t4";
constexpr std::string_view VERTEX_ONE = "particle_color_t2";
constexpr std::string_view PIXEL_THREE = "particle_3colortex_3alphatex";
constexpr std::string_view PIXEL_ONE = "particle_mod";

constexpr uint32_t THREE_ENTRY = 32;
constexpr uint32_t THREE_SOFT = 4;
constexpr uint32_t THREE_CUT_OUT = 2;
constexpr uint32_t ONE_ENTRY = 16;
constexpr uint32_t ONE_SOFT = 2;
constexpr uint32_t ONE_CUT_OUT = 1;

} // namespace

ProgramPair ParticlePrograms(bool threeTextures, bool softEdge, bool cutOut) {
    if (threeTextures) {
        return { { VERTEX_THREE, 0, Stage::Vertex }, { PIXEL_THREE, THREE_ENTRY + (softEdge ? THREE_SOFT : 0) + (cutOut ? THREE_CUT_OUT : 0), Stage::Pixel } };
    }

    return { { VERTEX_ONE, 0, Stage::Vertex }, { PIXEL_ONE, ONE_ENTRY + (softEdge ? ONE_SOFT : 0) + (cutOut ? ONE_CUT_OUT : 0), Stage::Pixel } };
}

} // namespace ModernPrograms
