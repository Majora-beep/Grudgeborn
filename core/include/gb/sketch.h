#pragma once
// A face drawn by hand: turns a picture of someone (Phantasm's portrait, straight-alpha BGRA on a transparent ground) into
// a charcoal sketch for the papers' wanted notices and notices of the dead (docs/DESIGN.md "Faces in the papers"). Pure:
// no game, no files. The same picture and seed always give the same drawing.
#include <cstdint>
#include <vector>

namespace gb {

struct SketchStyle {
    float shade = 1.0f;   // how much of the dark is filled in with the side of the stick, 0..1
    float loose = 2.4f;   // how far the repeated lines stray
    float weight = 0.90f; // how dark the lines are, 0..1
    bool scaly = false;   // Argonians and Khajiit: the skin's fine pattern is left out, or it drowns the face
};

struct SketchPicture {
    int width = 0, height = 0;
    std::vector<std::uint8_t> ink;  // how much charcoal lies on each point, 0..255; empty: the picture can't be used
};

// Whether the head stands free in the picture: false for an empty shot, or an arm, a shield or a weapon across it.
bool sketchable(const std::vector<std::uint8_t>& bgra, int width, int height);
SketchPicture drawSketch(const std::vector<std::uint8_t>& bgra, int width, int height, std::uint32_t seed, const SketchStyle& style = {});

}  // namespace gb
