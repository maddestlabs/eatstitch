#include "eatstitch/svg/svg_document.hpp"
#include "eatstitch/geom/stroke_font.hpp"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <sstream>
#include <unordered_map>

namespace eatstitch {

namespace {

constexpr float kPi = 3.14159265358979323846f;
constexpr float kPxToMm = 25.4f / 96.0f; // Inkscape 96 DPI standard

struct Mat2D {
    // [ a c e ]
    // [ b d f ]
    // [ 0 0 1 ]
    float a = 1.0f, b = 0.0f;
    float c = 0.0f, d = 1.0f;
    float e = 0.0f, f = 0.0f;

    Vec2 apply(float x, float y) const {
        return {a * x + c * y + e, b * x + d * y + f};
    }

    static Mat2D multiply(const Mat2D& m1, const Mat2D& m2) {
        Mat2D r;
        r.a = m1.a * m2.a + m1.c * m2.b;
        r.b = m1.b * m2.a + m1.d * m2.b;
        r.c = m1.a * m2.c + m1.c * m2.d;
        r.d = m1.b * m2.c + m1.d * m2.d;
        r.e = m1.a * m2.e + m1.c * m2.f + m1.e;
        r.f = m1.b * m2.e + m1.d * m2.f + m1.f;
        return r;
    }

    float approx_scale() const {
        float sx = std::hypot(a, b);
        float sy = std::hypot(c, d);
        return 0.5f * (sx + sy);
    }

    Mat2D inverse() const {
        float det = a * d - b * c;
        if (std::fabs(det) < 1e-12f) return Mat2D{};
        float inv_det = 1.0f / det;
        Mat2D r;
        r.a = d * inv_det;
        r.b = -b * inv_det;
        r.c = -c * inv_det;
        r.d = a * inv_det;
        r.e = (c * f - d * e) * inv_det;
        r.f = (b * e - a * f) * inv_det;
        return r;
    }

    static Mat2D from_array(const float m[6]) {
        Mat2D r;
        r.a = m[0]; r.b = m[1]; r.c = m[2]; r.d = m[3]; r.e = m[4]; r.f = m[5];
        return r;
    }

    void to_array(float out[6]) const {
        out[0] = a; out[1] = b; out[2] = c; out[3] = d; out[4] = e; out[5] = f;
    }

    bool is_identity() const {
        return std::fabs(a - 1.0f) < 1e-4f && std::fabs(b) < 1e-4f &&
               std::fabs(c) < 1e-4f && std::fabs(d - 1.0f) < 1e-4f &&
               std::fabs(e) < 1e-4f && std::fabs(f) < 1e-4f;
    }

