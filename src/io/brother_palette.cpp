#include "eatstitch/io/brother_palette.hpp"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <limits>

namespace eatstitch {

namespace {

// Standard Brother 64-color PEC thread table (indices 1..64, matching pyembroidery / Ink/Stitch).
constexpr BrotherThreadEntry kBrotherPalette[64] = {
    { 1, { 26,  10, 148}, "Prussian Blue",    "406"},
    { 2, { 15, 117, 255}, "Blue",             "405"},
    { 3, {  0, 147,  76}, "Teal Green",       "534"},
    { 4, {186, 189, 246}, "Corn Flower Blue", "415"},
    { 5, {236,   0,   0}, "Red",              "800"},
    { 6, {228, 153,  90}, "Reddish Brown",    "339"},
    { 7, {204,  72, 171}, "Magenta",          "620"},
    { 8, {253, 196, 250}, "Light Lilac",      "607"},
    { 9, {221, 132, 205}, "Lilac",            "612"},
    {10, {107, 194, 138}, "Mint Green",       "509"},
    {11, {228, 169,  69}, "Deep Gold",        "214"},
    {12, {255,  66,  22}, "Orange",           "208"},
    {13, {255, 240, 109}, "Yellow",           "205"},
    {14, {172, 224,  71}, "Lime Green",       "513"},
    {15, { 78,  41, 144}, "Brass",            "328"},
    {16, {199, 192, 185}, "Silver",           "704"},
    {17, { 34, 139,  34}, "Russet Brown",     "337"},
    {18, {240, 240, 240}, "Cream Brown",      "399"},
    {19, {136, 136, 136}, "Pewter",           "707"},
    {20, {  0,   0,   0}, "Black",            "900"},
    {21, { 11,  47, 132}, "Ultramarine",      "406"},
    {22, {108,  39, 128}, "Royal Purple",     "613"},
    {23, { 84,  84,  84}, "Dark Gray",        "707"},
    {24, { 63,  53,  34}, "Dark Brown",       "323"},
    {25, {220,  28,  72}, "Deep Rose",        "086"},
    {26, {164, 132,  92}, "Light Brown",      "323"},
    {27, {255, 160, 140}, "Salmon Pink",      "079"},
    {28, {255,  77, 136}, "Vermilion",        "030"},
    {29, {255, 255, 255}, "White",            "001"},
    {30, {106,  28, 138}, "Violet",           "614"},
    {31, {178, 118,  36}, "Seacrest",         "542"},
    {32, { 72, 178, 226}, "Sky Blue",         "420"},
    {33, {242, 188,  44}, "Pumpkin",          "209"},
    {34, {244, 242, 196}, "Cream Yellow",     "202"},
    {35, {196, 148,  66}, "Khaki",            "348"},
    {36, {168,  92,  44}, "Clay Brown",       "333"},
    {37, { 36, 124,  68}, "Leaf Green",       "515"},
    {38, {  0, 128, 128}, "Peacock Blue",     "419"},
    {39, { 90, 110, 130}, "Gray",             "707"},
    {40, {212, 178, 140}, "Warm Gray",        "307"},
    {41, { 60,  90,  40}, "Dark Olive",       "517"},
    {42, {255, 214, 170}, "Flesh Pink",       "058"},
    {43, {255, 174, 200}, "Pink",             "085"},
    {44, { 26, 154,  88}, "Deep Green",       "507"},
    {45, {188, 146, 216}, "Lavender",         "810"},
    {46, {174, 152, 186}, "Wisteria Violet",  "607"},
    {47, {226, 212, 174}, "Beige",            "399"},
    {48, {194,  24,  68}, "Carmine",          "807"},
    {49, {214,  88,  44}, "Amber Red",        "339"},
    {50, {126, 138,  40}, "Olive Green",      "519"},
    {51, {210,  72, 148}, "Dark Fuchsia",     "126"},
    {52, {248, 146,  44}, "Tangerine",        "208"},
    {53, {134, 194, 224}, "Light Blue",       "019"},
    {54, { 18, 166,  92}, "Emerald Green",    "509"},
    {55, {118,  44, 142}, "Purple",           "613"},
    {56, { 92, 136,  52}, "Moss Green",       "517"},
    {57, {255, 198, 144}, "Flesh Pink 2",     "058"},
    {58, {236, 186,  48}, "Harvest Gold",     "214"},
    {59, { 32,  92, 176}, "Electric Blue",    "405"},
    {60, {255, 166, 202}, "Lemon Yellow",     "205"},
    {61, {114, 188,  72}, "Fresh Green",      "513"},
    {62, {246, 144,  30}, "Applique Material","000"},
    {63, {255, 120, 120}, "Applique Position","000"},
    {64, {220, 220, 220}, "Applique",         "000"},
};

struct LabColor {
    float L;
    float a;
    float b;
};

float srgb_to_linear(uint8_t c) {
    float v = static_cast<float>(c) / 255.0f;
    return (v <= 0.04045f) ? (v / 12.92f) : std::pow((v + 0.055f) / 1.055f, 2.4f);
}

float lab_f(float t) {
    return (t > 0.008856f) ? std::cbrt(t) : (7.787f * t + 16.0f / 116.0f);
}

LabColor rgb_to_lab(ColorRGB rgb) {
    float r = srgb_to_linear(rgb.r);
    float g = srgb_to_linear(rgb.g);
    float b = srgb_to_linear(rgb.b);

    // D65 illuminant
    float x = (r * 0.4124564f + g * 0.3575761f + b * 0.1804375f) / 0.95047f;
    float y = (r * 0.2126729f + g * 0.7151522f + b * 0.0721750f) / 1.00000f;
    float z = (r * 0.0193339f + g * 0.1191920f + b * 0.9503041f) / 1.08883f;

    float fx = lab_f(x);
    float fy = lab_f(y);
    float fz = lab_f(z);

    return {116.0f * fy - 16.0f, 500.0f * (fx - fy), 200.0f * (fy - fz)};
}

} // namespace

ColorRGB brother_palette_color(uint8_t pec_index) {
    if (pec_index == 0) return kBrotherPalette[19].rgb; // Black fallback
    return kBrotherPalette[(pec_index - 1) % 64].rgb;
}

const char* brother_palette_name(uint8_t pec_index) {
    if (pec_index == 0) return kBrotherPalette[19].name;
    return kBrotherPalette[(pec_index - 1) % 64].name;
}

uint8_t nearest_brother_palette_index(ColorRGB rgb) {
    LabColor target = rgb_to_lab(rgb);
    float best_dist_sq = std::numeric_limits<float>::max();
    uint8_t best_idx = 20; // Black fallback

    // Restrict matching to actual thread colors (1..61; 62..64 are applique markers)
    for (int i = 0; i < 61; ++i) {
        LabColor cand = rgb_to_lab(kBrotherPalette[i].rgb);
        float dL = target.L - cand.L;
        float da = target.a - cand.a;
        float db = target.b - cand.b;
        float dist_sq = dL * dL + da * da + db * db;
        if (dist_sq < best_dist_sq) {
            best_dist_sq = dist_sq;
            best_idx = kBrotherPalette[i].index;
        }
    }
    return best_idx;
}

bool find_brother_thread(const std::string& query, BrotherThreadEntry& out_entry) {
    auto norm = [](std::string s) {
        std::string r;
        for (unsigned char c : s) {
            if (std::isalnum(c)) r.push_back(static_cast<char>(std::tolower(c)));
        }
        return r;
    };

    std::string q = norm(query);
    if (q.empty()) return false;
    // Strip optional "brother" prefix
    if (q.rfind("brother", 0) == 0 && q.size() > 7) {
        q = q.substr(7);
    }

    // 1. Exact match on name or catalog code
    for (int i = 0; i < 61; ++i) {
        std::string n = norm(kBrotherPalette[i].name);
        std::string code = norm(kBrotherPalette[i].catalog_code);
        if (q == n || q == code || q == (code + n) || q == (n + code)) {
            out_entry = kBrotherPalette[i];
            return true;
        }
    }
    // 2. Substring match on name or catalog code
    for (int i = 0; i < 61; ++i) {
        std::string n = norm(kBrotherPalette[i].name);
        std::string code = norm(kBrotherPalette[i].catalog_code);
        if ((!n.empty() && (q.find(n) != std::string::npos || n.find(q) != std::string::npos)) ||
            (!code.empty() && code != "000" && q.find(code) != std::string::npos)) {
            out_entry = kBrotherPalette[i];
            return true;
        }
    }
    return false;
}

} // namespace eatstitch
