#include "eatstitch/geom/inkstitch_font.hpp"
#include "eatstitch/api/json.hpp"

#include <pugixml.hpp>

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <unordered_map>
#include <unordered_set>

namespace eatstitch::geom {

namespace {

constexpr float kPxToMm = 25.4f / 96.0f; // Standard 96 DPI Inkscape/Ink/Stitch px -> mm

struct FontMeta {
    std::string name;
    std::string letter_case; // "upper", "lower", or ""
    float size_mm = 15.0f;
    float min_scale = 0.7f;
    float max_scale = 2.0f;
    float leading = 60.0f;
    float horiz_adv_x_default = 30.0f;
    float horiz_adv_x_space = 25.0f;
    std::unordered_map<std::string, float> horiz_adv_x;
    std::unordered_map<std::string, float> kerning_pairs;
};

bool parse_font_json(const std::string& raw, FontMeta& out) {
    // Strip UTF-8 BOM if present
    std::string s = raw;
    if (s.size() >= 3 && static_cast<unsigned char>(s[0]) == 0xEF &&
        static_cast<unsigned char>(s[1]) == 0xBB && static_cast<unsigned char>(s[2]) == 0xBF) {
        s.erase(0, 3);
    }
    auto parsed = json::parse(s);
    if (!parsed.ok || !parsed.value.is_object()) return false;
    const auto& o = parsed.value;
    if (o.contains("name") && o.get("name").is_string()) out.name = o.get("name").as_string();
    if (o.contains("letter_case") && o.get("letter_case").is_string()) out.letter_case = o.get("letter_case").as_string();
    if (o.contains("size")) out.size_mm = std::max(1.0f, o.get("size").as_float(15.0f));
    if (o.contains("min_scale")) out.min_scale = std::max(0.1f, o.get("min_scale").as_float(0.7f));
    if (o.contains("max_scale")) out.max_scale = std::max(out.min_scale, o.get("max_scale").as_float(2.0f));
    if (o.contains("leading")) out.leading = std::max(10.0f, o.get("leading").as_float(60.0f));
    if (o.contains("horiz_adv_x_default")) out.horiz_adv_x_default = o.get("horiz_adv_x_default").as_float(30.0f);
    if (o.contains("horiz_adv_x_space")) out.horiz_adv_x_space = o.get("horiz_adv_x_space").as_float(25.0f);

    if (o.contains("horiz_adv_x") && o.get("horiz_adv_x").is_object()) {
        for (const auto& kv : o.get("horiz_adv_x").as_object()) {
            out.horiz_adv_x[kv.first] = kv.second.as_float(out.horiz_adv_x_default);
        }
    }
    if (o.contains("kerning_pairs") && o.get("kerning_pairs").is_object()) {
        for (const auto& kv : o.get("kerning_pairs").as_object()) {
            out.kerning_pairs[kv.first] = kv.second.as_float(0.0f);
        }
    }
    return true;
}

// Split UTF-8 string into individual UTF-8 character strings.
std::vector<std::string> split_utf8_chars(const std::string& str) {
    std::vector<std::string> chars;
    size_t i = 0;
    while (i < str.size()) {
        unsigned char c = static_cast<unsigned char>(str[i]);
        size_t len = 1;
        if ((c & 0xE0) == 0xC0) len = 2;
        else if ((c & 0xF0) == 0xE0) len = 3;
        else if ((c & 0xF8) == 0xF0) len = 4;
        if (i + len > str.size()) len = 1;
        chars.push_back(str.substr(i, len));
        i += len;
    }
    return chars;
}

std::string rewrite_style_color(const std::string& style, const std::string& hex) {
    // Preserve all style properties (especially stroke-dasharray for running connectors!),
    // replacing non-none stroke/fill colors with `hex` and stripping display:none.
    std::string out;
    size_t pos = 0;
    bool saw_stroke = false;
    bool saw_fill = false;
    while (pos < style.size()) {
        size_t semi = style.find(';', pos);
        std::string item = (semi == std::string::npos) ? style.substr(pos) : style.substr(pos, semi - pos);
        pos = (semi == std::string::npos) ? style.size() : semi + 1;

        size_t colon = item.find(':');
        if (colon == std::string::npos) continue;
        std::string key = item.substr(0, colon);
        std::string val = item.substr(colon + 1);
        auto trim = [](std::string& t) {
            while (!t.empty() && std::isspace(static_cast<unsigned char>(t.front()))) t.erase(t.begin());
            while (!t.empty() && std::isspace(static_cast<unsigned char>(t.back()))) t.pop_back();
        };
        trim(key);
        trim(val);
        std::string low_key = key;
        std::transform(low_key.begin(), low_key.end(), low_key.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
        std::string low_val = val;
        std::transform(low_val.begin(), low_val.end(), low_val.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });

        if (low_key == "display" && low_val == "none") continue;
        if (low_key == "stroke") {
            saw_stroke = true;
            if (low_val != "none" && !low_val.empty()) val = hex;
        } else if (low_key == "fill") {
            saw_fill = true;
            if (low_val != "none" && !low_val.empty()) val = hex;
        }
        if (!out.empty()) out += ";";
        out += key + ":" + val;
    }
    if (!saw_stroke && !saw_fill) {
        if (!out.empty()) out += ";";
        out += "fill:none;stroke:" + hex;
    }
    return out;
}

void clone_glyph_subtree(pugi::xml_node src,
                         pugi::xml_node dst_parent,
                         const std::string& hex,
                         const std::string& id_prefix,
                         int& id_counter,
                         std::vector<std::string>& created_ids) {
    for (pugi::xml_node child : src.children()) {
        if (child.type() != pugi::node_element) continue;
        std::string tag = child.name();
        // Strip namespace prefix if present
        size_t col = tag.find(':');
        if (col != std::string::npos) tag = tag.substr(col + 1);

        if (tag == "g") {
            pugi::xml_node g = dst_parent.append_child("g");
            for (pugi::xml_attribute attr : child.attributes()) {
                std::string an = attr.name();
                if (an == "id") continue;
                if (an == "style") {
                    std::string cleaned = rewrite_style_color(attr.value(), hex);
                    if (!cleaned.empty()) g.append_attribute("style") = cleaned.c_str();
                } else {
                    g.append_attribute(an.c_str()) = attr.value();
                }
            }
            clone_glyph_subtree(child, g, hex, id_prefix, id_counter, created_ids);
        } else if (tag == "path") {
            pugi::xml_node p = dst_parent.append_child("path");
            std::string new_id = id_prefix + "_" + std::to_string(++id_counter);
            p.append_attribute("id") = new_id.c_str();
            created_ids.push_back(new_id);

            bool has_style = false;
            for (pugi::xml_attribute attr : child.attributes()) {
                std::string an = attr.name();
                if (an == "id") continue;
                if (an == "style") {
                    has_style = true;
                    std::string cleaned = rewrite_style_color(attr.value(), hex);
                    p.append_attribute("style") = cleaned.c_str();
                } else if (an == "stroke") {
                    std::string v = attr.value();
                    p.append_attribute("stroke") = (v == "none") ? "none" : hex.c_str();
                } else if (an == "fill") {
                    std::string v = attr.value();
                    p.append_attribute("fill") = (v == "none") ? "none" : hex.c_str();
                } else {
                    p.append_attribute(an.c_str()) = attr.value();
                }
            }
            if (!has_style && !p.attribute("stroke") && !p.attribute("fill")) {
                std::string st = "fill:none;stroke:" + hex;
                p.append_attribute("style") = st.c_str();
            }
        }
    }
}

void collect_glyph_layers(pugi::xml_node node, std::unordered_map<std::string, pugi::xml_node>& glyphs) {
    for (pugi::xml_node child : node.children()) {
        if (child.type() != pugi::node_element) continue;
        std::string tag = child.name();
        if (tag == "g") {
            const char* lbl = child.attribute("inkscape:label").as_string("");
            std::string label(lbl);
            const std::string prefix = "GlyphLayer-";
            if (label.rfind(prefix, 0) == 0 && label.size() > prefix.size()) {
                std::string ch = label.substr(prefix.size());
                glyphs[ch] = child;
                continue;
            }
            collect_glyph_layers(child, glyphs);
        }
    }
}

} // namespace

InkStitchTextResult add_inkstitch_font_text(SvgDocument& doc,
                                            const std::string& font_json,
                                            const std::string& font_svg,
                                            const std::string& text,
                                            float x_mm,
                                            float y_mm,
                                            float height_mm,
                                            ColorRGB color,
                                            const std::string& id_prefix,
                                            float arc_radius_mm) {
    InkStitchTextResult res;
    if (text.empty()) {
        res.error = "Text string is empty.";
        return res;
    }

    FontMeta meta;
    if (!parse_font_json(font_json, meta)) {
        res.error = "Failed to parse Ink/Stitch font.json metadata.";
        return res;
    }

    pugi::xml_document font_dom;
    auto parse_res = font_dom.load_buffer(font_svg.data(), font_svg.size());
    if (!parse_res) {
        res.error = std::string("Failed to parse Ink/Stitch font SVG: ") + parse_res.description();
        return res;
    }
    pugi::xml_node font_svg_root = font_dom.child("svg");
    if (!font_svg_root) {
        res.error = "Font SVG missing <svg> root element.";
        return res;
    }

    std::unordered_map<std::string, pugi::xml_node> glyphs;
    collect_glyph_layers(font_svg_root, glyphs);
    if (glyphs.empty()) {
        res.error = "No GlyphLayer-* groups found in Ink/Stitch font SVG.";
        return res;
    }

    // Apply font-mandated casing (e.g. uppercase-only monogram fonts like Emilio 20)
    std::string cased = text;
    if (meta.letter_case == "upper") {
        std::transform(cased.begin(), cased.end(), cased.begin(),
                       [](unsigned char c) { return static_cast<char>(std::toupper(c)); });
    } else if (meta.letter_case == "lower") {
        std::transform(cased.begin(), cased.end(), cased.begin(),
                       [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
    }

    float user_scale = (height_mm > 0.5f && meta.size_mm > 0.5f) ? (height_mm / meta.size_mm) : 1.0f;
    user_scale = std::clamp(user_scale, 0.25f, 4.0f);
    res.applied_scale = user_scale;
    res.scale_warning = (user_scale < meta.min_scale * 0.98f || user_scale > meta.max_scale * 1.02f);

    float unit_to_mm = kPxToMm * user_scale;

    char hex[16];
    std::snprintf(hex, sizeof(hex), "#%02x%02x%02x", color.r, color.g, color.b);

    // Build unique ID prefix that never collides with existing elements
    std::unordered_set<std::string> existing_ids;
    for (const auto& el : doc.elements) existing_ids.insert(el.id);
    std::string unique_prefix = id_prefix.empty() ? "font_text" : id_prefix;
    int suffix = 1;
    while (existing_ids.count(unique_prefix + "_1") > 0) {
        unique_prefix = (id_prefix.empty() ? "font_text" : id_prefix) + "_" + std::to_string(++suffix);
    }

    pugi::xml_node text_group = doc.append_mm_group(unique_prefix + "_group", "Text: " + text);

    auto chars = split_utf8_chars(cased);
    int id_counter = 0;

    // Split into lines so curved-arc layout can center each line independently
    std::vector<std::vector<std::string>> lines(1);
    for (const std::string& ch : chars) {
        if (ch == "\n") {
            lines.emplace_back();
        } else {
            lines.back().push_back(ch);
        }
    }

    const bool use_arc = (std::fabs(arc_radius_mm) >= 6.0f);
    constexpr float kRadToDeg = 180.0f / 3.14159265358979323846f;

    for (size_t line_idx = 0; line_idx < lines.size(); ++line_idx) {
        const auto& line = lines[line_idx];
        struct PlacedGlyph {
            pugi::xml_node node;
            float x_u = 0.0f;
            float adv_u = 0.0f;
        };
        std::vector<PlacedGlyph> placed;
        float cursor_x = 0.0f;
        std::string prev_ch;

        for (const std::string& ch : line) {
            if (ch == " ") {
                cursor_x += meta.horiz_adv_x_space;
                prev_ch.clear();
                continue;
            }
            if (!prev_ch.empty()) {
                auto kit = meta.kerning_pairs.find(prev_ch + " " + ch);
                if (kit != meta.kerning_pairs.end()) {
                    cursor_x -= kit->second;
                }
            }
            auto git = glyphs.find(ch);
            if (git == glyphs.end() && ch.size() == 1) {
                char alt_c = std::isupper(static_cast<unsigned char>(ch[0]))
                                 ? static_cast<char>(std::tolower(static_cast<unsigned char>(ch[0])))
                                 : static_cast<char>(std::toupper(static_cast<unsigned char>(ch[0])));
                git = glyphs.find(std::string(1, alt_c));
            }
            auto ait = meta.horiz_adv_x.find(ch);
            float adv = (ait != meta.horiz_adv_x.end()) ? ait->second : meta.horiz_adv_x_default;
            if (git != glyphs.end()) {
                placed.push_back({git->second, cursor_x, adv});
            }
            cursor_x += adv;
            prev_ch = ch;
        }

        const float line_w_mm = cursor_x * unit_to_mm;
        const float line_y_mm = static_cast<float>(line_idx) * meta.leading * unit_to_mm;

        for (const auto& pg : placed) {
            pugi::xml_node glyph_g = text_group.append_child("g");
            char xform[192];
            if (!use_arc) {
                std::snprintf(xform, sizeof(xform), "translate(%.4f,%.4f) scale(%.6f)",
                              pg.x_u * unit_to_mm, line_y_mm, unit_to_mm);
            } else {
                const float half_adv_mm = 0.5f * pg.adv_u * unit_to_mm;
                const float s_mm = (pg.x_u * unit_to_mm + half_adv_mm) - 0.5f * line_w_mm;
                if (arc_radius_mm > 0.0f) {
                    // Top arch (curves downward around circle center below baseline)
                    const float R = std::max(8.0f, arc_radius_mm - line_y_mm);
                    const float theta = s_mm / R;
                    const float px = R * std::sin(theta);
                    const float py = R * (1.0f - std::cos(theta)) + line_y_mm;
                    const float rot_deg = theta * kRadToDeg;
                    std::snprintf(xform, sizeof(xform),
                                  "translate(%.4f,%.4f) rotate(%.4f) translate(%.4f,0) scale(%.6f)",
                                  px, py, rot_deg, -half_adv_mm, unit_to_mm);
                } else {
                    // Bottom arch (curves upward around circle center above baseline, upright text)
                    const float R = std::max(8.0f, std::fabs(arc_radius_mm) + line_y_mm);
                    const float theta = s_mm / R;
                    const float px = R * std::sin(theta);
                    const float py = -R * (1.0f - std::cos(theta)) + line_y_mm;
                    const float rot_deg = -theta * kRadToDeg;
                    std::snprintf(xform, sizeof(xform),
                                  "translate(%.4f,%.4f) rotate(%.4f) translate(%.4f,0) scale(%.6f)",
                                  px, py, rot_deg, -half_adv_mm, unit_to_mm);
                }
            }
            glyph_g.append_attribute("transform") = xform;
            clone_glyph_subtree(pg.node, glyph_g, hex, unique_prefix, id_counter, res.created_ids);
        }
    }

    if (res.created_ids.empty()) {
        text_group.parent().remove_child(text_group);
        res.error = "None of the requested characters were found in font '" + meta.name + "'.";
        return res;
    }

    // Re-extract elements so we can measure exact mm bounds and center at (x_mm, y_mm)
    doc.rebuild_elements_from_dom();

    std::unordered_set<std::string> created_set(res.created_ids.begin(), res.created_ids.end());
    float min_x = 1e9f, min_y = 1e9f, max_x = -1e9f, max_y = -1e9f;
    bool has_pts = false;
    for (const auto& el : doc.elements) {
        if (!created_set.count(el.id)) continue;
        for (const auto& sp : el.subpaths) {
            for (const auto& pt : sp.points) {
                min_x = std::min(min_x, pt.x);
                min_y = std::min(min_y, pt.y);
                max_x = std::max(max_x, pt.x);
                max_y = std::max(max_y, pt.y);
                has_pts = true;
            }
        }
    }

    if (has_pts) {
        float cx = 0.5f * (min_x + max_x);
        float cy = 0.5f * (min_y + max_y);
        res.width_mm = max_x - min_x;
        res.height_mm = max_y - min_y;
        doc.transform_elements_mm(res.created_ids, x_mm - cx, y_mm - cy, 1.0f, 1.0f, 0.0f);
    }

    res.ok = true;
    return res;
}

} // namespace eatstitch::geom