    std::string to_svg_matrix() const {
        char buf[160];
        std::snprintf(buf, sizeof(buf), "matrix(%.6g %.6g %.6g %.6g %.6g %.6g)", a, b, c, d, e, f);
        return std::string(buf);
    }
};

std::string trim(const std::string& s) {
    size_t start = 0;
    while (start < s.size() && std::isspace(static_cast<unsigned char>(s[start]))) ++start;
    size_t end = s.size();
    while (end > start && std::isspace(static_cast<unsigned char>(s[end - 1]))) --end;
    return s.substr(start, end - start);
}

std::string to_lower(std::string s) {
    for (char& ch : s) ch = static_cast<char>(std::tolower(static_cast<unsigned char>(ch)));
    return s;
}

float parse_length_mm(const char* str, float fallback_mm) {
    if (!str || !*str) return fallback_mm;
    char* endp = nullptr;
    float val = std::strtof(str, &endp);
    if (endp == str) return fallback_mm;
    std::string unit = to_lower(trim(endp));
    if (unit == "mm") return val;
    if (unit == "cm") return val * 10.0f;
    if (unit == "in") return val * 25.4f;
    if (unit == "pt") return val * (25.4f / 72.0f);
    if (unit == "pc") return val * (25.4f / 6.0f);
    // px or unitless
    return val * kPxToMm;
}

bool parse_color_css(const std::string& raw, ColorRGB& out) {
    std::string s = to_lower(trim(raw));
    if (s.empty() || s == "none" || s == "transparent") return false;

    if (s[0] == '#') {
        unsigned int hex = 0;
        if (s.size() == 4) {
            int r = std::stoi(s.substr(1, 1), nullptr, 16);
            int g = std::stoi(s.substr(2, 1), nullptr, 16);
            int b = std::stoi(s.substr(3, 1), nullptr, 16);
            out = {static_cast<uint8_t>(r * 17), static_cast<uint8_t>(g * 17), static_cast<uint8_t>(b * 17)};
            return true;
        }
        if (s.size() == 7 && std::sscanf(s.c_str() + 1, "%x", &hex) == 1) {
            out = {
                static_cast<uint8_t>((hex >> 16) & 0xFF),
                static_cast<uint8_t>((hex >> 8) & 0xFF),
                static_cast<uint8_t>(hex & 0xFF)
            };
            return true;
        }
    } else if (s.rfind("rgb(", 0) == 0) {
        int r = 0, g = 0, b = 0;
        if (std::sscanf(s.c_str(), "rgb(%d,%d,%d)", &r, &g, &b) == 3 ||
            std::sscanf(s.c_str(), "rgb(%d, %d, %d)", &r, &g, &b) == 3) {
            out = {
                static_cast<uint8_t>(std::clamp(r, 0, 255)),
                static_cast<uint8_t>(std::clamp(g, 0, 255)),
                static_cast<uint8_t>(std::clamp(b, 0, 255))
            };
            return true;
        }
    } else {
        static const std::unordered_map<std::string, ColorRGB> kNamed = {
            {"black", {0, 0, 0}}, {"white", {255, 255, 255}}, {"red", {255, 0, 0}},
            {"green", {0, 128, 0}}, {"blue", {0, 0, 255}}, {"yellow", {255, 255, 0}},
            {"cyan", {0, 255, 255}}, {"magenta", {255, 0, 255}}, {"navy", {0, 0, 128}},
            {"gray", {128, 128, 128}}, {"grey", {128, 128, 128}}, {"orange", {255, 165, 0}},
            {"purple", {128, 0, 128}}, {"brown", {165, 42, 42}}, {"pink", {255, 192, 203}},
        };
        auto it = kNamed.find(s);
        if (it != kNamed.end()) {
            out = it->second;
            return true;
        }
    }
    return false;
}

std::vector<float> parse_number_list(const std::string& s) {
    std::vector<float> nums;
    const char* p = s.c_str();
    while (*p) {
        while (*p && (std::isspace(static_cast<unsigned char>(*p)) || *p == ',')) ++p;
        if (!*p) break;
        char* endp = nullptr;
        float v = std::strtof(p, &endp);
        if (endp == p) break;
        nums.push_back(v);
        p = endp;
    }
    return nums;
}

Mat2D parse_transform_attr(const char* str) {
    Mat2D result;
    if (!str || !*str) return result;
    const char* p = str;
    while (*p) {
        while (*p && (std::isspace(static_cast<unsigned char>(*p)) || *p == ',')) ++p;
        if (!*p) break;
        const char* name_start = p;
        while (*p && std::isalpha(static_cast<unsigned char>(*p))) ++p;
        std::string name(name_start, p);
        while (*p && std::isspace(static_cast<unsigned char>(*p))) ++p;
        if (*p != '(') break;
        ++p;
        const char* args_start = p;
        while (*p && *p != ')') ++p;
        std::string args(args_start, p);
        if (*p == ')') ++p;

        auto v = parse_number_list(args);
        Mat2D m;
        if (name == "translate" && !v.empty()) {
            m.e = v[0];
            m.f = (v.size() >= 2) ? v[1] : 0.0f;
        } else if (name == "scale" && !v.empty()) {
            m.a = v[0];
            m.d = (v.size() >= 2) ? v[1] : v[0];
        } else if (name == "rotate" && !v.empty()) {
            float rad = v[0] * kPi / 180.0f;
            float cs = std::cos(rad);
            float sn = std::sin(rad);
            m.a = cs; m.b = sn; m.c = -sn; m.d = cs;
            if (v.size() >= 3) {
                Mat2D t1{1, 0, 0, 1, v[1], v[2]};
                Mat2D t2{1, 0, 0, 1, -v[1], -v[2]};
                m = Mat2D::multiply(t1, Mat2D::multiply(m, t2));
            }
        } else if (name == "matrix" && v.size() >= 6) {
            m.a = v[0]; m.b = v[1]; m.c = v[2];
            m.d = v[3]; m.e = v[4]; m.f = v[5];
        } else if (name == "skewX" && !v.empty()) {
            m.c = std::tan(v[0] * kPi / 180.0f);
        } else if (name == "skewY" && !v.empty()) {
            m.b = std::tan(v[0] * kPi / 180.0f);
        }
        result = Mat2D::multiply(result, m);
    }
    return result;
}

struct StyleState {
    bool visible = true;
    bool has_fill = true; // SVG default fill is black
    ColorRGB fill_color{0, 0, 0};
    bool fill_even_odd = false;
    bool has_stroke = false; // SVG default stroke is none
    ColorRGB stroke_color{0, 0, 0};
    float stroke_width_user = 1.0f;
    bool stroke_dashed = false;
};

void apply_style_pair(StyleState& st, const std::string& key, const std::string& val) {
    std::string k = to_lower(trim(key));
    std::string v = trim(val);
    std::string vl = to_lower(v);

    if (k == "display") {
        if (vl == "none") st.visible = false;
    } else if (k == "visibility") {
        if (vl == "hidden" || vl == "collapse") st.visible = false;
    } else if (k == "fill") {
        if (vl == "none" || vl == "transparent") {
            st.has_fill = false;
        } else {
            ColorRGB c;
            if (parse_color_css(v, c)) {
                st.has_fill = true;
                st.fill_color = c;
            }
        }
    } else if (k == "fill-opacity") {
        if (std::strtof(v.c_str(), nullptr) <= 0.001f) st.has_fill = false;
    } else if (k == "fill-rule") {
        st.fill_even_odd = (vl == "evenodd");
    } else if (k == "stroke") {
        if (vl == "none" || vl == "transparent") {
            st.has_stroke = false;
        } else {
            ColorRGB c;
            if (parse_color_css(v, c)) {
                st.has_stroke = true;
                st.stroke_color = c;
            }
        }
    } else if (k == "stroke-width") {
        st.stroke_width_user = std::strtof(v.c_str(), nullptr);
    } else if (k == "stroke-dasharray") {
        st.stroke_dashed = (!vl.empty() && vl != "none");
    }
}

void apply_node_style(StyleState& st, pugi::xml_node node) {
    // Presentation attributes first (lower priority than inline style)
    const char* pres_keys[] = {
        "display", "visibility", "fill", "fill-opacity", "fill-rule",
        "stroke", "stroke-width", "stroke-dasharray"
    };
    for (const char* pk : pres_keys) {
        if (auto attr = node.attribute(pk)) {
            apply_style_pair(st, pk, attr.value());
        }
    }
    // Inline style="..." overrides presentation attributes
    if (auto style_attr = node.attribute("style")) {
        std::string s = style_attr.value();
        size_t pos = 0;
        while (pos < s.size()) {
            size_t semi = s.find(';', pos);
            if (semi == std::string::npos) semi = s.size();
            size_t colon = s.find(':', pos);
            if (colon != std::string::npos && colon < semi) {
                apply_style_pair(st, s.substr(pos, colon - pos), s.substr(colon + 1, semi - colon - 1));
            }
            pos = semi + 1;
        }
    }
}

bool parse_bool_attr(const char* v, bool def) {
    if (!v || !*v) return def;
    std::string s = to_lower(trim(v));
    if (s == "true" || s == "1" || s == "yes") return true;
    if (s == "false" || s == "0" || s == "no") return false;
    return def;
}

void parse_inkstitch_params(pugi::xml_node node, EmbroideryParams& p) {
    auto get_f = [&](const char* name, float& dst) {
        if (auto a = node.attribute(name)) {
            char* endp = nullptr;
            float v = std::strtof(a.value(), &endp);
            if (endp != a.value()) dst = v;
        }
    };
    auto get_i = [&](const char* name, int& dst) {
        if (auto a = node.attribute(name)) {
            dst = a.as_int(dst);
        }
    };
    auto get_b = [&](const char* name, bool& dst) {
        if (auto a = node.attribute(name)) {
            dst = parse_bool_attr(a.value(), dst);
        }
    };

    get_f("inkstitch:angle", p.angle_deg);
    get_f("inkstitch:row_spacing_mm", p.row_spacing_mm);
    get_f("inkstitch:max_stitch_length_mm", p.max_stitch_length_mm);
    get_i("inkstitch:stagger", p.stagger);
    get_f("inkstitch:expand_mm", p.expand_mm);
    get_b("inkstitch:fill_underlay", p.fill_underlay);
    get_f("inkstitch:fill_underlay_row_spacing_mm", p.fill_underlay_row_spacing_mm);
    get_f("inkstitch:fill_underlay_inset_mm", p.fill_underlay_inset_mm);
    get_f("inkstitch:fill_underlay_max_stitch_length_mm", p.fill_underlay_max_stitch_length_mm);

    get_f("inkstitch:running_stitch_length_mm", p.running_stitch_length_mm);
    get_i("inkstitch:bean_stitch_repeats", p.bean_stitch_repeats);

    get_b("inkstitch:satin_column", p.satin_column);
    get_f("inkstitch:zigzag_spacing_mm", p.zigzag_spacing_mm);
    get_f("inkstitch:pull_compensation_mm", p.pull_compensation_mm);
    get_b("inkstitch:center_walk_underlay", p.center_walk_underlay);
    get_b("inkstitch:contour_underlay", p.contour_underlay);
    get_b("inkstitch:zigzag_underlay", p.zigzag_underlay);

    get_i("inkstitch:ties", p.ties);
    get_b("inkstitch:trim_after", p.trim_after);
    get_b("inkstitch:stop_after", p.stop_after);
}

// Adaptive cubic Bezier flattening in mm space
void flatten_cubic(Vec2 p0, Vec2 p1, Vec2 p2, Vec2 p3, float tol_mm, std::vector<Vec2>& out, int depth = 0) {
    if (depth >= 8) {
        out.push_back(p3);
        return;
    }
    float dx = p3.x - p0.x;
    float dy = p3.y - p0.y;
    float d2 = std::abs((p1.x - p3.x) * dy - (p1.y - p3.y) * dx);
    float d3 = std::abs((p2.x - p3.x) * dy - (p2.y - p3.y) * dx);
    float len_sq = dx * dx + dy * dy;
    if ((d2 + d3) * (d2 + d3) <= tol_mm * tol_mm * std::max(len_sq, 1e-6f)) {
        out.push_back(p3);
        return;
    }
    Vec2 p01{(p0.x + p1.x) * 0.5f, (p0.y + p1.y) * 0.5f};
    Vec2 p12{(p1.x + p2.x) * 0.5f, (p1.y + p2.y) * 0.5f};
    Vec2 p23{(p2.x + p3.x) * 0.5f, (p2.y + p3.y) * 0.5f};
    Vec2 p012{(p01.x + p12.x) * 0.5f, (p01.y + p12.y) * 0.5f};
    Vec2 p123{(p12.x + p23.x) * 0.5f, (p12.y + p23.y) * 0.5f};
    Vec2 p0123{(p012.x + p123.x) * 0.5f, (p012.y + p123.y) * 0.5f};
    flatten_cubic(p0, p01, p012, p0123, tol_mm, out, depth + 1);
    flatten_cubic(p0123, p123, p23, p3, tol_mm, out, depth + 1);
}

void flatten_arc(Vec2 p0, float rx, float ry, float rot_deg, bool large_arc, bool sweep, Vec2 p1,
                 const Mat2D& xform, std::vector<Vec2>& out) {
    if (std::hypot(p1.x - p0.x, p1.y - p0.y) < 1e-5f) return;
    rx = std::abs(rx);
    ry = std::abs(ry);
    if (rx < 1e-5f || ry < 1e-5f) {
        out.push_back(xform.apply(p1.x, p1.y));
        return;
    }
    float phi = rot_deg * kPi / 180.0f;
    float cphi = std::cos(phi);
    float sphi = std::sin(phi);

    float dx2 = (p0.x - p1.x) * 0.5f;
    float dy2 = (p0.y - p1.y) * 0.5f;
    float x1p = cphi * dx2 + sphi * dy2;
    float y1p = -sphi * dx2 + cphi * dy2;

    float lambda = (x1p * x1p) / (rx * rx) + (y1p * y1p) / (ry * ry);
    if (lambda > 1.0f) {
        float s = std::sqrt(lambda);
        rx *= s;
        ry *= s;
    }

    float num = std::max(0.0f, rx * rx * ry * ry - rx * rx * y1p * y1p - ry * ry * x1p * x1p);
    float den = rx * rx * y1p * y1p + ry * ry * x1p * x1p;
    float coef = (den > 1e-9f) ? std::sqrt(num / den) : 0.0f;
    if (large_arc == sweep) coef = -coef;

    float cxp = coef * (rx * y1p / ry);
    float cyp = coef * (-ry * x1p / rx);
    float cx = cphi * cxp - sphi * cyp + (p0.x + p1.x) * 0.5f;
    float cy = sphi * cxp + cphi * cyp + (p0.y + p1.y) * 0.5f;

    auto angle_between = [](float ux, float uy, float vx, float vy) {
        float dot = ux * vx + uy * vy;
        float len = std::hypot(ux, uy) * std::hypot(vx, vy);
        float a = std::acos(std::clamp(dot / std::max(len, 1e-9f), -1.0f, 1.0f));
        return (ux * vy - uy * vx < 0.0f) ? -a : a;
    };

    float theta1 = angle_between(1.0f, 0.0f, (x1p - cxp) / rx, (y1p - cyp) / ry);
    float dtheta = angle_between((x1p - cxp) / rx, (y1p - cyp) / ry, (-x1p - cxp) / rx, (-y1p - cyp) / ry);
    if (!sweep && dtheta > 0.0f) dtheta -= 2.0f * kPi;
    if (sweep && dtheta < 0.0f) dtheta += 2.0f * kPi;

    int steps = std::clamp(static_cast<int>(std::ceil(std::abs(dtheta) / (kPi / 12.0f))), 2, 64);
    for (int i = 1; i <= steps; ++i) {
        float t = theta1 + dtheta * (static_cast<float>(i) / static_cast<float>(steps));
        float ex = rx * std::cos(t);
        float ey = ry * std::sin(t);
        float wx = cphi * ex - sphi * ey + cx;
        float wy = sphi * ex + cphi * ey + cy;
        out.push_back(xform.apply(wx, wy));
    }
}

struct PathScanner {
    const char* p;

