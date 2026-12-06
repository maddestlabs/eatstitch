#pragma once

#include "eatstitch/stitch/stitch_plan.hpp"

#include <cstdint>
#include <string>

namespace eatstitch {

struct BrotherThreadEntry {
    uint8_t index; // 1..64 PEC palette index
    ColorRGB rgb;
    const char* name;
    const char* catalog_code;
};

// Returns the RGB color for a Brother PEC palette index (1..64; out-of-range wraps safely).
ColorRGB brother_palette_color(uint8_t pec_index);

// Returns the human-readable Brother thread name for a PEC palette index (1..64).
const char* brother_palette_name(uint8_t pec_index);

// Maps an arbitrary RGB color to the closest Brother PEC palette index (1..64)
// using perceptual CIE Lab (Delta-E) distance.
uint8_t nearest_brother_palette_index(ColorRGB rgb);

enum class ThreadBrand : uint8_t {
    Brother = 0,
    MadeiraPolyneon,
    MadeiraRayon,
    DMC
};

struct ThreadColorEntry {
    ThreadBrand brand = ThreadBrand::Brother;
    const char* brand_name = "Brother";
    const char* catalog_code = "900";
    const char* name = "Black";
    ColorRGB rgb{0, 0, 0};
};

// Looks up a Brother thread entry by name or catalog code (case-insensitive; e.g. "Red", "800", "Brother 800 Red").
bool find_brother_thread(const std::string& query, BrotherThreadEntry& out_entry);

// Finds the perceptually closest thread in the given brand's color chart (CIE Lab Delta-E).
ThreadColorEntry nearest_thread_color(ColorRGB rgb, ThreadBrand brand);

// Looks up a thread across Brother, Madeira Polyneon, Madeira Rayon, and DMC charts
// (e.g. "Madeira 1839", "Madeira Rayon 1147", "DMC 666", "DMC 310", "Brother 800", "Christmas Red").
bool find_thread_color(const std::string& query, ThreadColorEntry& out_entry);

} // namespace eatstitch
