#include "eatstitch/geom/stroke_font.hpp"

#include <clipper2/clipper.h>

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <sstream>
#include <vector>

namespace eatstitch::geom {

namespace {

constexpr float kPi = 3.14159265358979323846f;

struct StrokePt {
    float x; // normalized 0..1 width (roughly 0.65 aspect)
    float y; // normalized 0..1 height (0 = top, 1 = bottom)
};

using Stroke = std::vector<StrokePt>;

struct GlyphDef {
    float advance; // width in units of cap height
    std::vector<Stroke> strokes;
};

// Clean, embroidery-friendly single-stroke vector font (cap height = 1.0, y=0 top, y=1 baseline).
GlyphDef lookup_glyph(char ch) {
    switch (ch) {
        // Uppercase
        case 'A': return {0.68f, {{{0.0f,1.0f},{0.34f,0.0f},{0.68f,1.0f}}, {{0.14f,0.64f},{0.54f,0.64f}}}};
        case 'B': return {0.64f, {{{0.0f,1.0f},{0.0f,0.0f},{0.42f,0.0f},{0.56f,0.10f},{0.56f,0.36f},{0.42f,0.48f},{0.0f,0.48f}}, {{0.42f,0.48f},{0.60f,0.60f},{0.60f,0.88f},{0.44f,1.0f},{0.0f,1.0f}}}};
        case 'C': return {0.64f, {{{0.62f,0.18f},{0.46f,0.0f},{0.20f,0.0f},{0.0f,0.22f},{0.0f,0.78f},{0.20f,1.0f},{0.46f,1.0f},{0.62f,0.82f}}}};
        case 'D': return {0.64f, {{{0.0f,1.0f},{0.0f,0.0f},{0.36f,0.0f},{0.60f,0.22f},{0.60f,0.78f},{0.36f,1.0f},{0.0f,1.0f}}}};
        case 'E': return {0.58f, {{{0.56f,0.0f},{0.0f,0.0f},{0.0f,1.0f},{0.56f,1.0f}}, {{0.0f,0.48f},{0.46f,0.48f}}}};
        case 'F': return {0.56f, {{{0.56f,0.0f},{0.0f,0.0f},{0.0f,1.0f}}, {{0.0f,0.48f},{0.46f,0.48f}}}};
        case 'G': return {0.66f, {{{0.62f,0.18f},{0.46f,0.0f},{0.20f,0.0f},{0.0f,0.22f},{0.0f,0.78f},{0.20f,1.0f},{0.48f,1.0f},{0.62f,0.82f},{0.62f,0.54f},{0.36f,0.54f}}}};
        case 'H': return {0.64f, {{{0.0f,0.0f},{0.0f,1.0f}}, {{0.64f,0.0f},{0.64f,1.0f}}, {{0.0f,0.48f},{0.64f,0.48f}}}};
        case 'I': return {0.36f, {{{0.0f,0.0f},{0.36f,0.0f}}, {{0.18f,0.0f},{0.18f,1.0f}}, {{0.0f,1.0f},{0.36f,1.0f}}}};
        case 'J': return {0.54f, {{{0.16f,0.0f},{0.52f,0.0f}}, {{0.42f,0.0f},{0.42f,0.78f},{0.24f,1.0f},{0.08f,0.96f},{0.0f,0.80f}}}};
        case 'K': return {0.62f, {{{0.0f,0.0f},{0.0f,1.0f}}, {{0.60f,0.0f},{0.0f,0.54f}}, {{0.22f,0.36f},{0.62f,1.0f}}}};
        case 'L': return {0.56f, {{{0.0f,0.0f},{0.0f,1.0f},{0.56f,1.0f}}}};
        case 'M': return {0.76f, {{{0.0f,1.0f},{0.0f,0.0f},{0.38f,0.58f},{0.76f,0.0f},{0.76f,1.0f}}}};
        case 'N': return {0.64f, {{{0.0f,1.0f},{0.0f,0.0f},{0.64f,1.0f},{0.64f,0.0f}}}};
        case 'O': return {0.68f, {{{0.22f,0.0f},{0.46f,0.0f},{0.68f,0.22f},{0.68f,0.78f},{0.46f,1.0f},{0.22f,1.0f},{0.0f,0.78f},{0.0f,0.22f},{0.22f,0.0f}}}};
        case 'P': return {0.62f, {{{0.0f,1.0f},{0.0f,0.0f},{0.44f,0.0f},{0.60f,0.14f},{0.60f,0.38f},{0.44f,0.52f},{0.0f,0.52f}}}};
        case 'Q': return {0.68f, {{{0.22f,0.0f},{0.46f,0.0f},{0.68f,0.22f},{0.68f,0.78f},{0.46f,1.0f},{0.22f,1.0f},{0.0f,0.78f},{0.0f,0.22f},{0.22f,0.0f}}, {{0.42f,0.76f},{0.68f,1.04f}}}};
        case 'R': return {0.64f, {{{0.0f,1.0f},{0.0f,0.0f},{0.44f,0.0f},{0.60f,0.14f},{0.60f,0.38f},{0.44f,0.52f},{0.0f,0.52f}}, {{0.34f,0.52f},{0.62f,1.0f}}}};
        case 'S': return {0.62f, {{{0.58f,0.16f},{0.44f,0.0f},{0.18f,0.0f},{0.02f,0.14f},{0.02f,0.34f},{0.18f,0.46f},{0.46f,0.54f},{0.60f,0.68f},{0.60f,0.86f},{0.44f,1.0f},{0.16f,1.0f},{0.0f,0.84f}}}};
        case 'T': return {0.64f, {{{0.0f,0.0f},{0.64f,0.0f}}, {{0.32f,0.0f},{0.32f,1.0f}}}};
        case 'U': return {0.64f, {{{0.0f,0.0f},{0.0f,0.76f},{0.20f,1.0f},{0.44f,1.0f},{0.64f,0.76f},{0.64f,0.0f}}}};
        case 'V': return {0.66f, {{{0.0f,0.0f},{0.33f,1.0f},{0.66f,0.0f}}}};
        case 'W': return {0.84f, {{{0.0f,0.0f},{0.20f,1.0f},{0.42f,0.36f},{0.64f,1.0f},{0.84f,0.0f}}}};
        case 'X': return {0.62f, {{{0.0f,0.0f},{0.62f,1.0f}}, {{0.62f,0.0f},{0.0f,1.0f}}}};
        case 'Y': return {0.64f, {{{0.0f,0.0f},{0.32f,0.48f},{0.64f,0.0f}}, {{0.32f,0.48f},{0.32f,1.0f}}}};
        case 'Z': return {0.60f, {{{0.0f,0.0f},{0.60f,0.0f},{0.0f,1.0f},{0.60f,1.0f}}}};

        // Lowercase
        case 'a': return {0.54f, {{{0.08f,0.42f},{0.22f,0.32f},{0.42f,0.32f},{0.52f,0.44f},{0.52f,1.0f}}, {{0.52f,0.62f},{0.18f,0.62f},{0.02f,0.74f},{0.02f,0.90f},{0.18f,1.0f},{0.40f,1.0f},{0.52f,0.88f}}}};
        case 'b': return {0.56f, {{{0.0f,0.0f},{0.0f,1.0f}}, {{0.0f,0.50f},{0.16f,0.34f},{0.38f,0.34f},{0.54f,0.50f},{0.54f,0.84f},{0.38f,1.0f},{0.16f,1.0f},{0.0f,0.86f}}}};
        case 'c': return {0.52f, {{{0.50f,0.44f},{0.36f,0.34f},{0.16f,0.34f},{0.0f,0.50f},{0.0f,0.84f},{0.16f,1.0f},{0.36f,1.0f},{0.50f,0.88f}}}};
        case 'd': return {0.56f, {{{0.54f,0.0f},{0.54f,1.0f}}, {{0.54f,0.50f},{0.38f,0.34f},{0.16f,0.34f},{0.0f,0.50f},{0.0f,0.84f},{0.16f,1.0f},{0.38f,1.0f},{0.54f,0.86f}}}};
        case 'e': return {0.54f, {{{0.0f,0.66f},{0.54f,0.66f},{0.54f,0.50f},{0.38f,0.34f},{0.16f,0.34f},{0.0f,0.50f},{0.0f,0.84f},{0.16f,1.0f},{0.40f,1.0f},{0.52f,0.90f}}}};
        case 'f': return {0.40f, {{{0.38f,0.04f},{0.26f,0.0f},{0.16f,0.10f},{0.16f,1.0f}}, {{0.0f,0.36f},{0.36f,0.36f}}}};
        case 'g': return {0.56f, {{{0.54f,0.34f},{0.54f,1.14f},{0.38f,1.28f},{0.16f,1.28f},{0.04f,1.18f}}, {{0.54f,0.50f},{0.38f,0.34f},{0.16f,0.34f},{0.0f,0.50f},{0.0f,0.82f},{0.16f,0.98f},{0.38f,0.98f},{0.54f,0.84f}}}};
        case 'h': return {0.54f, {{{0.0f,0.0f},{0.0f,1.0f}}, {{0.0f,0.52f},{0.16f,0.34f},{0.38f,0.34f},{0.52f,0.50f},{0.52f,1.0f}}}};
        case 'i': return {0.22f, {{{0.11f,0.34f},{0.11f,1.0f}}, {{0.11f,0.06f},{0.11f,0.16f}}}};
        case 'j': return {0.28f, {{{0.20f,0.34f},{0.20f,1.14f},{0.08f,1.26f},{0.0f,1.22f}}, {{0.20f,0.06f},{0.20f,0.16f}}}};
        case 'k': return {0.52f, {{{0.0f,0.0f},{0.0f,1.0f}}, {{0.48f,0.34f},{0.0f,0.72f}}, {{0.18f,0.58f},{0.50f,1.0f}}}};
        case 'l': return {0.22f, {{{0.11f,0.0f},{0.11f,0.92f},{0.20f,1.0f}}}};
        case 'm': return {0.78f, {{{0.0f,0.34f},{0.0f,1.0f}}, {{0.0f,0.50f},{0.12f,0.34f},{0.28f,0.34f},{0.39f,0.48f},{0.39f,1.0f}}, {{0.39f,0.50f},{0.51f,0.34f},{0.67f,0.34f},{0.78f,0.48f},{0.78f,1.0f}}}};
        case 'n': return {0.54f, {{{0.0f,0.34f},{0.0f,1.0f}}, {{0.0f,0.50f},{0.16f,0.34f},{0.38f,0.34f},{0.52f,0.50f},{0.52f,1.0f}}}};
        case 'o': return {0.56f, {{{0.18f,0.34f},{0.38f,0.34f},{0.56f,0.52f},{0.56f,0.82f},{0.38f,1.0f},{0.18f,1.0f},{0.0f,0.82f},{0.0f,0.52f},{0.18f,0.34f}}}};
        case 'p': return {0.56f, {{{0.0f,0.34f},{0.0f,1.28f}}, {{0.0f,0.50f},{0.16f,0.34f},{0.38f,0.34f},{0.54f,0.50f},{0.54f,0.84f},{0.38f,1.0f},{0.16f,1.0f},{0.0f,0.86f}}}};
        case 'q': return {0.56f, {{{0.54f,0.34f},{0.54f,1.28f}}, {{0.54f,0.50f},{0.38f,0.34f},{0.16f,0.34f},{0.0f,0.50f},{0.0f,0.84f},{0.16f,1.0f},{0.38f,1.0f},{0.54f,0.86f}}}};
        case 'r': return {0.40f, {{{0.0f,0.34f},{0.0f,1.0f}}, {{0.0f,0.54f},{0.16f,0.36f},{0.38f,0.36f}}}};
        case 's': return {0.50f, {{{0.48f,0.44f},{0.36f,0.34f},{0.14f,0.34f},{0.02f,0.44f},{0.02f,0.56f},{0.16f,0.64f},{0.38f,0.70f},{0.50f,0.80f},{0.50f,0.90f},{0.36f,1.0f},{0.12f,1.0f},{0.0f,0.90f}}}};
        case 't': return {0.40f, {{{0.18f,0.08f},{0.18f,0.90f},{0.28f,1.0f},{0.38f,0.96f}}, {{0.0f,0.36f},{0.36f,0.36f}}}};
        case 'u': return {0.54f, {{{0.0f,0.34f},{0.0f,0.84f},{0.16f,1.0f},{0.38f,1.0f},{0.52f,0.84f}}, {{0.52f,0.34f},{0.52f,1.0f}}}};
        case 'v': return {0.52f, {{{0.0f,0.34f},{0.26f,1.0f},{0.52f,0.34f}}}};
        case 'w': return {0.72f, {{{0.0f,0.34f},{0.18f,1.0f},{0.36f,0.52f},{0.54f,1.0f},{0.72f,0.34f}}}};
        case 'x': return {0.50f, {{{0.0f,0.34f},{0.50f,1.0f}}, {{0.50f,0.34f},{0.0f,1.0f}}}};
        case 'y': return {0.52f, {{{0.0f,0.34f},{0.26f,0.96f}}, {{0.52f,0.34f},{0.16f,1.26f},{0.04f,1.26f}}}};
        case 'z': return {0.48f, {{{0.0f,0.34f},{0.48f,0.34f},{0.0f,1.0f},{0.48f,1.0f}}}};

        // Digits
        case '0': return {0.60f, {{{0.18f,0.0f},{0.42f,0.0f},{0.60f,0.22f},{0.60f,0.78f},{0.42f,1.0f},{0.18f,1.0f},{0.0f,0.78f},{0.0f,0.22f},{0.18f,0.0f}}, {{0.10f,0.84f},{0.50f,0.16f}}}};
        case '1': return {0.42f, {{{0.08f,0.20f},{0.24f,0.0f},{0.24f,1.0f}}, {{0.04f,1.0f},{0.42f,1.0f}}}};
        case '2': return {0.58f, {{{0.02f,0.20f},{0.18f,0.0f},{0.42f,0.0f},{0.58f,0.18f},{0.58f,0.36f},{0.0f,1.0f},{0.58f,1.0f}}}};
        case '3': return {0.58f, {{{0.04f,0.16f},{0.18f,0.0f},{0.42f,0.0f},{0.56f,0.16f},{0.56f,0.34f},{0.40f,0.48f},{0.22f,0.48f}}, {{0.40f,0.48f},{0.58f,0.62f},{0.58f,0.84f},{0.42f,1.0f},{0.16f,1.0f},{0.02f,0.84f}}}};
        case '4': return {0.60f, {{{0.44f,1.0f},{0.44f,0.0f},{0.0f,0.66f},{0.60f,0.66f}}}};
        case '5': return {0.58f, {{{0.54f,0.0f},{0.06f,0.0f},{0.04f,0.44f},{0.40f,0.44f},{0.58f,0.60f},{0.58f,0.84f},{0.40f,1.0f},{0.14f,1.0f},{0.0f,0.86f}}}};
        case '6': return {0.58f, {{{0.52f,0.12f},{0.38f,0.0f},{0.18f,0.0f},{0.0f,0.24f},{0.0f,0.82f},{0.18f,1.0f},{0.42f,1.0f},{0.58f,0.82f},{0.58f,0.60f},{0.42f,0.46f},{0.16f,0.46f},{0.0f,0.60f}}}};
        case '7': return {0.56f, {{{0.0f,0.0f},{0.56f,0.0f},{0.20f,1.0f}}}};
        case '8': return {0.58f, {{{0.20f,0.48f},{0.04f,0.34f},{0.04f,0.16f},{0.18f,0.0f},{0.40f,0.0f},{0.54f,0.16f},{0.54f,0.34f},{0.38f,0.48f},{0.20f,0.48f},{0.0f,0.64f},{0.0f,0.84f},{0.18f,1.0f},{0.40f,1.0f},{0.58f,0.84f},{0.58f,0.64f},{0.38f,0.48f}}}};
        case '9': return {0.58f, {{{0.06f,0.88f},{0.20f,1.0f},{0.40f,1.0f},{0.58f,0.76f},{0.58f,0.18f},{0.40f,0.0f},{0.18f,0.0f},{0.0f,0.18f},{0.0f,0.40f},{0.18f,0.54f},{0.42f,0.54f},{0.58f,0.40f}}}};

        // Punctuation & spaces
        case '!': return {0.22f, {{{0.11f,0.0f},{0.11f,0.70f}}, {{0.11f,0.90f},{0.11f,1.0f}}}};
        case '?': return {0.52f, {{{0.04f,0.20f},{0.18f,0.0f},{0.38f,0.0f},{0.50f,0.16f},{0.50f,0.34f},{0.26f,0.54f},{0.26f,0.70f}}, {{0.26f,0.90f},{0.26f,1.0f}}}};
        case '.': return {0.20f, {{{0.10f,0.90f},{0.10f,1.0f}}}};
        case ',': return {0.22f, {{{0.14f,0.88f},{0.06f,1.12f}}}};
        case '-': return {0.42f, {{{0.04f,0.52f},{0.38f,0.52f}}}};
        case '+': return {0.52f, {{{0.04f,0.52f},{0.48f,0.52f}}, {{0.26f,0.28f},{0.26f,0.76f}}}};
        case '/': return {0.46f, {{{0.04f,1.0f},{0.42f,0.0f}}}};
        case ':': return {0.20f, {{{0.10f,0.36f},{0.10f,0.46f}}, {{0.10f,0.88f},{0.10f,0.98f}}}};
        case '\'': return {0.20f, {{{0.10f,0.0f},{0.10f,0.24f}}}};
        case '(': return {0.30f, {{{0.28f,0.0f},{0.10f,0.28f},{0.10f,0.72f},{0.28f,1.0f}}}};
        case ')': return {0.30f, {{{0.02f,0.0f},{0.20f,0.28f},{0.20f,0.72f},{0.02f,1.0f}}}};
        case ' ': return {0.42f, {}};
        default: return {0.45f, {}};
    }
}

void append_num(std::ostringstream& oss, float v) {
    char buf[32];
    std::snprintf(buf, sizeof(buf), "%.3f", v);
    oss << buf;
}

std::string to_lower_str(std::string s) {
    for (char& c : s) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    return s;
}

} // namespace

std::string generate_text_svg_path_mm(const std::string& text,
                                      float center_x_mm,
                                      float center_y_mm,
                                      float height_mm,
                                      bool as_filled_outline,
                                      float letter_spacing_ratio) {
    if (text.empty() || height_mm <= 0.5f) return "";

    const float spacing = std::clamp(letter_spacing_ratio, 0.05f, 1.0f);
    std::vector<GlyphDef> glyphs;
    glyphs.reserve(text.size());

    float total_w_norm = 0.0f;
    for (size_t i = 0; i < text.size(); ++i) {
        GlyphDef g = lookup_glyph(text[i]);
        total_w_norm += g.advance;
        if (i + 1 < text.size()) total_w_norm += spacing;
        glyphs.push_back(std::move(g));
    }

    const float total_w_mm = total_w_norm * height_mm;
    const float origin_x = center_x_mm - 0.5f * total_w_mm;
    const float origin_y = center_y_mm - 0.5f * height_mm;

    if (!as_filled_outline) {
        std::ostringstream oss;
        float cursor_x = origin_x;
        for (size_t i = 0; i < glyphs.size(); ++i) {
            for (const auto& stroke : glyphs[i].strokes) {
                if (stroke.size() < 2) continue;
                oss << "M ";
                append_num(oss, cursor_x + stroke[0].x * height_mm);
                oss << " ";
                append_num(oss, origin_y + stroke[0].y * height_mm);
                for (size_t p = 1; p < stroke.size(); ++p) {
                    oss << " L ";
                    append_num(oss, cursor_x + stroke[p].x * height_mm);
                    oss << " ";
                    append_num(oss, origin_y + stroke[p].y * height_mm);
                }
                oss << " ";
            }
            cursor_x += (glyphs[i].advance + spacing) * height_mm;
        }
        return oss.str();
    }

    // Filled bold block text via Clipper2 stroke inflation (1000 units = 1 mm)
    constexpr double kScale = 1000.0;
    Clipper2Lib::Paths64 open_strokes;
    float cursor_x = origin_x;
    for (size_t i = 0; i < glyphs.size(); ++i) {
        for (const auto& stroke : glyphs[i].strokes) {
            if (stroke.size() < 2) continue;
            Clipper2Lib::Path64 path;
            path.reserve(stroke.size());
            for (const auto& pt : stroke) {
                int64_t ix = static_cast<int64_t>(std::llround((cursor_x + pt.x * height_mm) * kScale));
                int64_t iy = static_cast<int64_t>(std::llround((origin_y + pt.y * height_mm) * kScale));
                path.emplace_back(ix, iy);
            }
            open_strokes.push_back(std::move(path));
        }
        cursor_x += (glyphs[i].advance + spacing) * height_mm;
    }

    if (open_strokes.empty()) return "";

    double half_stroke = std::max(0.6, static_cast<double>(height_mm) * 0.085) * kScale;
    Clipper2Lib::Paths64 inflated = Clipper2Lib::InflatePaths(
        open_strokes, half_stroke, Clipper2Lib::JoinType::Round, Clipper2Lib::EndType::Round);
    Clipper2Lib::Paths64 merged = Clipper2Lib::Union(inflated, Clipper2Lib::FillRule::NonZero);

    std::ostringstream oss;
    for (const auto& poly : merged) {
        if (poly.size() < 3) continue;
        oss << "M ";
        append_num(oss, static_cast<float>(poly[0].x / kScale));
        oss << " ";
        append_num(oss, static_cast<float>(poly[0].y / kScale));
        for (size_t i = 1; i < poly.size(); ++i) {
            oss << " L ";
            append_num(oss, static_cast<float>(poly[i].x / kScale));
            oss << " ";
            append_num(oss, static_cast<float>(poly[i].y / kScale));
        }
        oss << " Z ";
    }
    return oss.str();
}

std::string generate_shape_svg_path_mm(const std::string& shape_name,
                                       float cx,
                                       float cy,
                                       float w,
                                       float h,
                                       int points) {
    if (w <= 0.5f || h <= 0.5f) return "";
    const std::string s = to_lower_str(shape_name);
    const float rx = 0.5f * w;
    const float ry = 0.5f * h;
    std::ostringstream oss;

    auto emit_poly = [&](const std::vector<StrokePt>& pts) {
        if (pts.size() < 3) return;
        oss << "M ";
        append_num(oss, pts[0].x);
        oss << " ";
        append_num(oss, pts[0].y);
        for (size_t i = 1; i < pts.size(); ++i) {
            oss << " L ";
            append_num(oss, pts[i].x);
            oss << " ";
            append_num(oss, pts[i].y);
        }
        oss << " Z";
    };

    if (s == "rect" || s == "rectangle" || s == "square") {
        emit_poly({{cx - rx, cy - ry}, {cx + rx, cy - ry}, {cx + rx, cy + ry}, {cx - rx, cy + ry}});
    } else if (s == "rounded_rect") {
        float cr = std::min(rx, ry) * 0.25f;
        std::vector<StrokePt> pts;
        const float corners[4][2] = {
            {cx + rx - cr, cy - ry + cr},
            {cx + rx - cr, cy + ry - cr},
            {cx - rx + cr, cy + ry - cr},
            {cx - rx + cr, cy - ry + cr}
        };
        const float start_deg[4] = {-90.0f, 0.0f, 90.0f, 180.0f};
        for (int c = 0; c < 4; ++c) {
            for (int k = 0; k <= 6; ++k) {
                float a = (start_deg[c] + 15.0f * k) * (kPi / 180.0f);
                pts.push_back({corners[c][0] + cr * std::cos(a), corners[c][1] + cr * std::sin(a)});
            }
        }
        emit_poly(pts);
    } else if (s == "circle" || s == "ellipse" || s == "oval") {
        const int segs = 48;
        std::vector<StrokePt> pts;
        pts.reserve(segs);
        for (int i = 0; i < segs; ++i) {
            float a = (2.0f * kPi * i) / segs;
            pts.push_back({cx + rx * std::cos(a), cy + ry * std::sin(a)});
        }
        emit_poly(pts);
    } else if (s == "diamond") {
        emit_poly({{cx, cy - ry}, {cx + rx, cy}, {cx, cy + ry}, {cx - rx, cy}});
    } else if (s == "triangle") {
        emit_poly({{cx, cy - ry}, {cx + rx, cy + ry}, {cx - rx, cy + ry}});
    } else if (s == "hexagon" || s == "polygon") {
        int sides = (s == "hexagon") ? 6 : std::clamp(points, 3, 16);
        std::vector<StrokePt> pts;
        pts.reserve(static_cast<size_t>(sides));
        for (int i = 0; i < sides; ++i) {
            float a = -0.5f * kPi + (2.0f * kPi * i) / sides;
            pts.push_back({cx + rx * std::cos(a), cy + ry * std::sin(a)});
        }
        emit_poly(pts);
    } else if (s == "star") {
        int n = std::clamp(points, 4, 12);
        std::vector<StrokePt> pts;
        pts.reserve(static_cast<size_t>(n * 2));
        for (int i = 0; i < n * 2; ++i) {
            float a = -0.5f * kPi + (kPi * i) / n;
            float r_scale = (i % 2 == 0) ? 1.0f : 0.40f;
            pts.push_back({cx + rx * r_scale * std::cos(a), cy + ry * r_scale * std::sin(a)});
        }
        emit_poly(pts);
    } else if (s == "cross" || s == "plus") {
        // Balanced Greek/embroidery cross (arm thickness = 34% of width/height)
        float ax = rx * 0.34f;
        float ay = ry * 0.34f;
        emit_poly({
            {cx - ax, cy - ry}, {cx + ax, cy - ry},
            {cx + ax, cy - ay}, {cx + rx, cy - ay},
            {cx + rx, cy + ay}, {cx + ax, cy + ay},
            {cx + ax, cy + ry}, {cx - ax, cy + ry},
            {cx - ax, cy + ay}, {cx - rx, cy + ay},
            {cx - rx, cy - ay}, {cx - ax, cy - ay}
        });
    } else if (s == "heart") {
        const int segs = 64;
        std::vector<StrokePt> pts;
        pts.reserve(segs);
        for (int i = 0; i < segs; ++i) {
            float t = (2.0f * kPi * i) / segs;
            float st = std::sin(t);
            float hx = 16.0f * st * st * st;
            float hy = -(13.0f * std::cos(t) - 5.0f * std::cos(2.0f * t) - 2.0f * std::cos(3.0f * t) - std::cos(4.0f * t));
            // Normalize heart parametric curve (~[-16..16] x [-14..17]) into [-rx..rx] x [-ry..ry]
            pts.push_back({cx + (hx / 16.0f) * rx, cy + ((hy - 1.5f) / 15.5f) * ry});
        }
        emit_poly(pts);
    }

    return oss.str();
}

} // namespace eatstitch::geom