    void skip_ws_comma() {
        while (*p && (std::isspace(static_cast<unsigned char>(*p)) || *p == ',')) ++p;
    }

    bool has_number() {
        skip_ws_comma();
        return *p && (std::isdigit(static_cast<unsigned char>(*p)) || *p == '-' || *p == '+' || *p == '.');
    }

    float next_float() {
        skip_ws_comma();
        char* endp = nullptr;
        float v = std::strtof(p, &endp);
        p = (endp != p) ? endp : (*p ? p + 1 : p);
        return v;
    }

    bool next_flag() {
        skip_ws_comma();
        if (*p == '0' || *p == '1') {
            bool f = (*p == '1');
            ++p;
            return f;
        }
        return next_float() != 0.0f;
    }
};

std::vector<Polyline> parse_svg_path_d(const char* d_str, const Mat2D& xform) {
    std::vector<Polyline> polys;
    if (!d_str || !*d_str) return polys;

    PathScanner sc{d_str};
    Polyline cur;
    Vec2 pos{0.0f, 0.0f};
    Vec2 start{0.0f, 0.0f};
    Vec2 last_ctrl{0.0f, 0.0f};
    char last_cmd = 0;
    char cmd = 0;
    constexpr float kTolMm = 0.06f;

    auto flush_cur = [&]() {
        if (cur.points.size() >= 2) {
            polys.push_back(std::move(cur));
        }
        cur = Polyline{};
    };

    while (true) {
        sc.skip_ws_comma();
        if (!*sc.p) break;

        if (std::isalpha(static_cast<unsigned char>(*sc.p))) {
            cmd = *sc.p++;
        } else if (cmd == 0) {
            break;
        }

        if (cmd == 'Z' || cmd == 'z') {
            cur.closed = true;
            pos = start;
            flush_cur();
            last_cmd = cmd;
            cmd = 0;
            continue;
        }

        if (!sc.has_number()) {
            cmd = 0;
            continue;
        }

        switch (cmd) {
            case 'M':
            case 'm': {
                flush_cur();
                float x = sc.next_float();
                float y = sc.next_float();
                if (cmd == 'm') { x += pos.x; y += pos.y; }
                pos = {x, y};
                start = pos;
                cur.points.push_back(xform.apply(pos.x, pos.y));
                last_cmd = cmd;
                cmd = (cmd == 'M') ? 'L' : 'l'; // Subsequent coordinate pairs are implicit L/l
                break;
            }
            case 'L':
            case 'l': {
                float x = sc.next_float();
                float y = sc.next_float();
                if (cmd == 'l') { x += pos.x; y += pos.y; }
                pos = {x, y};
                cur.points.push_back(xform.apply(pos.x, pos.y));
                last_cmd = cmd;
                break;
            }
            case 'H':
            case 'h': {
                float x = sc.next_float();
                if (cmd == 'h') x += pos.x;
                pos.x = x;
                cur.points.push_back(xform.apply(pos.x, pos.y));
                last_cmd = cmd;
                break;
            }
            case 'V':
            case 'v': {
                float y = sc.next_float();
                if (cmd == 'v') y += pos.y;
                pos.y = y;
                cur.points.push_back(xform.apply(pos.x, pos.y));
                last_cmd = cmd;
                break;
            }
            case 'C':
            case 'c': {
                float x1 = sc.next_float(), y1 = sc.next_float();
                float x2 = sc.next_float(), y2 = sc.next_float();
                float x = sc.next_float(), y = sc.next_float();
                if (cmd == 'c') {
                    x1 += pos.x; y1 += pos.y;
                    x2 += pos.x; y2 += pos.y;
                    x += pos.x; y += pos.y;
                }
                flatten_cubic(xform.apply(pos.x, pos.y),
                              xform.apply(x1, y1),
                              xform.apply(x2, y2),
                              xform.apply(x, y),
                              kTolMm, cur.points);
                last_ctrl = {x2, y2};
                pos = {x, y};
                last_cmd = cmd;
                break;
            }
            case 'S':
            case 's': {
                Vec2 c1 = (last_cmd == 'C' || last_cmd == 'c' || last_cmd == 'S' || last_cmd == 's')
                              ? Vec2{2.0f * pos.x - last_ctrl.x, 2.0f * pos.y - last_ctrl.y}
                              : pos;
                float x2 = sc.next_float(), y2 = sc.next_float();
                float x = sc.next_float(), y = sc.next_float();
                if (cmd == 's') {
                    x2 += pos.x; y2 += pos.y;
                    x += pos.x; y += pos.y;
                }
                flatten_cubic(xform.apply(pos.x, pos.y),
                              xform.apply(c1.x, c1.y),
                              xform.apply(x2, y2),
                              xform.apply(x, y),
                              kTolMm, cur.points);
                last_ctrl = {x2, y2};
                pos = {x, y};
                last_cmd = cmd;
                break;
            }
            case 'Q':
            case 'q': {
                float x1 = sc.next_float(), y1 = sc.next_float();
                float x = sc.next_float(), y = sc.next_float();
                if (cmd == 'q') {
                    x1 += pos.x; y1 += pos.y;
                    x += pos.x; y += pos.y;
                }
                Vec2 c1{pos.x + (2.0f / 3.0f) * (x1 - pos.x), pos.y + (2.0f / 3.0f) * (y1 - pos.y)};
                Vec2 c2{x + (2.0f / 3.0f) * (x1 - x), y + (2.0f / 3.0f) * (y1 - y)};
                flatten_cubic(xform.apply(pos.x, pos.y),
                              xform.apply(c1.x, c1.y),
                              xform.apply(c2.x, c2.y),
                              xform.apply(x, y),
                              kTolMm, cur.points);
                last_ctrl = {x1, y1};
                pos = {x, y};
                last_cmd = cmd;
                break;
            }
            case 'T':
            case 't': {
                Vec2 q1 = (last_cmd == 'Q' || last_cmd == 'q' || last_cmd == 'T' || last_cmd == 't')
                              ? Vec2{2.0f * pos.x - last_ctrl.x, 2.0f * pos.y - last_ctrl.y}
                              : pos;
                float x = sc.next_float(), y = sc.next_float();
                if (cmd == 't') { x += pos.x; y += pos.y; }
                Vec2 c1{pos.x + (2.0f / 3.0f) * (q1.x - pos.x), pos.y + (2.0f / 3.0f) * (q1.y - pos.y)};
                Vec2 c2{x + (2.0f / 3.0f) * (q1.x - x), y + (2.0f / 3.0f) * (q1.y - y)};
                flatten_cubic(xform.apply(pos.x, pos.y),
                              xform.apply(c1.x, c1.y),
                              xform.apply(c2.x, c2.y),
                              xform.apply(x, y),
                              kTolMm, cur.points);
                last_ctrl = q1;
                pos = {x, y};
                last_cmd = cmd;
                break;
            }
            case 'A':
            case 'a': {
                float rx = sc.next_float(), ry = sc.next_float();
                float rot = sc.next_float();
                bool large_arc = sc.next_flag();
                bool sweep = sc.next_flag();
                float x = sc.next_float(), y = sc.next_float();
                if (cmd == 'a') { x += pos.x; y += pos.y; }
                flatten_arc(pos, rx, ry, rot, large_arc, sweep, {x, y}, xform, cur.points);
                pos = {x, y};
                last_cmd = cmd;
                break;
            }
            default:
                cmd = 0;
                break;
        }
    }
    flush_cur();
    return polys;
}

std::vector<Polyline> extract_shape_polylines(pugi::xml_node node, const Mat2D& xform) {
    std::string tag = node.name();
    if (tag == "path") {
        return parse_svg_path_d(node.attribute("d").value(), xform);
    }
    if (tag == "rect") {
        float x = node.attribute("x").as_float(0.0f);
        float y = node.attribute("y").as_float(0.0f);
        float w = node.attribute("width").as_float(0.0f);
        float h = node.attribute("height").as_float(0.0f);
        if (w <= 0.0f || h <= 0.0f) return {};
        Polyline pl;
        pl.closed = true;
        pl.points = {
            xform.apply(x, y), xform.apply(x + w, y),
            xform.apply(x + w, y + h), xform.apply(x, y + h)
        };
        return {pl};
    }
    if (tag == "circle" || tag == "ellipse") {
        float cx = node.attribute("cx").as_float(0.0f);
        float cy = node.attribute("cy").as_float(0.0f);
        float rx = (tag == "circle") ? node.attribute("r").as_float(0.0f) : node.attribute("rx").as_float(0.0f);
        float ry = (tag == "circle") ? rx : node.attribute("ry").as_float(0.0f);
        if (rx <= 0.0f || ry <= 0.0f) return {};
        Polyline pl;
        pl.closed = true;
        const int segs = 48;
        pl.points.reserve(segs);
        for (int i = 0; i < segs; ++i) {
            float a = (2.0f * kPi * static_cast<float>(i)) / static_cast<float>(segs);
            pl.points.push_back(xform.apply(cx + rx * std::cos(a), cy + ry * std::sin(a)));
        }
        return {pl};
    }
    if (tag == "polygon" || tag == "polyline") {
        auto nums = parse_number_list(node.attribute("points").value());
        if (nums.size() < 4) return {};
        Polyline pl;
        pl.closed = (tag == "polygon");
        for (size_t i = 0; i + 1 < nums.size(); i += 2) {
            pl.points.push_back(xform.apply(nums[i], nums[i + 1]));
        }
        return {pl};
    }
    if (tag == "line") {
        float x1 = node.attribute("x1").as_float(0.0f);
        float y1 = node.attribute("y1").as_float(0.0f);
        float x2 = node.attribute("x2").as_float(0.0f);
        float y2 = node.attribute("y2").as_float(0.0f);
        Polyline pl;
        pl.closed = false;
        pl.points = {xform.apply(x1, y1), xform.apply(x2, y2)};
        return {pl};
    }
    return {};
}

struct CommandSymbolUse {
    std::string id;
    std::string command; // "fill_start", "fill_end", "trim", "stop", "ignore_object", etc.
    Vec2 pos_mm{};
};

struct CommandConnector {
    std::string start_id;
    std::string end_id;
};

std::string strip_hash_prefix(const char* raw) {
    if (!raw || !*raw) return {};
    std::string s = trim(raw);
    if (!s.empty() && s[0] == '#') s.erase(0, 1);
    return s;
}

std::string extract_inkstitch_command_name(pugi::xml_node use_node) {
    const char* href = use_node.attribute("xlink:href").value();
    if (!href || !*href) href = use_node.attribute("href").value();
    if (!href || !*href) return {};
    std::string s = to_lower(strip_hash_prefix(href));
    const std::string prefix = "inkstitch_";
    size_t pos = s.find(prefix);
    if (pos == std::string::npos) return {};
    return s.substr(pos + prefix.size());
}

void walk_svg_node(pugi::xml_node node, const Mat2D& parent_xform, const StyleState& parent_style,
                   const std::string& current_layer,
                   const std::string& current_group_id,
                   const std::string& current_group_label,
                   std::vector<EmbroideryElement>& out_elements,
                   std::unordered_map<std::string, CommandSymbolUse>& out_cmd_uses,
                   std::vector<CommandConnector>& out_connectors) {
    for (pugi::xml_node child : node.children()) {
        std::string tag = child.name();
        if (tag == "defs" || tag == "metadata" || tag == "sodipodi:namedview" || tag == "image" || tag == "style") {
            continue;
        }

        StyleState st = parent_style;
        apply_node_style(st, child);
        if (!st.visible) continue;

        if (parse_bool_attr(child.attribute("inkstitch:ignore_layer").value(), false) ||
            parse_bool_attr(child.attribute("inkstitch:ignore_object").value(), false)) {
            continue;
        }

        Mat2D local_xform = parse_transform_attr(child.attribute("transform").value());
        Mat2D combined_xform = Mat2D::multiply(parent_xform, local_xform);

        if (tag == "use") {
            std::string cmd = extract_inkstitch_command_name(child);
            if (!cmd.empty()) {
                std::string uid = child.attribute("id").value();
                if (!uid.empty()) {
                    float ux = child.attribute("x").as_float(0.0f);
                    float uy = child.attribute("y").as_float(0.0f);
                    CommandSymbolUse use_info;
                    use_info.id = uid;
                    use_info.command = cmd;
                    use_info.pos_mm = combined_xform.apply(ux, uy);
                    out_cmd_uses[uid] = std::move(use_info);
                }
            }
            continue;
        }

        if (tag == "g" || tag == "svg") {
            std::string layer = current_layer;
            std::string g_id = current_group_id;
            std::string g_lbl = current_group_label;
            const char* lbl_attr = child.attribute("inkscape:label").value();
            if (lbl_attr && lbl_attr[0] != '\0') {
                layer = lbl_attr;
            }
            if (tag == "g" && g_id.empty()) {
                std::string gmode = child.attribute("inkscape:groupmode").value();
                std::string cid = child.attribute("id").value();
                if (gmode != "layer" && !cid.empty()) {
                    g_id = cid;
                    g_lbl = (lbl_attr && lbl_attr[0] != '\0') ? std::string(lbl_attr) : cid;
                }
            }
            walk_svg_node(child, combined_xform, st, layer, g_id, g_lbl, out_elements, out_cmd_uses, out_connectors);
            continue;
        }

        if (tag == "path") {
            const char* conn_start = child.attribute("inkscape:connection-start").value();
            const char* conn_end = child.attribute("inkscape:connection-end").value();
            if ((conn_start && *conn_start) || (conn_end && *conn_end)) {
                CommandConnector conn;
                conn.start_id = strip_hash_prefix(conn_start);
                conn.end_id = strip_hash_prefix(conn_end);
                if (!conn.start_id.empty() && !conn.end_id.empty()) {
                    out_connectors.push_back(std::move(conn));
                }
                continue; // Never stitch Inkscape command connectors
            }
        }

        if (tag == "path" || tag == "rect" || tag == "circle" || tag == "ellipse" ||
            tag == "polygon" || tag == "polyline" || tag == "line") {
            auto subpaths = extract_shape_polylines(child, combined_xform);
            if (subpaths.empty()) continue;

            EmbroideryElement elem;
            elem.id = child.attribute("id").value();
            if (elem.id.empty()) {
                elem.id = "elem_" + std::to_string(out_elements.size() + 1);
                child.append_attribute("id") = elem.id.c_str();
            }
            elem.layer_name = current_layer;
            elem.group_id = current_group_id;
            elem.group_label = current_group_label;
            elem.xml_node = child;
            parent_xform.to_array(elem.parent_xform);
            local_xform.to_array(elem.local_xform);
            elem.has_fill = st.has_fill;
            elem.has_stroke = st.has_stroke;
            elem.fill_even_odd = st.fill_even_odd;
            elem.fill_color = st.fill_color;
            elem.stroke_color = st.stroke_color;
            elem.stroke_width_mm = st.stroke_width_user * combined_xform.approx_scale();
            elem.stroke_dashed = st.stroke_dashed;
            elem.subpaths = std::move(subpaths);

            parse_inkstitch_params(child, elem.params);

            if (elem.params.satin_column) {
                elem.kind = ElementKind::SatinColumn;
            } else if (elem.has_fill) {
                elem.kind = ElementKind::Fill;
            } else if (elem.has_stroke) {
                elem.kind = ElementKind::RunningStitch;
            } else {
                continue;
            }

            out_elements.push_back(std::move(elem));
        }
    }
}

} // namespace

SvgLoadResult SvgDocument::load_from_memory(const char* xml_data, size_t size) {
    if (!xml_data || size == 0) {
        return {false, "Empty SVG input."};
    }

    pugi::xml_parse_result pr = dom_.load_buffer(xml_data, size, pugi::parse_default | pugi::parse_declaration);
    if (!pr) {
        return {false, std::string("XML parse error: ") + pr.description()};
    }

    pugi::xml_node svg = dom_.child("svg");
    if (!svg) {
        return {false, "No root <svg> element found."};
    }

    if (auto docname = svg.attribute("sodipodi:docname")) {
        name = docname.value();
    } else {
        name = "SVG Design";
    }

    width_mm = parse_length_mm(svg.attribute("width").value(), 100.0f);
    height_mm = parse_length_mm(svg.attribute("height").value(), 100.0f);

    // Compute exact user-unit-to-mm matrix from viewBox + physical width/height
    Mat2D root_xform;
    if (auto vb_attr = svg.attribute("viewBox")) {
        auto vb = parse_number_list(vb_attr.value());
        if (vb.size() == 4 && vb[2] > 1e-6f && vb[3] > 1e-6f) {
            float sx = width_mm / vb[2];
            float sy = height_mm / vb[3];
            root_xform.a = sx;
            root_xform.d = sy;
            root_xform.e = -vb[0] * sx;
            root_xform.f = -vb[1] * sy;
        }
    } else {
        root_xform.a = kPxToMm;
        root_xform.d = kPxToMm;
    }
    root_xform.to_array(root_xform_);

    rebuild_elements_from_dom();

    if (elements.empty()) {
        return {false, "SVG loaded but no stitchable vector elements were found."};
    }
    return {true, ""};
}

void SvgDocument::rebuild_elements_from_dom() {
    pugi::xml_node svg = dom_.child("svg");
    elements.clear();
    if (!svg) return;
    Mat2D root_xform = Mat2D::from_array(root_xform_);
    StyleState root_style;
    apply_node_style(root_style, svg);
    std::unordered_map<std::string, CommandSymbolUse> cmd_uses;
    std::vector<CommandConnector> connectors;
    walk_svg_node(svg, root_xform, root_style, "", "", "", elements, cmd_uses, connectors);

    // Resolve Ink/Stitch attached commands (<use href="#inkstitch_*"> + inkscape:connection-start/end)
    if (!cmd_uses.empty() && !connectors.empty()) {
        std::unordered_map<std::string, size_t> elem_by_id;
        elem_by_id.reserve(elements.size());
        for (size_t i = 0; i < elements.size(); ++i) {
            elem_by_id[elements[i].id] = i;
        }

        for (const auto& conn : connectors) {
            const CommandSymbolUse* cmd = nullptr;
            std::string target_id;

            auto it_s = cmd_uses.find(conn.start_id);
            auto it_e = cmd_uses.find(conn.end_id);
            if (it_s != cmd_uses.end()) {
                cmd = &it_s->second;
                target_id = conn.end_id;
            } else if (it_e != cmd_uses.end()) {
                cmd = &it_e->second;
                target_id = conn.start_id;
            }
            if (!cmd || target_id.empty()) continue;

            auto apply_cmd = [&](EmbroideryElement& el) {
                if (cmd->command == "fill_start") {
                    el.has_fill_start = true;
                    el.fill_start_mm = cmd->pos_mm;
                } else if (cmd->command == "fill_end") {
                    el.has_fill_end = true;
                    el.fill_end_mm = cmd->pos_mm;
                } else if (cmd->command == "trim") {
                    el.params.trim_after = true;
                } else if (cmd->command == "stop") {
                    el.params.stop_after = true;
                } else if (cmd->command == "ignore_object") {
                    el.ignored_by_command = true;
                }
            };

            auto it_el = elem_by_id.find(target_id);
            if (it_el != elem_by_id.end()) {
                apply_cmd(elements[it_el->second]);
            } else {
                // Command may also be connected to a <g> group ID; apply to matching group members
                for (auto& el : elements) {
                    if (el.group_id == target_id) {
                        apply_cmd(el);
                    }
                }
            }
        }

        elements.erase(
            std::remove_if(elements.begin(), elements.end(),
                           [](const EmbroideryElement& el) { return el.ignored_by_command; }),
            elements.end());
    }
}

void SvgDocument::init_blank(float w_mm, float h_mm, const std::string& doc_name) {
    char buf[512];
    std::snprintf(buf, sizeof(buf),
        "<?xml version=\"1.0\" encoding=\"UTF-8\"?>\n"
        "<svg xmlns=\"http://www.w3.org/2000/svg\" "
        "xmlns:inkscape=\"http://www.inkscape.org/namespaces/inkscape\" "
        "xmlns:inkstitch=\"http://inkstitch.org/namespace\" "
        "width=\"%.3gmm\" height=\"%.3gmm\" viewBox=\"0 0 %.3g %.3g\">\n"
        "  <g id=\"layer1\" inkscape:groupmode=\"layer\" inkscape:label=\"Layer 1\"/>\n"
        "</svg>\n",
        w_mm, h_mm, w_mm, h_mm);
    dom_.load_string(buf, pugi::parse_default | pugi::parse_declaration);
    name = doc_name;
    width_mm = w_mm;
    height_mm = h_mm;
    Mat2D id{};
    id.to_array(root_xform_);
    elements.clear();
}

void SvgDocument::init_demo_design() {
    init_blank(100.0f, 100.0f, "Eatstitch Star Badge");

    EmbroideryParams badge_p;
    badge_p.angle_deg = 45.0f;
    badge_p.row_spacing_mm = 0.28f;
    badge_p.fill_underlay = true;
    std::string out_id;
    add_path_mm("badge_circle",
                geom::generate_shape_svg_path_mm("circle", 50.0f, 50.0f, 72.0f, 72.0f),
                ElementKind::Fill, ColorRGB{26, 42, 118}, badge_p, out_id);

    EmbroideryParams star_p;
    star_p.angle_deg = -15.0f;
    star_p.row_spacing_mm = 0.25f;
    star_p.fill_underlay = true;
    add_path_mm("star_fill",
                geom::generate_shape_svg_path_mm("star", 50.0f, 50.0f, 56.0f, 56.0f, 5),
                ElementKind::Fill, ColorRGB{236, 186, 48}, star_p, out_id);

    EmbroideryParams ring_p;
    ring_p.running_stitch_length_mm = 2.5f;
    ring_p.bean_stitch_repeats = 1;
    add_path_mm("badge_ring",
                geom::generate_shape_svg_path_mm("circle", 50.0f, 50.0f, 78.0f, 78.0f),
                ElementKind::RunningStitch, ColorRGB{245, 245, 245}, ring_p, out_id);
}

bool SvgDocument::add_path_mm(const std::string& desired_id,
                              const std::string& svg_d_mm,
                              ElementKind kind,
                              ColorRGB color,
                              const EmbroideryParams& params,
                              std::string& out_id) {
    if (svg_d_mm.empty()) return false;
    pugi::xml_node svg = dom_.child("svg");
    if (!svg) {
        init_blank(100.0f, 100.0f);
        svg = dom_.child("svg");
    }
    if (!svg.attribute("xmlns:inkstitch")) {
        svg.append_attribute("xmlns:inkstitch") = "http://inkstitch.org/namespace";
    }

    // Generate unique ID
    std::string id = desired_id;
    auto id_exists = [&](const std::string& cand) {
        for (const auto& el : elements) {
            if (el.id == cand) return true;
        }
        return false;
    };
    if (id.empty() || id_exists(id)) {
        int n = static_cast<int>(elements.size()) + 1;
        std::string base = id.empty() ? "path" : id;
        do {
            id = base + "_" + std::to_string(n++);
        } while (id_exists(id));
    }

    pugi::xml_node node = svg.append_child("path");
    node.append_attribute("id") = id.c_str();
    node.append_attribute("d") = svg_d_mm.c_str();

    // Map mm path coordinates into the SVG root's user coordinate system
    Mat2D inv_root = Mat2D::from_array(root_xform_).inverse();
    if (!inv_root.is_identity()) {
        node.append_attribute("transform") = inv_root.to_svg_matrix().c_str();
    }

    char hex[16];
    std::snprintf(hex, sizeof(hex), "#%02x%02x%02x", color.r, color.g, color.b);
    if (kind == ElementKind::Fill) {
        std::string style = std::string("fill:") + hex + ";stroke:none";
        node.append_attribute("style") = style.c_str();
    } else {
        std::string style = std::string("fill:none;stroke:") + hex + ";stroke-width:0.4";
        node.append_attribute("style") = style.c_str();
        if (kind == ElementKind::SatinColumn) {
            node.append_attribute("inkstitch:satin_column") = "true";
        }
    }

    rebuild_elements_from_dom();
    for (auto& el : elements) {
        if (el.id == id) {
            el.kind = kind;
            el.params = params;
            el.params.satin_column = (kind == ElementKind::SatinColumn);
            sync_params_to_dom();
            out_id = id;
            return true;
        }
    }
    // Path had no valid stitchable geometry; remove the node
    svg.remove_child(node);
    rebuild_elements_from_dom();
    return false;
}

pugi::xml_node SvgDocument::append_mm_group(const std::string& desired_id, const std::string& label) {
    pugi::xml_node svg = dom_.child("svg");
    if (!svg) {
        init_blank(100.0f, 100.0f);
        svg = dom_.child("svg");
    }
    if (!svg.attribute("xmlns:inkstitch")) {
        svg.append_attribute("xmlns:inkstitch") = "http://inkstitch.org/namespace";
    }
    if (!svg.attribute("xmlns:inkscape")) {
        svg.append_attribute("xmlns:inkscape") = "http://www.inkscape.org/namespaces/inkscape";
    }

    pugi::xml_node g = svg.append_child("g");
    if (!desired_id.empty()) g.append_attribute("id") = desired_id.c_str();
    if (!label.empty()) g.append_attribute("inkscape:label") = label.c_str();

    Mat2D inv_root = Mat2D::from_array(root_xform_).inverse();
    if (!inv_root.is_identity()) {
        g.append_attribute("transform") = inv_root.to_svg_matrix().c_str();
    }
    return g;
}

bool SvgDocument::replace_element_path_mm(const std::string& id, const std::string& svg_d_mm) {
    if (id.empty() || svg_d_mm.empty()) return false;
    sync_params_to_dom();

    for (const auto& el : elements) {
        if (el.id != id || !el.xml_node) continue;
        pugi::xml_node old_node = el.xml_node;
        pugi::xml_node parent = old_node.parent();
        if (!parent) return false;

        // Insert a new <path> right after old_node, copying all non-geometry attributes (id, style, inkstitch:*, etc.)
        pugi::xml_node new_node = parent.insert_child_after("path", old_node);
        for (pugi::xml_attribute attr : old_node.attributes()) {
            std::string aname = attr.name();
            if (aname == "d" || aname == "points" || aname == "x" || aname == "y" ||
                aname == "width" || aname == "height" || aname == "rx" || aname == "ry" ||
                aname == "cx" || aname == "cy" || aname == "r" ||
                aname == "x1" || aname == "y1" || aname == "x2" || aname == "y2" ||
                aname == "transform" || aname == "sodipodi:type" ||
                aname.rfind("sodipodi:", 0) == 0) {
                continue;
            }
            new_node.append_attribute(attr.name()) = attr.value();
        }
        new_node.append_attribute("d") = svg_d_mm.c_str();

        // Map mm coordinates into parent's local coordinate system so geometry lands at exact mm coords
        Mat2D inv_parent = Mat2D::from_array(el.parent_xform).inverse();
        if (!inv_parent.is_identity()) {
            new_node.append_attribute("transform") = inv_parent.to_svg_matrix().c_str();
        }

        parent.remove_child(old_node);
        rebuild_elements_from_dom();
        for (const auto& check : elements) {
            if (check.id == id) return true;
        }
        return false;
    }
    return false;
}

size_t SvgDocument::delete_elements_by_ids(const std::vector<std::string>& ids) {
    if (ids.empty()) return 0;
    size_t deleted = 0;
    for (const auto& el : elements) {
        if (!el.xml_node) continue;
        if (std::find(ids.begin(), ids.end(), el.id) != ids.end()) {
            pugi::xml_node parent = el.xml_node.parent();
            if (parent) {
                parent.remove_child(el.xml_node);
                ++deleted;
            }
        }
    }
    if (deleted > 0) {
        rebuild_elements_from_dom();
    }
    return deleted;
}

size_t SvgDocument::transform_elements_mm(const std::vector<std::string>& ids,
                                          float dx_mm,
                                          float dy_mm,
                                          float scale_x,
                                          float scale_y,
                                          float rotate_deg) {
    if (ids.empty()) return 0;

    // Compute combined bounding box center in mm across all target elements
    float min_x = 0.0f, min_y = 0.0f, max_x = 0.0f, max_y = 0.0f;
    bool has_bounds = false;
    std::vector<size_t> targets;
    for (size_t i = 0; i < elements.size(); ++i) {
        if (std::find(ids.begin(), ids.end(), elements[i].id) == ids.end()) continue;
        targets.push_back(i);
        for (const auto& sp : elements[i].subpaths) {
            for (const auto& pt : sp.points) {
                if (!has_bounds) {
                    min_x = max_x = pt.x;
                    min_y = max_y = pt.y;
                    has_bounds = true;
                } else {
                    min_x = std::min(min_x, pt.x);
                    max_x = std::max(max_x, pt.x);
                    min_y = std::min(min_y, pt.y);
                    max_y = std::max(max_y, pt.y);
                }
            }
        }
    }
    if (targets.empty() || !has_bounds) return 0;

    float cx = 0.5f * (min_x + max_x);
    float cy = 0.5f * (min_y + max_y);

    // M_delta_mm = T(cx + dx, cy + dy) * R(rotate_deg) * S(scale_x, scale_y) * T(-cx, -cy)
    float rad = rotate_deg * (kPi / 180.0f);
    float cs = std::cos(rad);
    float sn = std::sin(rad);

    Mat2D t_neg; t_neg.e = -cx; t_neg.f = -cy;
    Mat2D s_mat; s_mat.a = scale_x; s_mat.d = scale_y;
    Mat2D r_mat; r_mat.a = cs; r_mat.b = sn; r_mat.c = -sn; r_mat.d = cs;
    Mat2D t_pos; t_pos.e = cx + dx_mm; t_pos.f = cy + dy_mm;

    Mat2D m_delta = Mat2D::multiply(t_pos, Mat2D::multiply(r_mat, Mat2D::multiply(s_mat, t_neg)));

    size_t changed = 0;
    for (size_t idx : targets) {
        auto& el = elements[idx];
        if (!el.xml_node) continue;
        Mat2D m_parent = Mat2D::from_array(el.parent_xform);
        Mat2D m_local = Mat2D::from_array(el.local_xform);
        Mat2D m_new_local = Mat2D::multiply(
            m_parent.inverse(),
            Mat2D::multiply(m_delta, Mat2D::multiply(m_parent, m_local)));

        auto attr = el.xml_node.attribute("transform");
        if (!attr) attr = el.xml_node.append_attribute("transform");
        attr.set_value(m_new_local.to_svg_matrix().c_str());
        ++changed;
    }

    if (changed > 0) {
        rebuild_elements_from_dom();
    }
    return changed;
}

SvgLoadResult SvgDocument::load_from_file(const std::string& path) {
    std::ifstream in(path, std::ios::binary | std::ios::ate);
    if (!in) return {false, "Failed to open SVG file: " + path};
    std::streamsize sz = in.tellg();
    if (sz <= 0) return {false, "SVG file is empty: " + path};
    in.seekg(0, std::ios::beg);
    std::string buf(static_cast<size_t>(sz), '\0');
    if (!in.read(buf.data(), sz)) {
        return {false, "Failed to read SVG file: " + path};
    }
    return load_from_memory(buf.data(), buf.size());
}

void SvgDocument::sync_params_to_dom() {
    pugi::xml_node svg = dom_.child("svg");
    if (svg && !svg.attribute("xmlns:inkstitch")) {
        svg.append_attribute("xmlns:inkstitch") = "http://inkstitch.org/namespace";
    }

    auto set_f = [](pugi::xml_node n, const char* attr_name, float val) {
        char buf[32];
        std::snprintf(buf, sizeof(buf), "%.3g", val);
        auto a = n.attribute(attr_name);
        if (!a) a = n.append_attribute(attr_name);
        a.set_value(buf);
    };
    auto set_i = [](pugi::xml_node n, const char* attr_name, int val) {
        auto a = n.attribute(attr_name);
        if (!a) a = n.append_attribute(attr_name);
        a.set_value(val);
    };
    auto set_b = [](pugi::xml_node n, const char* attr_name, bool val) {
        auto a = n.attribute(attr_name);
        if (!a) a = n.append_attribute(attr_name);
        a.set_value(val ? "true" : "false");
    };
    auto to_hex = [](ColorRGB c) {
        char buf[16];
        std::snprintf(buf, sizeof(buf), "#%02x%02x%02x", c.r, c.g, c.b);
        return std::string(buf);
    };
    auto set_style_prop = [](pugi::xml_node n, const std::string& prop, const std::string& val) {
        std::string style_str = n.attribute("style").value();
        std::vector<std::pair<std::string, std::string>> entries;
        bool updated = false;
        size_t pos = 0;
        while (pos < style_str.size()) {
            size_t semi = style_str.find(';', pos);
            if (semi == std::string::npos) semi = style_str.size();
            std::string item = trim(style_str.substr(pos, semi - pos));
            pos = semi + 1;
            if (item.empty()) continue;
            size_t colon = item.find(':');
            if (colon == std::string::npos) continue;
            std::string k = to_lower(trim(item.substr(0, colon)));
            std::string v = trim(item.substr(colon + 1));
            if (k == prop) {
                v = val;
                updated = true;
            }
            entries.emplace_back(std::move(k), std::move(v));
        }
        if (!updated) {
            entries.emplace_back(prop, val);
        }
        std::ostringstream oss;
        for (size_t i = 0; i < entries.size(); ++i) {
            if (i > 0) oss << ';';
            oss << entries[i].first << ':' << entries[i].second;
        }
        auto a = n.attribute("style");
        if (!a) a = n.append_attribute("style");
        a.set_value(oss.str().c_str());
    };

    for (const auto& el : elements) {
        if (!el.xml_node) continue;
        if (el.kind == ElementKind::Fill) {
            set_f(el.xml_node, "inkstitch:angle", el.params.angle_deg);
            set_f(el.xml_node, "inkstitch:row_spacing_mm", el.params.row_spacing_mm);
            set_f(el.xml_node, "inkstitch:max_stitch_length_mm", el.params.max_stitch_length_mm);
            set_i(el.xml_node, "inkstitch:stagger", el.params.stagger);
            if (el.params.expand_mm != 0.0f || el.xml_node.attribute("inkstitch:expand_mm")) {
                set_f(el.xml_node, "inkstitch:expand_mm", el.params.expand_mm);
            }
            set_b(el.xml_node, "inkstitch:fill_underlay", el.params.fill_underlay);
            set_f(el.xml_node, "inkstitch:fill_underlay_row_spacing_mm", el.params.fill_underlay_row_spacing_mm);
            set_f(el.xml_node, "inkstitch:fill_underlay_inset_mm", el.params.fill_underlay_inset_mm);
            if (el.xml_node.attribute("inkstitch:satin_column")) {
                set_b(el.xml_node, "inkstitch:satin_column", false);
            }
            if (el.has_fill) {
                set_style_prop(el.xml_node, "fill", to_hex(el.fill_color));
            }
        } else if (el.kind == ElementKind::SatinColumn) {
            set_b(el.xml_node, "inkstitch:satin_column", true);
            set_f(el.xml_node, "inkstitch:zigzag_spacing_mm", el.params.zigzag_spacing_mm);
            set_f(el.xml_node, "inkstitch:pull_compensation_mm", el.params.pull_compensation_mm);
            if (el.params.center_walk_underlay) set_b(el.xml_node, "inkstitch:center_walk_underlay", true);
            if (el.params.contour_underlay) set_b(el.xml_node, "inkstitch:contour_underlay", true);
            if (el.params.zigzag_underlay) set_b(el.xml_node, "inkstitch:zigzag_underlay", true);
            set_style_prop(el.xml_node, "stroke", to_hex(el.has_stroke ? el.stroke_color : el.fill_color));
        } else if (el.kind == ElementKind::RunningStitch) {
            set_f(el.xml_node, "inkstitch:running_stitch_length_mm", el.params.running_stitch_length_mm);
            if (el.params.bean_stitch_repeats > 0 || el.xml_node.attribute("inkstitch:bean_stitch_repeats")) {
                set_i(el.xml_node, "inkstitch:bean_stitch_repeats", el.params.bean_stitch_repeats);
            }
            if (el.xml_node.attribute("inkstitch:satin_column")) {
                set_b(el.xml_node, "inkstitch:satin_column", false);
            }
            set_style_prop(el.xml_node, "stroke", to_hex(el.has_stroke ? el.stroke_color : el.fill_color));
        }
        if (el.params.ties != 0 || el.xml_node.attribute("inkstitch:ties")) {
            set_i(el.xml_node, "inkstitch:ties", el.params.ties);
        }
        if (el.params.trim_after || el.xml_node.attribute("inkstitch:trim_after")) {
            set_b(el.xml_node, "inkstitch:trim_after", el.params.trim_after);
        }
        if (el.params.stop_after || el.xml_node.attribute("inkstitch:stop_after")) {
            set_b(el.xml_node, "inkstitch:stop_after", el.params.stop_after);
        }
    }
}

std::string SvgDocument::save_to_string() const {
    std::ostringstream oss;
    dom_.save(oss, "  ");
    return oss.str();
}

bool SvgDocument::save_to_file(const std::string& path) const {
    return dom_.save_file(path.c_str(), "  ");
}

} // namespace eatstitch
