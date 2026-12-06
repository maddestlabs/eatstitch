#include "eatstitch/api/embroidery_api.hpp"
#include "eatstitch/geom/inkstitch_font.hpp"
#include "eatstitch/geom/stroke_font.hpp"
#include "eatstitch/io/brother_palette.hpp"

#include <clipper2/clipper.h>

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <limits>
#include <unordered_map>
#include <unordered_set>

namespace eatstitch {

namespace {

std::string to_lower_copy(std::string s) {
    for (char& c : s) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    return s;
}

std::string color_to_hex(ColorRGB c) {
    char buf[16];
    std::snprintf(buf, sizeof(buf), "#%02x%02x%02x", c.r, c.g, c.b);
    return std::string(buf);
}

const char* element_kind_name(ElementKind k) {
    switch (k) {
        case ElementKind::Fill: return "fill";
        case ElementKind::RunningStitch: return "running";
        case ElementKind::SatinColumn: return "satin";
    }
    return "fill";
}

ColorRGB element_primary_color(const EmbroideryElement& el) {
    if (el.kind == ElementKind::Fill) {
        return el.has_fill ? el.fill_color : el.stroke_color;
    }
    return el.has_stroke ? el.stroke_color : el.fill_color;
}

StitchBounds compute_element_bounds(const EmbroideryElement& el) {
    StitchBounds b;
    for (const auto& sp : el.subpaths) {
        for (const auto& pt : sp.points) {
            if (!b.valid) {
                b.min_x = b.max_x = pt.x;
                b.min_y = b.max_y = pt.y;
                b.valid = true;
            } else {
                b.min_x = std::min(b.min_x, pt.x);
                b.max_x = std::max(b.max_x, pt.x);
                b.min_y = std::min(b.min_y, pt.y);
                b.max_y = std::max(b.max_y, pt.y);
            }
        }
    }
    return b;
}

bool parse_hex_color(const std::string& raw, ColorRGB& out) {
    std::string s = to_lower_copy(raw);
    size_t start = 0;
    while (start < s.size() && std::isspace(static_cast<unsigned char>(s[start]))) ++start;
    size_t end = s.size();
    while (end > start && std::isspace(static_cast<unsigned char>(s[end - 1]))) --end;
    s = s.substr(start, end - start);

    if (s.empty() || s[0] != '#') return false;
    if (s.size() == 4) {
        auto hex_nibble = [](char ch) -> int {
            if (ch >= '0' && ch <= '9') return ch - '0';
            if (ch >= 'a' && ch <= 'f') return ch - 'a' + 10;
            return -1;
        };
        int r = hex_nibble(s[1]);
        int g = hex_nibble(s[2]);
        int b = hex_nibble(s[3]);
        if (r < 0 || g < 0 || b < 0) return false;
        out = {static_cast<uint8_t>(r * 17), static_cast<uint8_t>(g * 17), static_cast<uint8_t>(b * 17)};
        return true;
    }
    if (s.size() == 7) {
        unsigned int hex = 0;
        if (std::sscanf(s.c_str() + 1, "%x", &hex) == 1) {
            out = {
                static_cast<uint8_t>((hex >> 16) & 0xFF),
                static_cast<uint8_t>((hex >> 8) & 0xFF),
                static_cast<uint8_t>(hex & 0xFF)
            };
            return true;
        }
    }
    return false;
}

json::Value make_error(const std::string& msg) {
    json::Value res = json::Value::object();
    res["ok"] = false;
    res["error"] = msg;
    return res;
}

json::Value schema_prop(const char* type, const char* desc) {
    json::Value p = json::Value::object();
    p["type"] = type;
    p["description"] = desc;
    return p;
}

json::Value schema_array_of_strings(const char* desc) {
    json::Value p = json::Value::object();
    p["type"] = "ARRAY";
    p["description"] = desc;
    json::Value items = json::Value::object();
    items["type"] = "STRING";
    p["items"] = std::move(items);
    return p;
}

json::Value make_tool_decl(const char* name, const char* desc, json::Value props, const std::vector<const char*>& required = {}) {
    json::Value decl = json::Value::object();
    decl["name"] = name;
    decl["description"] = desc;
    json::Value params = json::Value::object();
    params["type"] = "OBJECT";
    params["properties"] = std::move(props);
    if (!required.empty()) {
        json::Value req = json::Value::array();
        for (const char* r : required) req.push_back(r);
        params["required"] = std::move(req);
    }
    decl["parameters"] = std::move(params);
    return decl;
}

constexpr double kApiClipperScale = 1000.0; // 0.001 mm integer precision

Clipper2Lib::Paths64 element_to_clipper64(const EmbroideryElement& el) {
    Clipper2Lib::Paths64 paths;
    for (const auto& sp : el.subpaths) {
        if (sp.points.size() < 2) continue;
        Clipper2Lib::Path64 p;
        p.reserve(sp.points.size());
        for (const auto& pt : sp.points) {
            p.emplace_back(static_cast<int64_t>(std::llround(pt.x * kApiClipperScale)),
                           static_cast<int64_t>(std::llround(pt.y * kApiClipperScale)));
        }
        if (p.size() >= 3) paths.push_back(std::move(p));
    }
    return paths;
}

std::string clipper64_to_svg_d(const Clipper2Lib::Paths64& paths, bool close_paths = true) {
    std::string d;
    char buf[64];
    for (const auto& path : paths) {
        if (path.size() < 2) continue;
        for (size_t i = 0; i < path.size(); ++i) {
            double x = static_cast<double>(path[i].x) / kApiClipperScale;
            double y = static_cast<double>(path[i].y) / kApiClipperScale;
            std::snprintf(buf, sizeof(buf), "%s%.2f %.2f", (i == 0 ? (d.empty() ? "M " : " M ") : " L "), x, y);
            d += buf;
        }
        if (close_paths) {
            d += " Z";
        } else {
            double x0 = static_cast<double>(path[0].x) / kApiClipperScale;
            double y0 = static_cast<double>(path[0].y) / kApiClipperScale;
            std::snprintf(buf, sizeof(buf), " L %.2f %.2f", x0, y0);
            d += buf;
        }
    }
    return d;
}

bool resolve_color_string(const std::string& color_str, ColorRGB& out) {
    if (color_str.empty()) return false;
    if (parse_hex_color(color_str, out)) return true;
    BrotherThreadEntry brother{};
    if (find_brother_thread(color_str, brother)) {
        out = brother.rgb;
        return true;
    }
    return false;
}

int parse_hoop_preset_arg(const json::Value& preset) {
    if (preset.is_number()) {
        return std::clamp(preset.as_int(0), 0, kBrotherHoopCount - 1);
    }
    if (preset.is_string()) {
        std::string q = to_lower_copy(preset.as_string());
        if (q.find("4x4") != std::string::npos || q.find("100") != std::string::npos) return 0;
        if (q.find("5x7") != std::string::npos || q.find("130") != std::string::npos || q.find("180") != std::string::npos) return 1;
        if (q.find("6x10") != std::string::npos || q.find("160") != std::string::npos || q.find("260") != std::string::npos) return 2;
        if (q.find("8x12") != std::string::npos || q.find("200") != std::string::npos || q.find("300") != std::string::npos) return 3;
    }
    return -1;
}

} // namespace

UndoSnapshot EmbroideryAPI::capture_snapshot() const {
    UndoSnapshot snap;
    if (hooks_.hoop_index) snap.hoop_index = *hooks_.hoop_index;
    if (hooks_.svg_doc && hooks_.has_svg && *hooks_.has_svg) {
        hooks_.svg_doc->sync_params_to_dom();
        snap.svg_xml = hooks_.svg_doc->save_to_string();
    }
    return snap;
}

bool EmbroideryAPI::restore_snapshot(const UndoSnapshot& snap) {
    if (hooks_.hoop_index) {
        *hooks_.hoop_index = std::clamp(snap.hoop_index, 0, kBrotherHoopCount - 1);
    }
    if (!snap.svg_xml.empty() && hooks_.svg_doc && hooks_.has_svg) {
        SvgDocument reloaded;
        auto res = reloaded.load_from_memory(snap.svg_xml.data(), snap.svg_xml.size());
        if (!res.ok) return false;
        *hooks_.svg_doc = std::move(reloaded);
        *hooks_.has_svg = true;
    }
    restitch_and_notify(false);
    return true;
}

void EmbroideryAPI::begin_transaction() {
    if (in_transaction_) return;
    in_transaction_ = true;
    transaction_mutated_ = false;
    pending_snapshot_ = capture_snapshot();
}

void EmbroideryAPI::commit_transaction() {
    if (!in_transaction_) return;
    if (transaction_mutated_) {
        undo_stack_.push_back(std::move(pending_snapshot_));
        if (undo_stack_.size() > kMaxUndoDepth) {
            undo_stack_.erase(undo_stack_.begin());
        }
        redo_stack_.clear();
    }
    in_transaction_ = false;
    transaction_mutated_ = false;
}

void EmbroideryAPI::rollback_transaction() {
    if (!in_transaction_) return;
    bool had_mutation = transaction_mutated_;
    in_transaction_ = false;
    transaction_mutated_ = false;
    if (had_mutation) {
        restore_snapshot(pending_snapshot_);
    }
}

void EmbroideryAPI::record_mutation_before_edit() {
    if (in_transaction_) {
        transaction_mutated_ = true;
        return;
    }
    undo_stack_.push_back(capture_snapshot());
    if (undo_stack_.size() > kMaxUndoDepth) {
        undo_stack_.erase(undo_stack_.begin());
    }
    redo_stack_.clear();
}

void EmbroideryAPI::clear_history() {
    undo_stack_.clear();
    redo_stack_.clear();
    in_transaction_ = false;
    transaction_mutated_ = false;
}

bool EmbroideryAPI::undo() {
    if (undo_stack_.empty()) return false;
    UndoSnapshot current = capture_snapshot();
    UndoSnapshot prev = std::move(undo_stack_.back());
    undo_stack_.pop_back();
    if (!restore_snapshot(prev)) {
        undo_stack_.push_back(std::move(prev));
        return false;
    }
    redo_stack_.push_back(std::move(current));
    return true;
}

bool EmbroideryAPI::redo() {
    if (redo_stack_.empty()) return false;
    UndoSnapshot current = capture_snapshot();
    UndoSnapshot next = std::move(redo_stack_.back());
    redo_stack_.pop_back();
    if (!restore_snapshot(next)) {
        redo_stack_.push_back(std::move(next));
        return false;
    }
    undo_stack_.push_back(std::move(current));
    return true;
}

bool EmbroideryAPI::rollback_to_depth(int target_depth) {
    if (target_depth < 0) target_depth = 0;
    if (static_cast<int>(undo_stack_.size()) <= target_depth) return false;
    bool any = false;
    while (static_cast<int>(undo_stack_.size()) > target_depth) {
        if (!undo()) break;
        any = true;
    }
    return any;
}

void EmbroideryAPI::restitch_and_notify(bool recenter_camera) {
    if (hooks_.svg_doc && hooks_.has_svg && *hooks_.has_svg && hooks_.plan) {
        // When API edits element params directly, disable global override toggle so per-element edits show cleanly.
        if (hooks_.overrides) hooks_.overrides->enabled = false;
        hooks_.svg_doc->sync_params_to_dom();
        *hooks_.plan = generate_stitch_plan(*hooks_.svg_doc, hooks_.overrides ? *hooks_.overrides : StitchEngineOverrides{});
    }
    if (hooks_.plan && hooks_.bounds) {
        *hooks_.bounds = hooks_.plan->compute_bounds();
    }
    if (hooks_.plan && hooks_.hoop_index && hooks_.out_of_hoop) {
        const auto& h = kBrotherHoops[std::clamp(*hooks_.hoop_index, 0, kBrotherHoopCount - 1)];
        *hooks_.out_of_hoop = !hooks_.plan->fits_in_hoop(h.width_mm, h.height_mm);
    }
    if (hooks_.on_updated) {
        hooks_.on_updated(recenter_camera);
    }
}

std::vector<size_t> EmbroideryAPI::resolve_element_indices(const json::Value& ids_val) const {
    std::vector<size_t> out;
    if (!hooks_.svg_doc || !hooks_.has_svg || !*hooks_.has_svg) return out;
    const auto& els = hooks_.svg_doc->elements;

    if (ids_val.is_null() || (ids_val.is_array() && ids_val.size() == 0)) {
        out.reserve(els.size());
        for (size_t i = 0; i < els.size(); ++i) out.push_back(i);
        return out;
    }
    if (ids_val.is_string()) {
        std::string s = ids_val.as_string();
        if (s == "*" || s == "all") {
            for (size_t i = 0; i < els.size(); ++i) out.push_back(i);
            return out;
        }
        for (size_t i = 0; i < els.size(); ++i) {
            if (els[i].id == s || (!els[i].group_id.empty() && els[i].group_id == s)) out.push_back(i);
        }
        return out;
    }
    if (ids_val.is_array()) {
        std::unordered_set<std::string> wanted;
        bool all = false;
        for (const auto& item : ids_val.as_array()) {
            std::string s = item.as_string();
            if (s == "*" || s == "all") {
                all = true;
                break;
            }
            wanted.insert(std::move(s));
        }
        for (size_t i = 0; i < els.size(); ++i) {
            if (all || wanted.count(els[i].id) ||
                (!els[i].group_id.empty() && wanted.count(els[i].group_id))) {
                out.push_back(i);
            }
        }
    }
    return out;
}

json::Value EmbroideryAPI::build_compact_stats() const {
    json::Value s = json::Value::object();
    const int h_idx = hooks_.hoop_index ? std::clamp(*hooks_.hoop_index, 0, kBrotherHoopCount - 1) : 0;
    const auto& hoop = kBrotherHoops[h_idx];

    s["stitch_count"] = hooks_.plan ? hooks_.plan->total_stitch_count() : size_t{0};
    s["jump_count"] = hooks_.plan ? hooks_.plan->total_jump_count() : size_t{0};
    s["color_blocks"] = hooks_.plan ? hooks_.plan->blocks.size() : size_t{0};
    s["width_mm"] = hooks_.bounds ? hooks_.bounds->width() : 0.0f;
    s["height_mm"] = hooks_.bounds ? hooks_.bounds->height() : 0.0f;
    s["hoop_name"] = hoop.name;
    s["hoop_width_mm"] = hoop.width_mm;
    s["hoop_height_mm"] = hoop.height_mm;
    s["out_of_hoop"] = hooks_.out_of_hoop ? *hooks_.out_of_hoop : false;
    s["can_undo"] = can_undo();
    s["can_redo"] = can_redo();
    return s;
}

json::Value EmbroideryAPI::build_diagnostics_array() const {
    json::Value warnings = json::Value::array();

    const int h_idx = hooks_.hoop_index ? std::clamp(*hooks_.hoop_index, 0, kBrotherHoopCount - 1) : 0;
    const auto& hoop = kBrotherHoops[h_idx];

    if (hooks_.out_of_hoop && *hooks_.out_of_hoop && hooks_.bounds) {
        json::Value w = json::Value::object();
        w["code"] = "hoop_overflow";
        w["severity"] = "error";
        char buf[160];
        std::snprintf(buf, sizeof(buf),
                      "Design (%.1f x %.1f mm) exceeds %s (%.0f x %.0f mm).",
                      hooks_.bounds->width(), hooks_.bounds->height(),
                      hoop.name, hoop.width_mm, hoop.height_mm);
        w["message"] = buf;
        warnings.push_back(std::move(w));
    }

    if (hooks_.plan) {
        size_t jumps = hooks_.plan->total_jump_count();
        size_t stitches = hooks_.plan->total_stitch_count();
        if (jumps > 15) {
            json::Value w = json::Value::object();
            w["code"] = "high_jump_count";
            w["severity"] = "warning";
            w["message"] = "Design has " + std::to_string(jumps) + " jump stitches; consider reordering elements.";
            warnings.push_back(std::move(w));
        }
        if (stitches > 50000) {
            json::Value w = json::Value::object();
            w["code"] = "high_stitch_count";
            w["severity"] = "warning";
            w["message"] = "High stitch count (" + std::to_string(stitches) + "); check fill density (row_spacing_mm).";
            warnings.push_back(std::move(w));
        }
    }

    if (hooks_.svg_doc && hooks_.has_svg && *hooks_.has_svg) {
        for (const auto& el : hooks_.svg_doc->elements) {
            StitchBounds b = compute_element_bounds(el);
            if (el.kind == ElementKind::Fill) {
                if (el.params.row_spacing_mm < 0.18f) {
                    json::Value w = json::Value::object();
                    w["code"] = "excessive_fill_density";
                    w["severity"] = "warning";
                    w["element_id"] = el.id;
                    w["message"] = "Fill element '" + el.id + "' has very tight row spacing (< 0.18 mm), risking needle breaks.";
                    warnings.push_back(std::move(w));
                }
                if (!el.params.fill_underlay && b.valid && b.width() > 15.0f && b.height() > 15.0f) {
                    json::Value w = json::Value::object();
                    w["code"] = "missing_fill_underlay";
                    w["severity"] = "info";
                    w["element_id"] = el.id;
                    w["message"] = "Large fill element '" + el.id + "' has fill_underlay disabled; enabling it reduces puckering.";
                    warnings.push_back(std::move(w));
                }
            } else if (el.kind == ElementKind::SatinColumn) {
                if (el.params.zigzag_spacing_mm < 0.25f) {
                    json::Value w = json::Value::object();
                    w["code"] = "excessive_satin_density";
                    w["severity"] = "warning";
                    w["element_id"] = el.id;
                    w["message"] = "Satin '" + el.id + "' has very tight zigzag spacing (< 0.25 mm).";
                    warnings.push_back(std::move(w));
                }
            }
            if (b.valid && b.width() < 1.0f && b.height() < 1.0f) {
                json::Value w = json::Value::object();
                w["code"] = "tiny_element";
                w["severity"] = "info";
                w["element_id"] = el.id;
                w["message"] = "Element '" + el.id + "' is smaller than 1 mm and may not stitch cleanly.";
                warnings.push_back(std::move(w));
            }
        }
    }

    return warnings;
}

json::Value EmbroideryAPI::tool_get_document_summary() {
    json::Value res = json::Value::object();
    res["ok"] = true;
    res["name"] = hooks_.plan ? hooks_.plan->name : "Untitled";
    res["has_svg"] = (hooks_.has_svg && *hooks_.has_svg);
    res["stats"] = build_compact_stats();

    json::Value els = json::Value::array();
    if (hooks_.svg_doc && hooks_.has_svg && *hooks_.has_svg) {
        for (const auto& el : hooks_.svg_doc->elements) {
            json::Value item = json::Value::object();
            item["id"] = el.id;
            item["layer"] = el.layer_name;
            if (!el.group_id.empty()) {
                item["group_id"] = el.group_id;
                item["group_label"] = el.group_label;
            }
            item["kind"] = element_kind_name(el.kind);
            ColorRGB c = element_primary_color(el);
            item["color_hex"] = color_to_hex(c);
            uint8_t br = nearest_brother_palette_index(c);
            item["brother_thread"] = brother_palette_name(br);
            auto mp = nearest_thread_color(c, ThreadBrand::MadeiraPolyneon);
            auto mr = nearest_thread_color(c, ThreadBrand::MadeiraRayon);
            auto dmc = nearest_thread_color(c, ThreadBrand::DMC);
            item["madeira_polyneon"] = std::string(mp.catalog_code) + " " + mp.name;
            item["madeira_rayon"] = std::string(mr.catalog_code) + " " + mr.name;
            item["dmc_thread"] = std::string(dmc.catalog_code) + " " + dmc.name;
            StitchBounds b = compute_element_bounds(el);
            if (b.valid) {
                json::Value bobj = json::Value::object();
                bobj["x_mm"] = b.min_x;
                bobj["y_mm"] = b.min_y;
                bobj["width_mm"] = b.width();
                bobj["height_mm"] = b.height();
                item["bounds_mm"] = std::move(bobj);
            }
            els.push_back(std::move(item));
        }
    }
    res["elements"] = std::move(els);

    // Summarize logical groups (e.g. Ink/Stitch text phrases) so Gemini can address them in one call
    json::Value groups_arr = json::Value::array();
    if (hooks_.svg_doc && hooks_.has_svg && *hooks_.has_svg) {
        std::vector<std::string> group_order;
        struct GroupAgg {
            std::string label;
            int count = 0;
            ColorRGB color{};
            StitchBounds bounds;
        };
        std::unordered_map<std::string, GroupAgg> gmap;
        for (const auto& el : hooks_.svg_doc->elements) {
            if (el.group_id.empty()) continue;
            auto it = gmap.find(el.group_id);
            if (it == gmap.end()) {
                group_order.push_back(el.group_id);
                GroupAgg agg;
                agg.label = el.group_label.empty() ? el.group_id : el.group_label;
                agg.color = element_primary_color(el);
                it = gmap.emplace(el.group_id, std::move(agg)).first;
            }
            it->second.count++;
            StitchBounds b = compute_element_bounds(el);
            if (b.valid) {
                if (!it->second.bounds.valid) {
                    it->second.bounds = b;
                } else {
                    it->second.bounds.min_x = std::min(it->second.bounds.min_x, b.min_x);
                    it->second.bounds.max_x = std::max(it->second.bounds.max_x, b.max_x);
                    it->second.bounds.min_y = std::min(it->second.bounds.min_y, b.min_y);
                    it->second.bounds.max_y = std::max(it->second.bounds.max_y, b.max_y);
                }
            }
        }
        for (const auto& gid : group_order) {
            const auto& agg = gmap[gid];
            json::Value go = json::Value::object();
            go["group_id"] = gid;
            go["label"] = agg.label;
            go["member_count"] = agg.count;
            go["color_hex"] = color_to_hex(agg.color);
            if (agg.bounds.valid) {
                json::Value bobj = json::Value::object();
                bobj["x_mm"] = agg.bounds.min_x;
                bobj["y_mm"] = agg.bounds.min_y;
                bobj["width_mm"] = agg.bounds.width();
                bobj["height_mm"] = agg.bounds.height();
                go["bounds_mm"] = std::move(bobj);
            }
            groups_arr.push_back(std::move(go));
        }
    }
    res["groups"] = std::move(groups_arr);
    return res;
}

json::Value EmbroideryAPI::tool_get_element_details(const json::Value& args) {
    if (!hooks_.svg_doc || !hooks_.has_svg || !*hooks_.has_svg) {
        return make_error("No SVG document loaded. Load an Ink/Stitch .svg file to inspect element details.");
    }
    std::string id = args.get("id").as_string();
    if (id.empty()) return make_error("Missing required argument 'id'.");

    for (const auto& el : hooks_.svg_doc->elements) {
        if (el.id != id) continue;
        json::Value res = json::Value::object();
        res["ok"] = true;
        res["id"] = el.id;
        res["layer"] = el.layer_name;
        res["kind"] = element_kind_name(el.kind);
        res["has_fill"] = el.has_fill;
        res["has_stroke"] = el.has_stroke;
        res["fill_color"] = color_to_hex(el.fill_color);
        res["stroke_color"] = color_to_hex(el.stroke_color);
        res["stroke_width_mm"] = el.stroke_width_mm;
        res["subpath_count"] = el.subpaths.size();

        StitchBounds b = compute_element_bounds(el);
        if (b.valid) {
            json::Value bobj = json::Value::object();
            bobj["min_x_mm"] = b.min_x;
            bobj["min_y_mm"] = b.min_y;
            bobj["width_mm"] = b.width();
            bobj["height_mm"] = b.height();
            res["bounds_mm"] = std::move(bobj);
        }

        json::Value p = json::Value::object();
        p["angle_deg"] = el.params.angle_deg;
        p["row_spacing_mm"] = el.params.row_spacing_mm;
        p["max_stitch_length_mm"] = el.params.max_stitch_length_mm;
        p["stagger"] = el.params.stagger;
        p["expand_mm"] = el.params.expand_mm;
        p["fill_underlay"] = el.params.fill_underlay;
        p["fill_underlay_row_spacing_mm"] = el.params.fill_underlay_row_spacing_mm;
        p["fill_underlay_inset_mm"] = el.params.fill_underlay_inset_mm;
        p["running_stitch_length_mm"] = el.params.running_stitch_length_mm;
        p["bean_stitch_repeats"] = el.params.bean_stitch_repeats;
        p["zigzag_spacing_mm"] = el.params.zigzag_spacing_mm;
        p["pull_compensation_mm"] = el.params.pull_compensation_mm;
        p["ties"] = el.params.ties;
        p["trim_after"] = el.params.trim_after;
        res["params"] = std::move(p);
        return res;
    }
    return make_error("Element not found: " + id);
}

json::Value EmbroideryAPI::tool_diagnose_design() {
    json::Value res = json::Value::object();
    res["ok"] = true;
    json::Value warnings = build_diagnostics_array();
    res["healthy"] = (warnings.size() == 0);
    res["warnings"] = std::move(warnings);
    res["stats"] = build_compact_stats();
    return res;
}

json::Value EmbroideryAPI::tool_set_stitch_params(const json::Value& args) {
    if (!hooks_.svg_doc || !hooks_.has_svg || !*hooks_.has_svg) {
        return make_error("No SVG document loaded.");
    }
    auto indices = resolve_element_indices(args.get("ids"));
    if (indices.empty()) {
        return make_error("No matching elements found for the given 'ids'.");
    }

    const json::Value& params = args.contains("params") ? args.get("params") : args;
    if (!params.is_object()) {
        return make_error("Expected 'params' object.");
    }

    record_mutation_before_edit();

    for (size_t idx : indices) {
        auto& p = hooks_.svg_doc->elements[idx].params;
        if (params.contains("angle_deg")) p.angle_deg = params.get("angle_deg").as_float(p.angle_deg);
        if (params.contains("row_spacing_mm")) p.row_spacing_mm = std::clamp(params.get("row_spacing_mm").as_float(p.row_spacing_mm), 0.12f, 2.0f);
        if (params.contains("max_stitch_length_mm")) p.max_stitch_length_mm = std::clamp(params.get("max_stitch_length_mm").as_float(p.max_stitch_length_mm), 1.0f, 10.0f);
        if (params.contains("stagger")) p.stagger = std::clamp(params.get("stagger").as_int(p.stagger), 1, 12);
        if (params.contains("expand_mm")) p.expand_mm = std::clamp(params.get("expand_mm").as_float(p.expand_mm), -2.0f, 3.0f);
        if (params.contains("fill_underlay")) p.fill_underlay = params.get("fill_underlay").as_bool(p.fill_underlay);
        if (params.contains("fill_underlay_row_spacing_mm")) p.fill_underlay_row_spacing_mm = std::clamp(params.get("fill_underlay_row_spacing_mm").as_float(p.fill_underlay_row_spacing_mm), 0.5f, 8.0f);
        if (params.contains("fill_underlay_inset_mm")) p.fill_underlay_inset_mm = std::clamp(params.get("fill_underlay_inset_mm").as_float(p.fill_underlay_inset_mm), 0.0f, 3.0f);
        if (params.contains("running_stitch_length_mm")) p.running_stitch_length_mm = std::clamp(params.get("running_stitch_length_mm").as_float(p.running_stitch_length_mm), 0.5f, 8.0f);
        if (params.contains("bean_stitch_repeats")) p.bean_stitch_repeats = std::clamp(params.get("bean_stitch_repeats").as_int(p.bean_stitch_repeats), 0, 5);
        if (params.contains("zigzag_spacing_mm")) p.zigzag_spacing_mm = std::clamp(params.get("zigzag_spacing_mm").as_float(p.zigzag_spacing_mm), 0.2f, 2.0f);
        if (params.contains("pull_compensation_mm")) p.pull_compensation_mm = std::clamp(params.get("pull_compensation_mm").as_float(p.pull_compensation_mm), -1.0f, 2.0f);
        if (params.contains("ties")) p.ties = std::clamp(params.get("ties").as_int(p.ties), 0, 3);
        if (params.contains("trim_after")) p.trim_after = params.get("trim_after").as_bool(p.trim_after);
    }

    restitch_and_notify(false);

    json::Value res = json::Value::object();
    res["ok"] = true;
    res["changed"] = indices.size();
    res["stats"] = build_compact_stats();
    res["warnings"] = build_diagnostics_array();
    return res;
}

json::Value EmbroideryAPI::tool_set_thread_color(const json::Value& args) {
    if (!hooks_.svg_doc || !hooks_.has_svg || !*hooks_.has_svg) {
        return make_error("No SVG document loaded.");
    }
    auto indices = resolve_element_indices(args.get("ids"));
    if (indices.empty()) {
        return make_error("No matching elements found for the given 'ids'.");
    }

    std::string color_str = args.get("color").as_string();
    if (color_str.empty()) return make_error("Missing required argument 'color'.");

    ColorRGB target_rgb{};
    std::string resolved_name;
    ThreadColorEntry matched_thread{};
    if (parse_hex_color(color_str, target_rgb)) {
        if (args.get("snap_to_brother").as_bool(false)) {
            uint8_t br = nearest_brother_palette_index(target_rgb);
            target_rgb = brother_palette_color(br);
            resolved_name = brother_palette_name(br);
        } else {
            resolved_name = brother_palette_name(nearest_brother_palette_index(target_rgb));
        }
    } else if (find_thread_color(color_str, matched_thread)) {
        target_rgb = matched_thread.rgb;
        resolved_name = std::string(matched_thread.brand_name) + " " + matched_thread.catalog_code + " " + matched_thread.name;
    } else {
        return make_error("Unrecognized color '" + color_str + "'. Use hex (#RRGGBB) or a Brother / Madeira / DMC thread name or code (e.g. 'Red', '800', 'Madeira 1839', 'DMC 666').");
    }

    record_mutation_before_edit();

    for (size_t idx : indices) {
        auto& el = hooks_.svg_doc->elements[idx];
        if (el.kind == ElementKind::Fill) {
            el.fill_color = target_rgb;
            el.has_fill = true;
        } else {
            el.stroke_color = target_rgb;
            el.has_stroke = true;
        }
    }

    restitch_and_notify(false);

    json::Value res = json::Value::object();
    res["ok"] = true;
    res["changed"] = indices.size();
    res["color_hex"] = color_to_hex(target_rgb);
    res["brother_thread"] = resolved_name;
    res["stats"] = build_compact_stats();
    return res;
}

json::Value EmbroideryAPI::tool_set_stitch_type(const json::Value& args) {
    if (!hooks_.svg_doc || !hooks_.has_svg || !*hooks_.has_svg) {
        return make_error("No SVG document loaded.");
    }
    auto indices = resolve_element_indices(args.get("ids"));
    if (indices.empty()) {
        return make_error("No matching elements found for the given 'ids'.");
    }

    std::string type_str = to_lower_copy(args.get("type").as_string());
    ElementKind new_kind = ElementKind::Fill;
    int bean_repeats = -1;
    if (type_str == "fill" || type_str == "tatami") {
        new_kind = ElementKind::Fill;
    } else if (type_str == "satin" || type_str == "satin_column") {
        new_kind = ElementKind::SatinColumn;
    } else if (type_str == "running" || type_str == "running_stitch") {
        new_kind = ElementKind::RunningStitch;
        bean_repeats = 0;
    } else if (type_str == "bean" || type_str == "triple") {
        new_kind = ElementKind::RunningStitch;
        bean_repeats = 1;
    } else {
        return make_error("Invalid stitch type '" + type_str + "'. Expected: fill, satin, running, or bean.");
    }

    record_mutation_before_edit();

    for (size_t idx : indices) {
        auto& el = hooks_.svg_doc->elements[idx];
        ColorRGB col = element_primary_color(el);
        el.kind = new_kind;
        el.params.satin_column = (new_kind == ElementKind::SatinColumn);
        if (new_kind == ElementKind::Fill) {
            el.has_fill = true;
            el.fill_color = col;
        } else {
            el.has_stroke = true;
            el.stroke_color = col;
            if (bean_repeats >= 0) el.params.bean_stitch_repeats = bean_repeats;
        }
    }

    restitch_and_notify(false);

    json::Value res = json::Value::object();
    res["ok"] = true;
    res["changed"] = indices.size();
    res["type"] = type_str;
    res["stats"] = build_compact_stats();
    res["warnings"] = build_diagnostics_array();
    return res;
}

json::Value EmbroideryAPI::tool_reorder_elements(const json::Value& args) {
    if (!hooks_.svg_doc || !hooks_.has_svg || !*hooks_.has_svg) {
        return make_error("No SVG document loaded.");
    }
    const auto& order_val = args.get("ordered_ids");
    if (!order_val.is_array() || order_val.size() == 0) {
        return make_error("Missing required array 'ordered_ids'.");
    }

    auto& els = hooks_.svg_doc->elements;
    std::unordered_map<std::string, size_t> id_to_idx;
    for (size_t i = 0; i < els.size(); ++i) id_to_idx[els[i].id] = i;

    std::vector<size_t> new_order;
    std::unordered_set<size_t> seen;
    for (const auto& v : order_val.as_array()) {
        std::string key = v.as_string();
        auto it = id_to_idx.find(key);
        if (it != id_to_idx.end() && seen.insert(it->second).second) {
            new_order.push_back(it->second);
        } else {
            for (size_t i = 0; i < els.size(); ++i) {
                if (!els[i].group_id.empty() && els[i].group_id == key && seen.insert(i).second) {
                    new_order.push_back(i);
                }
            }
        }
    }
    if (new_order.empty()) {
        return make_error("None of the provided 'ordered_ids' matched elements in the document.");
    }
    // Append any unspecified elements in their original relative order
    for (size_t i = 0; i < els.size(); ++i) {
        if (!seen.count(i)) new_order.push_back(i);
    }

    record_mutation_before_edit();

    std::vector<EmbroideryElement> reordered;
    reordered.reserve(els.size());
    for (size_t idx : new_order) {
        reordered.push_back(std::move(els[idx]));
    }
    els = std::move(reordered);

    // Reorder XML sibling nodes that share the same parent so saved SVG reflects the new stitch sequence.
    for (size_t i = 1; i < els.size(); ++i) {
        pugi::xml_node prev = els[i - 1].xml_node;
        pugi::xml_node curr = els[i].xml_node;
        if (prev && curr && prev.parent() == curr.parent()) {
            prev.parent().insert_move_after(curr, prev);
        }
    }

    restitch_and_notify(false);

    json::Value res = json::Value::object();
    res["ok"] = true;
    res["element_count"] = els.size();
    res["stats"] = build_compact_stats();
    return res;
}

json::Value EmbroideryAPI::tool_set_hoop(const json::Value& args) {
    if (!hooks_.hoop_index) return make_error("Hoop state is not bound.");

    int target_idx = -1;
    const auto& preset = args.get("preset");
    if (preset.is_number()) {
        target_idx = std::clamp(preset.as_int(0), 0, kBrotherHoopCount - 1);
    } else if (preset.is_string()) {
        std::string q = to_lower_copy(preset.as_string());
        if (q.find("4x4") != std::string::npos || q.find("100") != std::string::npos) target_idx = 0;
        else if (q.find("5x7") != std::string::npos || q.find("130") != std::string::npos || q.find("180") != std::string::npos) target_idx = 1;
        else if (q.find("6x10") != std::string::npos || q.find("160") != std::string::npos || q.find("260") != std::string::npos) target_idx = 2;
        else if (q.find("8x12") != std::string::npos || q.find("200") != std::string::npos || q.find("300") != std::string::npos) target_idx = 3;
    }
    if (target_idx < 0) {
        return make_error("Unknown hoop preset. Use '4x4' (100x100), '5x7' (130x180), '6x10' (160x260), or '8x12' (200x300).");
    }

    record_mutation_before_edit();
    *hooks_.hoop_index = target_idx;
    restitch_and_notify(true);

    json::Value res = json::Value::object();
    res["ok"] = true;
    res["hoop_index"] = target_idx;
    res["stats"] = build_compact_stats();
    res["warnings"] = build_diagnostics_array();
    return res;
}

json::Value EmbroideryAPI::tool_replace_element_path(const json::Value& args) {
    if (!hooks_.svg_doc || !hooks_.has_svg || !*hooks_.has_svg) {
        return make_error("No SVG document loaded.");
    }
    std::string id = args.get("id").as_string();
    std::string svg_d = args.get("svg_d").as_string();
    if (id.empty() || svg_d.empty()) {
        return make_error("Missing required arguments 'id' and 'svg_d'.");
    }

    record_mutation_before_edit();
    if (!hooks_.svg_doc->replace_element_path_mm(id, svg_d)) {
        return make_error("Failed to replace path for element '" + id + "'. Verify the element ID and SVG path 'd' syntax.");
    }

    restitch_and_notify(false);

    json::Value res = json::Value::object();
    res["ok"] = true;
    res["id"] = id;
    res["stats"] = build_compact_stats();
    res["warnings"] = build_diagnostics_array();
    return res;
}

json::Value EmbroideryAPI::tool_add_path(const json::Value& args) {
    if (!hooks_.svg_doc || !hooks_.has_svg) {
        return make_error("SVG document state is not bound.");
    }
    std::string svg_d = args.get("svg_d").as_string();
    if (svg_d.empty()) {
        return make_error("Missing required argument 'svg_d'.");
    }

    std::string type_str = to_lower_copy(args.get("stitch_type").as_string_or("fill"));
    ElementKind kind = ElementKind::Fill;
    EmbroideryParams params;
    if (type_str == "satin" || type_str == "satin_column") {
        kind = ElementKind::SatinColumn;
        params.satin_column = true;
    } else if (type_str == "running" || type_str == "running_stitch") {
        kind = ElementKind::RunningStitch;
    } else if (type_str == "bean" || type_str == "triple") {
        kind = ElementKind::RunningStitch;
        params.bean_stitch_repeats = 1;
    }

    if (args.contains("params") && args.get("params").is_object()) {
        const auto& p = args.get("params");
        if (p.contains("angle_deg")) params.angle_deg = p.get("angle_deg").as_float(params.angle_deg);
        if (p.contains("row_spacing_mm")) params.row_spacing_mm = std::clamp(p.get("row_spacing_mm").as_float(params.row_spacing_mm), 0.12f, 2.0f);
        if (p.contains("max_stitch_length_mm")) params.max_stitch_length_mm = std::clamp(p.get("max_stitch_length_mm").as_float(params.max_stitch_length_mm), 1.0f, 10.0f);
        if (p.contains("fill_underlay")) params.fill_underlay = p.get("fill_underlay").as_bool(params.fill_underlay);
        if (p.contains("running_stitch_length_mm")) params.running_stitch_length_mm = std::clamp(p.get("running_stitch_length_mm").as_float(params.running_stitch_length_mm), 0.5f, 8.0f);
        if (p.contains("bean_stitch_repeats")) params.bean_stitch_repeats = std::clamp(p.get("bean_stitch_repeats").as_int(params.bean_stitch_repeats), 0, 5);
        if (p.contains("zigzag_spacing_mm")) params.zigzag_spacing_mm = std::clamp(p.get("zigzag_spacing_mm").as_float(params.zigzag_spacing_mm), 0.2f, 2.0f);
        if (p.contains("pull_compensation_mm")) params.pull_compensation_mm = std::clamp(p.get("pull_compensation_mm").as_float(params.pull_compensation_mm), -1.0f, 2.0f);
    }

    ColorRGB color{236, 0, 0}; // Default Brother Red
    std::string color_str = args.get("color").as_string();
    if (!color_str.empty()) {
        BrotherThreadEntry brother{};
        if (!parse_hex_color(color_str, color)) {
            if (find_brother_thread(color_str, brother)) {
                color = brother.rgb;
            } else {
                return make_error("Unrecognized color '" + color_str + "'. Use hex (#RRGGBB) or a Brother thread name/code.");
            }
        }
    }

    record_mutation_before_edit();

    bool created_blank = false;
    if (!*hooks_.has_svg) {
        const int h_idx = hooks_.hoop_index ? std::clamp(*hooks_.hoop_index, 0, kBrotherHoopCount - 1) : 0;
        const auto& hoop = kBrotherHoops[h_idx];
        hooks_.svg_doc->init_blank(hoop.width_mm, hoop.height_mm, "AI Design");
        *hooks_.has_svg = true;
        created_blank = true;
    }

    std::string out_id;
    if (!hooks_.svg_doc->add_path_mm(args.get("id").as_string(), svg_d, kind, color, params, out_id)) {
        return make_error("Failed to add path. Ensure 'svg_d' contains valid SVG path commands (M/L/C/Q/A/Z) in mm.");
    }

    restitch_and_notify(created_blank);

    json::Value res = json::Value::object();
    res["ok"] = true;
    res["id"] = out_id;
    res["color_hex"] = color_to_hex(color);
    res["stats"] = build_compact_stats();
    res["warnings"] = build_diagnostics_array();
    return res;
}

json::Value EmbroideryAPI::tool_add_text(const json::Value& args) {
    if (!hooks_.svg_doc || !hooks_.has_svg) {
        return make_error("SVG document state is not bound.");
    }
    std::string text = args.get("text").as_string();
    if (text.empty()) {
        return make_error("Missing required argument 'text'.");
    }

    float height_mm = std::clamp(args.contains("height_mm") ? args.get("height_mm").as_float(14.0f) : 14.0f, 4.0f, 80.0f);
    float spacing = args.contains("letter_spacing") ? args.get("letter_spacing").as_float(0.25f) : 0.25f;

    // Default center: over_element_id bounds -> overall SVG elements center -> canvas center
    float cx = 50.0f;
    float cy = 50.0f;
    if (*hooks_.has_svg) {
        cx = 0.5f * hooks_.svg_doc->width_mm;
        cy = 0.5f * hooks_.svg_doc->height_mm;
        std::string over_id = args.get("over_element_id").as_string();
        bool found_center = false;
        if (!over_id.empty()) {
            for (const auto& el : hooks_.svg_doc->elements) {
                if (el.id == over_id) {
                    StitchBounds b = compute_element_bounds(el);
                    if (b.valid) { cx = b.center_x(); cy = b.center_y(); found_center = true; }
                    break;
                }
            }
        }
        if (!found_center && !hooks_.svg_doc->elements.empty()) {
            StitchBounds all;
            for (const auto& el : hooks_.svg_doc->elements) {
                StitchBounds b = compute_element_bounds(el);
                if (!b.valid) continue;
                if (!all.valid) all = b;
                else {
                    all.min_x = std::min(all.min_x, b.min_x);
                    all.max_x = std::max(all.max_x, b.max_x);
                    all.min_y = std::min(all.min_y, b.min_y);
                    all.max_y = std::max(all.max_y, b.max_y);
                }
            }
            if (all.valid) { cx = all.center_x(); cy = all.center_y(); }
        }
    }
    if (args.contains("x_mm")) cx = args.get("x_mm").as_float(cx);
    if (args.contains("y_mm")) cy = args.get("y_mm").as_float(cy);

    std::string type_str = to_lower_copy(args.get("stitch_type").as_string_or("bean"));
    bool as_fill = (type_str == "fill" || type_str == "tatami" || type_str == "block");
    ElementKind kind = as_fill ? ElementKind::Fill : ElementKind::RunningStitch;
    EmbroideryParams params;
    if (as_fill) {
        params.row_spacing_mm = 0.25f;
        params.fill_underlay = (height_mm >= 16.0f);
    } else {
        params.running_stitch_length_mm = 2.0f;
        params.bean_stitch_repeats = (type_str == "running") ? 0 : 1;
    }

    ColorRGB color{255, 66, 22}; // Brother Orange fallback
    std::string color_str = args.get("color").as_string_or("White");
    BrotherThreadEntry brother{};
    if (!parse_hex_color(color_str, color)) {
        if (find_brother_thread(color_str, brother)) {
            color = brother.rgb;
        } else {
            return make_error("Unrecognized color '" + color_str + "'. Use hex (#RRGGBB) or a Brother thread name/code.");
        }
    }

    std::string svg_d = geom::generate_text_svg_path_mm(text, cx, cy, height_mm, as_fill, spacing);
    if (svg_d.empty()) {
        return make_error("Could not generate embroidery path for text '" + text + "'.");
    }

    record_mutation_before_edit();

    bool created_blank = false;
    if (!*hooks_.has_svg) {
        const int h_idx = hooks_.hoop_index ? std::clamp(*hooks_.hoop_index, 0, kBrotherHoopCount - 1) : 0;
        const auto& hoop = kBrotherHoops[h_idx];
        hooks_.svg_doc->init_blank(hoop.width_mm, hoop.height_mm, "AI Design");
        *hooks_.has_svg = true;
        created_blank = true;
    }

    std::string desired_id = args.get("id").as_string_or("text_" + text);
    for (char& ch : desired_id) {
        if (!std::isalnum(static_cast<unsigned char>(ch)) && ch != '_') ch = '_';
    }
    std::string out_id;
    if (!hooks_.svg_doc->add_path_mm(desired_id, svg_d, kind, color, params, out_id)) {
        return make_error("Failed to insert generated text path.");
    }

    restitch_and_notify(created_blank);

    json::Value res = json::Value::object();
    res["ok"] = true;
    res["id"] = out_id;
    res["text"] = text;
    res["stitch_type"] = as_fill ? "fill" : (params.bean_stitch_repeats > 0 ? "bean" : "running");
    res["color_hex"] = color_to_hex(color);
    res["stats"] = build_compact_stats();
    res["warnings"] = build_diagnostics_array();
    return res;
}

json::Value EmbroideryAPI::tool_add_shape(const json::Value& args) {
    if (!hooks_.svg_doc || !hooks_.has_svg) {
        return make_error("SVG document state is not bound.");
    }
    std::string shape = args.get("shape").as_string();
    if (shape.empty()) {
        return make_error("Missing required argument 'shape' (e.g. star, cross, heart, circle, rect, diamond, triangle, hexagon).");
    }

    std::string replace_id = args.get("replace_id").as_string();
    float cx = *hooks_.has_svg ? 0.5f * hooks_.svg_doc->width_mm : 50.0f;
    float cy = *hooks_.has_svg ? 0.5f * hooks_.svg_doc->height_mm : 50.0f;
    float w = 40.0f;
    float h = 40.0f;

    if (!replace_id.empty() && *hooks_.has_svg) {
        for (const auto& el : hooks_.svg_doc->elements) {
            if (el.id == replace_id) {
                StitchBounds b = compute_element_bounds(el);
                if (b.valid) {
                    cx = b.center_x();
                    cy = b.center_y();
                    w = std::max(5.0f, b.width());
                    h = std::max(5.0f, b.height());
                }
                break;
            }
        }
    }

    if (args.contains("x_mm")) cx = args.get("x_mm").as_float(cx);
    if (args.contains("y_mm")) cy = args.get("y_mm").as_float(cy);
    if (args.contains("width_mm")) w = std::clamp(args.get("width_mm").as_float(w), 2.0f, 300.0f);
    if (args.contains("height_mm")) h = std::clamp(args.get("height_mm").as_float(h), 2.0f, 300.0f);
    int pts = args.contains("points") ? args.get("points").as_int(5) : 5;

    std::string svg_d = geom::generate_shape_svg_path_mm(shape, cx, cy, w, h, pts);
    if (svg_d.empty()) {
        return make_error("Unknown shape '" + shape + "'. Supported: star, cross, heart, circle, ellipse, rect, rounded_rect, diamond, triangle, hexagon, polygon.");
    }

    if (!replace_id.empty()) {
        if (!*hooks_.has_svg) return make_error("No SVG document loaded to replace element '" + replace_id + "'.");
        record_mutation_before_edit();
        if (!hooks_.svg_doc->replace_element_path_mm(replace_id, svg_d)) {
            return make_error("Element not found for replace_id: " + replace_id);
        }
        restitch_and_notify(false);
        json::Value res = json::Value::object();
        res["ok"] = true;
        res["id"] = replace_id;
        res["shape"] = shape;
        res["stats"] = build_compact_stats();
        res["warnings"] = build_diagnostics_array();
        return res;
    }

    std::string type_str = to_lower_copy(args.get("stitch_type").as_string_or("fill"));
    ElementKind kind = ElementKind::Fill;
    EmbroideryParams params;
    if (type_str == "running" || type_str == "running_stitch") {
        kind = ElementKind::RunningStitch;
    } else if (type_str == "bean" || type_str == "triple") {
        kind = ElementKind::RunningStitch;
        params.bean_stitch_repeats = 1;
    }

    ColorRGB color{236, 0, 0};
    std::string color_str = args.get("color").as_string();
    if (!color_str.empty()) {
        BrotherThreadEntry brother{};
        if (!parse_hex_color(color_str, color)) {
            if (find_brother_thread(color_str, brother)) color = brother.rgb;
            else return make_error("Unrecognized color '" + color_str + "'.");
        }
    }

    record_mutation_before_edit();
    bool created_blank = false;
    if (!*hooks_.has_svg) {
        const int h_idx = hooks_.hoop_index ? std::clamp(*hooks_.hoop_index, 0, kBrotherHoopCount - 1) : 0;
        const auto& hoop = kBrotherHoops[h_idx];
        hooks_.svg_doc->init_blank(hoop.width_mm, hoop.height_mm, "AI Design");
        *hooks_.has_svg = true;
        created_blank = true;
    }

    std::string desired_id = args.get("id").as_string_or(shape);
    std::string out_id;
    if (!hooks_.svg_doc->add_path_mm(desired_id, svg_d, kind, color, params, out_id)) {
        return make_error("Failed to add shape '" + shape + "'.");
    }

    restitch_and_notify(created_blank);

    json::Value res = json::Value::object();
    res["ok"] = true;
    res["id"] = out_id;
    res["shape"] = shape;
    res["color_hex"] = color_to_hex(color);
    res["stats"] = build_compact_stats();
    res["warnings"] = build_diagnostics_array();
    return res;
}

json::Value EmbroideryAPI::tool_delete_elements(const json::Value& args) {
    if (!hooks_.svg_doc || !hooks_.has_svg || !*hooks_.has_svg) {
        return make_error("No SVG document loaded.");
    }
    auto indices = resolve_element_indices(args.get("ids"));
    if (indices.empty()) {
        return make_error("No matching elements found for 'ids'.");
    }
    std::vector<std::string> ids;
    ids.reserve(indices.size());
    for (size_t idx : indices) ids.push_back(hooks_.svg_doc->elements[idx].id);

    record_mutation_before_edit();
    size_t deleted = hooks_.svg_doc->delete_elements_by_ids(ids);
    restitch_and_notify(false);

    json::Value res = json::Value::object();
    res["ok"] = true;
    res["deleted"] = deleted;
    res["stats"] = build_compact_stats();
    return res;
}

json::Value EmbroideryAPI::tool_transform_elements(const json::Value& args) {
    if (!hooks_.svg_doc || !hooks_.has_svg || !*hooks_.has_svg) {
        return make_error("No SVG document loaded.");
    }
    auto indices = resolve_element_indices(args.get("ids"));
    if (indices.empty()) {
        return make_error("No matching elements found for 'ids'.");
    }
    std::vector<std::string> ids;
    ids.reserve(indices.size());
    for (size_t idx : indices) ids.push_back(hooks_.svg_doc->elements[idx].id);

    float dx = args.get("translate_x_mm").as_float(0.0f);
    float dy = args.get("translate_y_mm").as_float(0.0f);
    float uniform_scale = args.contains("scale") ? args.get("scale").as_float(1.0f) : 1.0f;
    float sx = args.contains("scale_x") ? args.get("scale_x").as_float(uniform_scale) : uniform_scale;
    float sy = args.contains("scale_y") ? args.get("scale_y").as_float(uniform_scale) : uniform_scale;
    float rot = args.get("rotate_deg").as_float(0.0f);
    sx = std::clamp(sx, 0.05f, 20.0f);
    sy = std::clamp(sy, 0.05f, 20.0f);

    record_mutation_before_edit();
    size_t changed = hooks_.svg_doc->transform_elements_mm(ids, dx, dy, sx, sy, rot);
    restitch_and_notify(false);

    json::Value res = json::Value::object();
    res["ok"] = true;
    res["changed"] = changed;
    res["stats"] = build_compact_stats();
    res["warnings"] = build_diagnostics_array();
    return res;
}

json::Value EmbroideryAPI::tool_fit_to_hoop(const json::Value& args) {
    if (!hooks_.svg_doc || !hooks_.has_svg || !*hooks_.has_svg) {
        return make_error("No SVG document loaded.");
    }
    if (hooks_.svg_doc->elements.empty()) {
        return make_error("Document has no elements to fit.");
    }

    int target_hoop = hooks_.hoop_index ? std::clamp(*hooks_.hoop_index, 0, kBrotherHoopCount - 1) : 0;
    if (args.contains("preset") && !args.get("preset").is_null()) {
        int parsed = parse_hoop_preset_arg(args.get("preset"));
        if (parsed < 0) {
            return make_error("Unknown hoop preset. Use '4x4', '5x7', '6x10', or '8x12'.");
        }
        target_hoop = parsed;
    }

    const auto& hoop = kBrotherHoops[target_hoop];
    float margin = std::clamp(args.get("margin_mm").as_float(5.0f), 0.0f, 30.0f);
    bool allow_upscale = args.get("allow_upscale").as_bool(false);

    float avail_w = std::max(10.0f, hoop.width_mm - 2.0f * margin);
    float avail_h = std::max(10.0f, hoop.height_mm - 2.0f * margin);

    StitchBounds all_b;
    std::vector<std::string> all_ids;
    all_ids.reserve(hooks_.svg_doc->elements.size());
    for (const auto& el : hooks_.svg_doc->elements) {
        all_ids.push_back(el.id);
        StitchBounds eb = compute_element_bounds(el);
        if (!eb.valid) continue;
        if (!all_b.valid) {
            all_b = eb;
        } else {
            all_b.min_x = std::min(all_b.min_x, eb.min_x);
            all_b.min_y = std::min(all_b.min_y, eb.min_y);
            all_b.max_x = std::max(all_b.max_x, eb.max_x);
            all_b.max_y = std::max(all_b.max_y, eb.max_y);
        }
    }
    if (!all_b.valid || all_b.width() < 1e-3f || all_b.height() < 1e-3f) {
        return make_error("Design has degenerate bounds.");
    }

    float scale = std::min(avail_w / all_b.width(), avail_h / all_b.height());
    if (!allow_upscale && scale > 1.0f) scale = 1.0f;

    float target_cx = 0.5f * hooks_.svg_doc->width_mm;
    float target_cy = 0.5f * hooks_.svg_doc->height_mm;
    float dx = target_cx - all_b.center_x();
    float dy = target_cy - all_b.center_y();

    record_mutation_before_edit();
    if (hooks_.hoop_index) *hooks_.hoop_index = target_hoop;
    hooks_.svg_doc->transform_elements_mm(all_ids, dx, dy, scale, scale, 0.0f);
    restitch_and_notify(true);

    json::Value res = json::Value::object();
    res["ok"] = true;
    res["scale_applied"] = scale;
    res["hoop_name"] = hoop.name;
    res["stats"] = build_compact_stats();
    res["warnings"] = build_diagnostics_array();
    return res;
}

json::Value EmbroideryAPI::tool_boolean_op(const json::Value& args) {
    if (!hooks_.svg_doc || !hooks_.has_svg || !*hooks_.has_svg) {
        return make_error("No SVG document loaded.");
    }
    std::string target_id = args.get("target_id").as_string();
    std::string clip_id = args.get("clip_id").as_string();
    std::string op_str = to_lower_copy(args.get("op").as_string());
    bool delete_clip = args.get("delete_clip").as_bool(false);

    if (target_id.empty() || clip_id.empty() || op_str.empty()) {
        return make_error("Missing required arguments 'target_id', 'clip_id', and 'op'.");
    }

    const EmbroideryElement* target_el = nullptr;
    const EmbroideryElement* clip_el = nullptr;
    for (const auto& el : hooks_.svg_doc->elements) {
        if (el.id == target_id) target_el = &el;
        if (el.id == clip_id) clip_el = &el;
    }
    if (!target_el) return make_error("Target element not found: '" + target_id + "'.");
    if (!clip_el) return make_error("Clip element not found: '" + clip_id + "'.");

    Clipper2Lib::ClipType clip_type = Clipper2Lib::ClipType::Difference;
    if (op_str == "union") clip_type = Clipper2Lib::ClipType::Union;
    else if (op_str == "difference" || op_str == "subtract") clip_type = Clipper2Lib::ClipType::Difference;
    else if (op_str == "intersection" || op_str == "intersect") clip_type = Clipper2Lib::ClipType::Intersection;
    else if (op_str == "xor") clip_type = Clipper2Lib::ClipType::Xor;
    else return make_error("Invalid op '" + op_str + "'. Use 'union', 'difference', 'intersection', or 'xor'.");

    Clipper2Lib::Paths64 subj = element_to_clipper64(*target_el);
    Clipper2Lib::Paths64 clip = element_to_clipper64(*clip_el);
    if (subj.empty() || clip.empty()) {
        return make_error("Both elements must have closed polygon geometry for boolean operations.");
    }

    Clipper2Lib::Paths64 out = Clipper2Lib::BooleanOp(clip_type, Clipper2Lib::FillRule::EvenOdd, subj, clip);
    if (out.empty()) {
        return make_error("Boolean operation produced an empty shape.");
    }
    std::string svg_d = clipper64_to_svg_d(out, true);

    record_mutation_before_edit();
    if (!hooks_.svg_doc->replace_element_path_mm(target_id, svg_d)) {
        return make_error("Failed to update target element geometry.");
    }
    if (delete_clip && clip_id != target_id) {
        hooks_.svg_doc->delete_elements_by_ids({clip_id});
    }
    restitch_and_notify(false);

    json::Value res = json::Value::object();
    res["ok"] = true;
    res["target_id"] = target_id;
    res["op"] = op_str;
    res["contour_count"] = out.size();
    res["stats"] = build_compact_stats();
    res["warnings"] = build_diagnostics_array();
    return res;
}

json::Value EmbroideryAPI::tool_offset_element(const json::Value& args) {
    if (!hooks_.svg_doc || !hooks_.has_svg || !*hooks_.has_svg) {
        return make_error("No SVG document loaded.");
    }
    std::string id = args.get("id").as_string();
    if (id.empty()) return make_error("Missing required argument 'id'.");
    float dist_mm = std::clamp(args.get("distance_mm").as_float(1.5f), -15.0f, 25.0f);

    const EmbroideryElement* src = nullptr;
    for (const auto& el : hooks_.svg_doc->elements) {
        if (el.id == id) { src = &el; break; }
    }
    if (!src) return make_error("Element not found: '" + id + "'.");

    Clipper2Lib::Paths64 base = element_to_clipper64(*src);
    if (base.empty()) return make_error("Element has no polygon geometry to offset.");

    Clipper2Lib::Paths64 unified = Clipper2Lib::Union(base, Clipper2Lib::FillRule::EvenOdd);
    Clipper2Lib::Paths64 inflated = Clipper2Lib::InflatePaths(
        unified, dist_mm * kApiClipperScale, Clipper2Lib::JoinType::Round, Clipper2Lib::EndType::Polygon, 2.0, 25.0);
    if (inflated.empty()) {
        return make_error("Offset collapsed the shape to empty (try a less negative distance_mm).");
    }

    std::string type_str = to_lower_copy(args.get("stitch_type").as_string_or("bean"));
    ElementKind kind = ElementKind::RunningStitch;
    EmbroideryParams params;
    if (type_str == "fill" || type_str == "tatami") {
        kind = ElementKind::Fill;
    } else if (type_str == "running") {
        kind = ElementKind::RunningStitch;
        params.bean_stitch_repeats = 0;
    } else {
        kind = ElementKind::RunningStitch;
        params.bean_stitch_repeats = 1;
    }

    ColorRGB color = element_primary_color(*src);
    if (args.contains("color") && args.get("color").is_string() && !args.get("color").as_string().empty()) {
        if (!resolve_color_string(args.get("color").as_string(), color)) {
            return make_error("Unrecognized color '" + args.get("color").as_string() + "'.");
        }
    }

    std::string svg_d = clipper64_to_svg_d(inflated, true);
    std::string desired_id = args.get("new_id").as_string_or(id + "_offset");
    std::string created_id;

    record_mutation_before_edit();
    if (!hooks_.svg_doc->add_path_mm(desired_id, svg_d, kind, color, params, created_id)) {
        return make_error("Failed to create offset element.");
    }
    restitch_and_notify(false);

    json::Value res = json::Value::object();
    res["ok"] = true;
    res["id"] = created_id;
    res["distance_mm"] = dist_mm;
    res["stats"] = build_compact_stats();
    res["warnings"] = build_diagnostics_array();
    return res;
}

json::Value EmbroideryAPI::tool_add_border(const json::Value& args) {
    if (!hooks_.svg_doc || !hooks_.has_svg || !*hooks_.has_svg) {
        return make_error("No SVG document loaded.");
    }
    auto indices = resolve_element_indices(args.get("target_ids"));
    if (indices.empty()) {
        return make_error("No matching elements found for 'target_ids'.");
    }

    Clipper2Lib::Paths64 combined;
    for (size_t idx : indices) {
        auto p = element_to_clipper64(hooks_.svg_doc->elements[idx]);
        combined.insert(combined.end(), p.begin(), p.end());
    }
    if (combined.empty()) {
        return make_error("Selected elements have no closed geometry to border.");
    }

    float offset_mm = std::clamp(args.get("offset_mm").as_float(1.5f), -5.0f, 20.0f);
    float width_mm = std::clamp(args.get("width_mm").as_float(3.0f), 1.2f, 7.0f);
    std::string style = to_lower_copy(args.get("style").as_string_or("satin"));

    ColorRGB color{17, 17, 17}; // Default Brother Black
    if (args.contains("color") && args.get("color").is_string() && !args.get("color").as_string().empty()) {
        if (!resolve_color_string(args.get("color").as_string(), color)) {
            return make_error("Unrecognized color '" + args.get("color").as_string() + "'.");
        }
    }

    Clipper2Lib::Paths64 hull = Clipper2Lib::Union(combined, Clipper2Lib::FillRule::NonZero);
    Clipper2Lib::Paths64 center_paths = (std::abs(offset_mm) > 0.01f)
        ? Clipper2Lib::InflatePaths(hull, offset_mm * kApiClipperScale, Clipper2Lib::JoinType::Round, Clipper2Lib::EndType::Polygon, 2.0, 25.0)
        : hull;
    if (center_paths.empty()) {
        return make_error("Border contour collapsed to empty.");
    }

    // Keep only positive-area outer contours for a clean patch border.
    Clipper2Lib::Paths64 outers;
    for (const auto& p : center_paths) {
        if (Clipper2Lib::Area(p) > 0.0) outers.push_back(p);
    }
    if (outers.empty()) outers = center_paths;

    std::string desired_id = args.get("id").as_string_or("patch_border");
    std::string created_id;
    EmbroideryParams params;
    ElementKind kind = ElementKind::RunningStitch;
    std::string svg_d;

    if (style == "satin" || style == "satin_column") {
        // Pick the largest outer contour and build a true dual-rail satin border.
        auto best_it = std::max_element(outers.begin(), outers.end(), [](const auto& a, const auto& b) {
            return std::abs(Clipper2Lib::Area(a)) < std::abs(Clipper2Lib::Area(b));
        });
        Clipper2Lib::Paths64 single{*best_it};
        double half_w = 0.5 * width_mm * kApiClipperScale;
        Clipper2Lib::Paths64 outer_r = Clipper2Lib::InflatePaths(single, +half_w, Clipper2Lib::JoinType::Round, Clipper2Lib::EndType::Polygon, 2.0, 25.0);
        Clipper2Lib::Paths64 inner_r = Clipper2Lib::InflatePaths(single, -half_w, Clipper2Lib::JoinType::Round, Clipper2Lib::EndType::Polygon, 2.0, 25.0);

        if (!outer_r.empty() && !inner_r.empty()) {
            auto max_path = [](const Clipper2Lib::Paths64& ps) -> Clipper2Lib::Path64 {
                return *std::max_element(ps.begin(), ps.end(), [](const auto& a, const auto& b) {
                    return std::abs(Clipper2Lib::Area(a)) < std::abs(Clipper2Lib::Area(b));
                });
            };
            Clipper2Lib::Path64 r_out = max_path(outer_r);
            Clipper2Lib::Path64 r_in = max_path(inner_r);
            // Match winding direction
            if ((Clipper2Lib::Area(r_out) < 0) != (Clipper2Lib::Area(r_in) < 0)) {
                std::reverse(r_in.begin(), r_in.end());
            }
            // Rotate r_in so vertex 0 is closest to r_out[0] for untwisted satin rungs
            if (!r_out.empty() && !r_in.empty()) {
                size_t best_j = 0;
                double best_d2 = std::numeric_limits<double>::max();
                for (size_t j = 0; j < r_in.size(); ++j) {
                    double dx = static_cast<double>(r_in[j].x - r_out[0].x);
                    double dy = static_cast<double>(r_in[j].y - r_out[0].y);
                    double d2 = dx * dx + dy * dy;
                    if (d2 < best_d2) { best_d2 = d2; best_j = j; }
                }
                std::rotate(r_in.begin(), r_in.begin() + static_cast<ptrdiff_t>(best_j), r_in.end());
            }
            Clipper2Lib::Paths64 rails{r_out, r_in};
            svg_d = clipper64_to_svg_d(rails, false);
            kind = ElementKind::SatinColumn;
            params.satin_column = true;
            params.zigzag_spacing_mm = 0.4f;
        } else {
            // Fallback to bean border if shape is too small for inner rail
            svg_d = clipper64_to_svg_d(outers, true);
            kind = ElementKind::RunningStitch;
            params.bean_stitch_repeats = 1;
        }
    } else if (style == "running") {
        svg_d = clipper64_to_svg_d(outers, true);
        kind = ElementKind::RunningStitch;
        params.bean_stitch_repeats = 0;
    } else {
        svg_d = clipper64_to_svg_d(outers, true);
        kind = ElementKind::RunningStitch;
        params.bean_stitch_repeats = 1;
    }

    record_mutation_before_edit();
    if (!hooks_.svg_doc->add_path_mm(desired_id, svg_d, kind, color, params, created_id)) {
        return make_error("Failed to create border element.");
    }
    restitch_and_notify(false);

    json::Value res = json::Value::object();
    res["ok"] = true;
    res["id"] = created_id;
    res["style"] = element_kind_name(kind);
    res["stats"] = build_compact_stats();
    res["warnings"] = build_diagnostics_array();
    return res;
}

json::Value EmbroideryAPI::tool_optimize_stitch_order(const json::Value& args) {
    if (!hooks_.svg_doc || !hooks_.has_svg || !*hooks_.has_svg) {
        return make_error("No SVG document loaded.");
    }
    auto& els = hooks_.svg_doc->elements;
    if (els.size() < 2) {
        json::Value res = json::Value::object();
        res["ok"] = true;
        res["message"] = "Fewer than 2 elements; already optimal.";
        res["stats"] = build_compact_stats();
        return res;
    }

    bool keep_color_blocks = args.get("keep_color_blocks").as_bool(true);
    size_t jumps_before = hooks_.plan ? hooks_.plan->total_jump_count() : 0;

    // Precompute centroids and brother thread indices
    struct ItemInfo {
        size_t orig_idx;
        uint8_t color_idx;
        float cx, cy;
    };
    std::vector<ItemInfo> items;
    items.reserve(els.size());
    for (size_t i = 0; i < els.size(); ++i) {
        StitchBounds b = compute_element_bounds(els[i]);
        uint8_t cidx = nearest_brother_palette_index(element_primary_color(els[i]));
        items.push_back({i, cidx, b.valid ? b.center_x() : 0.0f, b.valid ? b.center_y() : 0.0f});
    }

    std::vector<size_t> new_order;
    new_order.reserve(els.size());

    auto greedy_sort_group = [&](std::vector<ItemInfo>& grp, float& cur_x, float& cur_y, bool& has_pos) {
        std::vector<bool> used(grp.size(), false);
        for (size_t step = 0; step < grp.size(); ++step) {
            size_t best = 0;
            float best_d2 = std::numeric_limits<float>::max();
            for (size_t j = 0; j < grp.size(); ++j) {
                if (used[j]) continue;
                float d2 = has_pos
                    ? ((grp[j].cx - cur_x) * (grp[j].cx - cur_x) + (grp[j].cy - cur_y) * (grp[j].cy - cur_y))
                    : static_cast<float>(j);
                if (d2 < best_d2) { best_d2 = d2; best = j; }
            }
            used[best] = true;
            new_order.push_back(grp[best].orig_idx);
            cur_x = grp[best].cx;
            cur_y = grp[best].cy;
            has_pos = true;
        }
    };

    float cur_x = 0.0f, cur_y = 0.0f;
    bool has_pos = false;

    if (keep_color_blocks) {
        // Preserve first-seen color block order (typically background -> foreground), merge same colors,
        // and nearest-neighbor order elements inside each color block.
        std::vector<uint8_t> color_order;
        std::unordered_map<uint8_t, std::vector<ItemInfo>> groups;
        for (const auto& it : items) {
            if (!groups.count(it.color_idx)) color_order.push_back(it.color_idx);
            groups[it.color_idx].push_back(it);
        }
        for (uint8_t cidx : color_order) {
            greedy_sort_group(groups[cidx], cur_x, cur_y, has_pos);
        }
    } else {
        greedy_sort_group(items, cur_x, cur_y, has_pos);
    }

    record_mutation_before_edit();

    std::vector<EmbroideryElement> reordered;
    reordered.reserve(els.size());
    for (size_t idx : new_order) reordered.push_back(std::move(els[idx]));
    els = std::move(reordered);

    for (size_t i = 1; i < els.size(); ++i) {
        pugi::xml_node prev = els[i - 1].xml_node;
        pugi::xml_node curr = els[i].xml_node;
        if (prev && curr && prev.parent() == curr.parent()) {
            prev.parent().insert_move_after(curr, prev);
        }
    }

    restitch_and_notify(false);
    size_t jumps_after = hooks_.plan ? hooks_.plan->total_jump_count() : 0;

    json::Value res = json::Value::object();
    res["ok"] = true;
    res["jumps_before"] = jumps_before;
    res["jumps_after"] = jumps_after;
    res["stats"] = build_compact_stats();
    return res;
}

json::Value EmbroideryAPI::tool_undo() {
    if (!undo()) return make_error("Nothing to undo.");
    json::Value res = json::Value::object();
    res["ok"] = true;
    res["stats"] = build_compact_stats();
    return res;
}

json::Value EmbroideryAPI::tool_redo() {
    if (!redo()) return make_error("Nothing to redo.");
    json::Value res = json::Value::object();
    res["ok"] = true;
    res["stats"] = build_compact_stats();
    return res;
}

json::Value EmbroideryAPI::call_tool(const std::string& name, const json::Value& args) {
    if (name == "get_document_summary") return tool_get_document_summary();
    if (name == "get_element_details") return tool_get_element_details(args);
    if (name == "diagnose_design") return tool_diagnose_design();
    if (name == "set_stitch_params") return tool_set_stitch_params(args);
    if (name == "set_thread_color") return tool_set_thread_color(args);
    if (name == "set_stitch_type") return tool_set_stitch_type(args);
    if (name == "reorder_elements") return tool_reorder_elements(args);
    if (name == "set_hoop") return tool_set_hoop(args);
    if (name == "replace_element_path") return tool_replace_element_path(args);
    if (name == "add_path") return tool_add_path(args);
    if (name == "add_text") return tool_add_text(args);
    if (name == "add_shape") return tool_add_shape(args);
    if (name == "delete_elements") return tool_delete_elements(args);
    if (name == "transform_elements") return tool_transform_elements(args);
    if (name == "fit_to_hoop") return tool_fit_to_hoop(args);
    if (name == "boolean_op") return tool_boolean_op(args);
    if (name == "offset_element") return tool_offset_element(args);
    if (name == "add_border") return tool_add_border(args);
    if (name == "optimize_stitch_order") return tool_optimize_stitch_order(args);
    if (name == "undo") return tool_undo();
    if (name == "redo") return tool_redo();
    return make_error("Unknown tool: " + name);
}

std::string EmbroideryAPI::call_tool_json(const std::string& name, const std::string& args_json) {
    json::Value args = json::Value::object();
    if (!args_json.empty()) {
        auto parsed = json::parse(args_json);
        if (!parsed.ok) {
            return json::stringify(make_error("Invalid JSON arguments: " + parsed.error));
        }
        args = std::move(parsed.value);
    }
    return json::stringify(call_tool(name, args));
}

json::Value EmbroideryAPI::trace_rgba(const uint8_t* rgba, int width, int height, const TraceOptions& opts_in) {
    if (!hooks_.svg_doc || !hooks_.has_svg) {
        return make_error("SVG document state is not bound.");
    }
    TraceOptions opts = opts_in;
    const int h_idx = hooks_.hoop_index ? std::clamp(*hooks_.hoop_index, 0, kBrotherHoopCount - 1) : 0;
    const auto& hoop = kBrotherHoops[h_idx];
    if (opts.canvas_width_mm <= 0.0f) opts.canvas_width_mm = hoop.width_mm;
    if (opts.canvas_height_mm <= 0.0f) opts.canvas_height_mm = hoop.height_mm;
    if (opts.target_width_mm <= 0.0f) opts.target_width_mm = std::max(20.0f, hoop.width_mm - 14.0f);
    if (opts.target_height_mm <= 0.0f) opts.target_height_mm = std::max(20.0f, hoop.height_mm - 14.0f);

    record_mutation_before_edit();

    TraceReport report = trace_rgba_to_svg(rgba, width, height, opts, *hooks_.svg_doc);
    if (!report.ok) {
        return make_error(report.error.empty() ? "Tracing failed." : report.error);
    }
    *hooks_.has_svg = true;
    restitch_and_notify(true);

    json::Value res = json::Value::object();
    res["ok"] = true;
    res["traced_width_mm"] = report.traced_width_mm;
    res["traced_height_mm"] = report.traced_height_mm;
    res["dropped_speckles"] = report.dropped_speckles;

    json::Value created = json::Value::array();
    for (const auto& id : report.created_ids) created.push_back(id);
    res["created_ids"] = std::move(created);

    json::Value thin = json::Value::array();
    for (const auto& id : report.thin_outline_ids) thin.push_back(id);
    res["thin_outline_ids"] = std::move(thin);

    json::Value layers_arr = json::Value::array();
    for (const auto& lyr : report.layers) {
        json::Value lo = json::Value::object();
        lo["id"] = lyr.id;
        lo["color"] = color_to_hex(lyr.color);
        lo["brother_thread"] = lyr.brother_thread;
        lo["area_mm2"] = lyr.area_mm2;
        lo["approx_width_mm"] = lyr.approx_width_mm;
        lo["likely_thin_outline"] = lyr.likely_thin_outline;
        layers_arr.push_back(std::move(lo));
    }
    res["layers"] = std::move(layers_arr);
    res["stats"] = build_compact_stats();
    res["warnings"] = build_diagnostics_array();
    return res;
}

std::string EmbroideryAPI::trace_rgba_json(const uint8_t* rgba, int width, int height, const std::string& opts_json) {
    TraceOptions opts;
    opts.canvas_width_mm = 0.0f;
    opts.canvas_height_mm = 0.0f;
    opts.target_width_mm = 0.0f;
    opts.target_height_mm = 0.0f;

    if (!opts_json.empty()) {
        auto parsed = json::parse(opts_json);
        if (parsed.ok && parsed.value.is_object()) {
            const auto& o = parsed.value;
            if (o.contains("max_colors")) opts.max_colors = std::clamp(o.get("max_colors").as_int(5), 2, 8);
            if (o.contains("target_width_mm")) opts.target_width_mm = o.get("target_width_mm").as_float(0.0f);
            if (o.contains("target_height_mm")) opts.target_height_mm = o.get("target_height_mm").as_float(0.0f);
            if (o.contains("remove_background")) opts.remove_background = o.get("remove_background").as_bool(true);
            if (o.contains("min_region_area_mm2")) opts.min_region_area_mm2 = std::clamp(o.get("min_region_area_mm2").as_float(1.5f), 0.2f, 20.0f);
            if (o.contains("simplify_tolerance_mm")) opts.simplify_tolerance_mm = std::clamp(o.get("simplify_tolerance_mm").as_float(0.22f), 0.05f, 1.5f);
            if (o.contains("overlap_comp_mm")) opts.overlap_comp_mm = std::clamp(o.get("overlap_comp_mm").as_float(0.25f), 0.0f, 1.0f);
            if (o.contains("subtract_overlaps")) opts.subtract_overlaps = o.get("subtract_overlaps").as_bool(true);
            if (o.contains("snap_to_brother_palette")) opts.snap_to_brother_palette = o.get("snap_to_brother_palette").as_bool(true);
            if (o.contains("append_to_existing")) opts.append_to_existing = o.get("append_to_existing").as_bool(false);
            if (o.contains("doc_name") && o.get("doc_name").is_string()) opts.doc_name = o.get("doc_name").as_string();
        }
    }
    return json::stringify(trace_rgba(rgba, width, height, opts));
}

std::string EmbroideryAPI::add_inkstitch_text_json(const std::string& font_json,
                                                   const std::string& font_svg,
                                                   const std::string& opts_json) {
    if (!hooks_.svg_doc || !hooks_.has_svg) {
        return json::stringify(make_error("SVG document state is not bound."));
    }

    std::string text;
    float height_mm = 15.0f;
    std::string color_str = "#111827";
    std::string id_prefix = "font_text";
    std::string over_id;
    bool has_x = false, has_y = false;
    float x_mm = 50.0f, y_mm = 50.0f;
    float arc_radius_mm = 0.0f;
    bool replace_doc = false;

    if (!opts_json.empty()) {
        auto parsed = json::parse(opts_json);
        if (parsed.ok && parsed.value.is_object()) {
            const auto& o = parsed.value;
            if (o.contains("text") && o.get("text").is_string()) text = o.get("text").as_string();
            if (o.contains("height_mm")) height_mm = std::clamp(o.get("height_mm").as_float(15.0f), 3.0f, 95.0f);
            if (o.contains("color") && o.get("color").is_string()) color_str = o.get("color").as_string();
            if (o.contains("id_prefix") && o.get("id_prefix").is_string()) id_prefix = o.get("id_prefix").as_string();
            if (o.contains("over_element_id") && o.get("over_element_id").is_string()) over_id = o.get("over_element_id").as_string();
            if (o.contains("x_mm")) { x_mm = o.get("x_mm").as_float(50.0f); has_x = true; }
            if (o.contains("y_mm")) { y_mm = o.get("y_mm").as_float(50.0f); has_y = true; }
            if (o.contains("arc_radius_mm")) arc_radius_mm = std::clamp(o.get("arc_radius_mm").as_float(0.0f), -250.0f, 250.0f);
            if (o.contains("replace_document")) replace_doc = o.get("replace_document").as_bool(false);
        }
    }

    if (text.empty()) {
        return json::stringify(make_error("Missing required 'text' option."));
    }

    ColorRGB color{17, 24, 39};
    ThreadColorEntry matched_thread{};
    if (!parse_hex_color(color_str, color)) {
        if (find_thread_color(color_str, matched_thread)) {
            color = matched_thread.rgb;
        }
    }

    record_mutation_before_edit();

    if (replace_doc || !(*hooks_.has_svg)) {
        const int h_idx = hooks_.hoop_index ? std::clamp(*hooks_.hoop_index, 0, kBrotherHoopCount - 1) : 0;
        const auto& hoop = kBrotherHoops[h_idx];
        hooks_.svg_doc->init_blank(hoop.width_mm, hoop.height_mm, text);
        *hooks_.has_svg = true;
    }

    if (!has_x || !has_y) {
        float cx = 0.5f * hooks_.svg_doc->width_mm;
        float cy = 0.5f * hooks_.svg_doc->height_mm;
        if (!over_id.empty()) {
            for (const auto& el : hooks_.svg_doc->elements) {
                if (el.id == over_id) {
                    StitchBounds b = compute_element_bounds(el);
                    if (b.valid) { cx = b.center_x(); cy = b.center_y(); }
                    break;
                }
            }
        }
        if (!has_x) x_mm = cx;
        if (!has_y) y_mm = cy;
    }

    auto tr = geom::add_inkstitch_font_text(
        *hooks_.svg_doc, font_json, font_svg, text, x_mm, y_mm, height_mm, color, id_prefix, arc_radius_mm);

    if (!tr.ok) {
        return json::stringify(make_error(tr.error));
    }

    restitch_and_notify(replace_doc);

    json::Value out = json::Value::object();
    out["ok"] = true;
    json::Value ids = json::Value::array();
    for (const auto& cid : tr.created_ids) ids.push_back(cid);
    out["created_ids"] = std::move(ids);
    out["width_mm"] = tr.width_mm;
    out["height_mm"] = tr.height_mm;
    out["applied_scale"] = tr.applied_scale;
    out["scale_warning"] = tr.scale_warning;
    out["stats"] = build_compact_stats();
    return json::stringify(out);
}

json::Value EmbroideryAPI::gemini_function_declarations() {
    json::Value decls = json::Value::array();

    decls.push_back(make_tool_decl(
        "get_document_summary",
        "Inspect the loaded embroidery document: hoop size, design dimensions in mm, stitch/jump/color counts, and all element IDs, types, colors, and bounding boxes.",
        json::Value::object()));

    {
        json::Value props = json::Value::object();
        props["id"] = schema_prop("STRING", "Element ID from get_document_summary.");
        decls.push_back(make_tool_decl(
            "get_element_details",
            "Get detailed Ink/Stitch parameters, bounds, and color info for a single element.",
            std::move(props), {"id"}));
    }

    decls.push_back(make_tool_decl(
        "diagnose_design",
        "Run embroidery quality checks (hoop overflow, excessive jump stitches, tight density, missing underlay, tiny elements).",
        json::Value::object()));

    {
        json::Value props = json::Value::object();
        props["ids"] = schema_array_of_strings("Element IDs to update, or ['*'] for all elements.");
        json::Value param_props = json::Value::object();
        param_props["angle_deg"] = schema_prop("NUMBER", "Tatami fill stitch angle in degrees.");
        param_props["row_spacing_mm"] = schema_prop("NUMBER", "Distance between tatami fill rows in mm (default 0.25, smaller = denser).");
        param_props["max_stitch_length_mm"] = schema_prop("NUMBER", "Maximum stitch length in mm (default 3.0).");
        param_props["stagger"] = schema_prop("INTEGER", "Tatami stagger rows (default 4).");
        param_props["expand_mm"] = schema_prop("NUMBER", "Expand/shrink fill boundary in mm (pull comp).");
        param_props["fill_underlay"] = schema_prop("BOOLEAN", "Enable/disable tatami fill underlay.");
        param_props["fill_underlay_row_spacing_mm"] = schema_prop("NUMBER", "Underlay row spacing in mm.");
        param_props["fill_underlay_inset_mm"] = schema_prop("NUMBER", "Underlay inset margin in mm.");
        param_props["running_stitch_length_mm"] = schema_prop("NUMBER", "Running stitch length in mm (default 2.5).");
        param_props["bean_stitch_repeats"] = schema_prop("INTEGER", "Bean/triple stitch repeats (0 = single running, 1 = triple/bean).");
        param_props["zigzag_spacing_mm"] = schema_prop("NUMBER", "Satin column density / zigzag spacing in mm (default 0.4).");
        param_props["pull_compensation_mm"] = schema_prop("NUMBER", "Satin column pull compensation in mm.");
        param_props["ties"] = schema_prop("INTEGER", "Lock stitches: 0=both, 1=before, 2=after, 3=neither.");
        param_props["trim_after"] = schema_prop("BOOLEAN", "Emit thread trim after element.");

        json::Value params_obj = json::Value::object();
        params_obj["type"] = "OBJECT";
        params_obj["description"] = "One or more Ink/Stitch parameters to update.";
        params_obj["properties"] = std::move(param_props);
        props["params"] = std::move(params_obj);

        decls.push_back(make_tool_decl(
            "set_stitch_params",
            "Update Ink/Stitch stitch parameters (density, angle, underlay, pull comp, stitch length, etc.) on one or more elements and re-stitch live.",
            std::move(props), {"ids", "params"}));
    }

    {
        json::Value props = json::Value::object();
        props["ids"] = schema_array_of_strings("Element IDs to recolor, or ['*'] for all.");
        props["color"] = schema_prop("STRING", "Hex color (e.g. '#ec0000') or Brother thread name/code (e.g. 'Red', '800', 'Royal Purple').");
        props["snap_to_brother"] = schema_prop("BOOLEAN", "If true, snap hex colors to the nearest Brother PEC thread palette color.");
        decls.push_back(make_tool_decl(
            "set_thread_color",
            "Change the thread color of one or more elements using hex or a Brother thread name/catalog code.",
            std::move(props), {"ids", "color"}));
    }

    {
        json::Value props = json::Value::object();
        props["ids"] = schema_array_of_strings("Element IDs to convert.");
        props["type"] = schema_prop("STRING", "Target stitch type: 'fill', 'satin', 'running', or 'bean'.");
        decls.push_back(make_tool_decl(
            "set_stitch_type",
            "Convert elements between tatami fill, satin column, running stitch, and bean/triple stitch.",
            std::move(props), {"ids", "type"}));
    }

    {
        json::Value props = json::Value::object();
        props["ordered_ids"] = schema_array_of_strings("Element IDs in the desired stitch-out order.");
        decls.push_back(make_tool_decl(
            "reorder_elements",
            "Reorder the stitch-out sequence of elements in the design.",
            std::move(props), {"ordered_ids"}));
    }

    {
        json::Value props = json::Value::object();
        props["preset"] = schema_prop("STRING", "Brother hoop preset: '4x4' (100x100 mm), '5x7' (130x180 mm), '6x10' (160x260 mm), or '8x12' (200x300 mm).");
        decls.push_back(make_tool_decl(
            "set_hoop",
            "Switch the active Brother embroidery hoop overlay and re-check hoop bounds.",
            std::move(props), {"preset"}));
    }

    {
        json::Value props = json::Value::object();
        props["id"] = schema_prop("STRING", "Existing element ID to reshape (from get_document_summary).");
        props["svg_d"] = schema_prop("STRING", "New SVG path 'd' attribute string in physical millimeters (M/L/H/V/C/S/Q/T/A/Z). Use the element's bounds_mm to position the new shape in the same region.");
        decls.push_back(make_tool_decl(
            "replace_element_path",
            "Replace an existing element's vector shape with a new SVG path in mm (e.g. turn a star into a cross) while preserving its thread color, layer, stitch order, and inkstitch parameters.",
            std::move(props), {"id", "svg_d"}));
    }

    {
        json::Value props = json::Value::object();
        props["svg_d"] = schema_prop("STRING", "SVG path 'd' string in physical millimeters (M/L/H/V/C/S/Q/T/A/Z).");
        props["stitch_type"] = schema_prop("STRING", "Stitch type: 'fill' (default), 'satin', 'running', or 'bean'.");
        props["color"] = schema_prop("STRING", "Hex color (#RRGGBB) or Brother thread name/code (e.g. 'Red', '800', 'Royal Purple').");
        props["id"] = schema_prop("STRING", "Optional descriptive element ID (e.g. 'cross_fill').");
        decls.push_back(make_tool_decl(
            "add_path",
            "Create a new vector embroidery element from an SVG path in millimeters. Works on existing documents or starts a new blank design if none is loaded.",
            std::move(props), {"svg_d"}));
    }

    {
        json::Value props = json::Value::object();
        props["ids"] = schema_array_of_strings("Element IDs to delete.");
        decls.push_back(make_tool_decl(
            "delete_elements",
            "Delete one or more elements from the embroidery document.",
            std::move(props), {"ids"}));
    }

    {
        json::Value props = json::Value::object();
        props["ids"] = schema_array_of_strings("Element IDs to transform, or ['*'] for all elements.");
        props["translate_x_mm"] = schema_prop("NUMBER", "Horizontal translation in mm (+right, -left).");
        props["translate_y_mm"] = schema_prop("NUMBER", "Vertical translation in mm (+down, -up).");
        props["scale"] = schema_prop("NUMBER", "Uniform scale factor around the group center (e.g. 0.8 shrinks by 20%, 1.2 grows by 20%).");
        props["scale_x"] = schema_prop("NUMBER", "Optional X-axis scale factor (overrides scale on X).");
        props["scale_y"] = schema_prop("NUMBER", "Optional Y-axis scale factor (overrides scale on Y).");
        props["rotate_deg"] = schema_prop("NUMBER", "Clockwise rotation in degrees around the group center.");
        decls.push_back(make_tool_decl(
            "transform_elements",
            "Move, scale, and/or rotate one or more elements in physical millimeters while preserving stitch density.",
            std::move(props), {"ids"}));
    }

    {
        json::Value props = json::Value::object();
        props["text"] = schema_prop("STRING", "Text string to embroider (A-Z, a-z, 0-9, punctuation).");
        props["over_element_id"] = schema_prop("STRING", "Optional element ID to center the text directly on top of (e.g. 'star_fill').");
        props["x_mm"] = schema_prop("NUMBER", "Optional horizontal center in mm (defaults to over_element_id or design center).");
        props["y_mm"] = schema_prop("NUMBER", "Optional vertical center in mm (defaults to over_element_id or design center).");
        props["height_mm"] = schema_prop("NUMBER", "Cap height in mm (default 14.0; use 8-18 mm for bean/running, 16-35 mm for bold fill).");
        props["stitch_type"] = schema_prop("STRING", "'bean' (default crisp triple stitch), 'fill' (bold inflated block fill), or 'running'.");
        props["color"] = schema_prop("STRING", "Hex color (#RRGGBB) or Brother thread name/code (e.g. 'Orange', 'White', 'Red', '800').");
        props["letter_spacing"] = schema_prop("NUMBER", "Optional spacing ratio between letters (default 0.25).");
        props["id"] = schema_prop("STRING", "Optional element ID.");
        decls.push_back(make_tool_decl(
            "add_text",
            "Add crisp, machine-embroiderable lettering layered on top of the design. ALWAYS use add_text instead of hand-drawing letters with add_path.",
            std::move(props), {"text"}));
    }

    {
        json::Value props = json::Value::object();
        props["shape"] = schema_prop("STRING", "Shape name: 'star', 'cross', 'heart', 'circle', 'ellipse', 'rect', 'rounded_rect', 'diamond', 'triangle', 'hexagon', or 'polygon'.");
        props["replace_id"] = schema_prop("STRING", "Optional existing element ID to replace in-place (preserves position, size, color, layer, and stitch params—ideal for e.g. turning a star into a cross).");
        props["x_mm"] = schema_prop("NUMBER", "Center X in mm.");
        props["y_mm"] = schema_prop("NUMBER", "Center Y in mm.");
        props["width_mm"] = schema_prop("NUMBER", "Width in mm.");
        props["height_mm"] = schema_prop("NUMBER", "Height in mm.");
        props["points"] = schema_prop("INTEGER", "Number of points/sides for 'star' or 'polygon' (default 5).");
        props["stitch_type"] = schema_prop("STRING", "'fill' (default), 'running', or 'bean'.");
        props["color"] = schema_prop("STRING", "Hex color or Brother thread name/code.");
        props["id"] = schema_prop("STRING", "Optional element ID.");
        decls.push_back(make_tool_decl(
            "add_shape",
            "Create a mathematically exact geometric embroidery shape, or replace an existing element's shape in-place via replace_id. Prefer add_shape over add_path for standard shapes.",
            std::move(props), {"shape"}));
    }

    {
        json::Value props = json::Value::object();
        props["preset"] = schema_prop("STRING", "Optional hoop preset to switch to: '4x4', '5x7', '6x10', or '8x12'. Uses active hoop if omitted.");
        props["margin_mm"] = schema_prop("NUMBER", "Safety margin inside hoop edges in mm (default 5.0).");
        props["allow_upscale"] = schema_prop("BOOLEAN", "If true, also scale up smaller designs to fill the hoop (default false).");
        decls.push_back(make_tool_decl(
            "fit_to_hoop",
            "Center and uniformly scale the entire design to fit cleanly within the active or specified Brother hoop.",
            std::move(props)));
    }

    {
        json::Value props = json::Value::object();
        props["target_id"] = schema_prop("STRING", "Element ID to modify.");
        props["clip_id"] = schema_prop("STRING", "Element ID used as the boolean clipper.");
        props["op"] = schema_prop("STRING", "Boolean operation: 'union', 'difference', 'intersection', or 'xor'.");
        props["delete_clip"] = schema_prop("BOOLEAN", "If true, delete clip_id after applying the boolean op (default false).");
        decls.push_back(make_tool_decl(
            "boolean_op",
            "Perform exact Clipper2 boolean geometry (union/difference/intersection/xor) between two elements, e.g. removing hidden fill underneath an overlapping shape.",
            std::move(props), {"target_id", "clip_id", "op"}));
    }

    {
        json::Value props = json::Value::object();
        props["id"] = schema_prop("STRING", "Source element ID to offset.");
        props["distance_mm"] = schema_prop("NUMBER", "Offset distance in mm (positive = outset, negative = inset; default 1.5).");
        props["stitch_type"] = schema_prop("STRING", "'bean' (default), 'running', or 'fill'.");
        props["color"] = schema_prop("STRING", "Optional hex or Brother thread color (defaults to source color).");
        props["new_id"] = schema_prop("STRING", "Optional ID for the new offset element.");
        decls.push_back(make_tool_decl(
            "offset_element",
            "Create an inset or outset vector contour around an existing element using Clipper2.",
            std::move(props), {"id"}));
    }

    {
        json::Value props = json::Value::object();
        props["target_ids"] = schema_array_of_strings("Element IDs to enclose with a border, or ['*'] for the entire design.");
        props["style"] = schema_prop("STRING", "'satin' (default dual-rail satin patch border), 'bean', or 'running'.");
        props["width_mm"] = schema_prop("NUMBER", "Satin border width in mm (default 3.0, range 1.2-7.0).");
        props["offset_mm"] = schema_prop("NUMBER", "Outward gap from the design boundary in mm (default 1.5).");
        props["color"] = schema_prop("STRING", "Hex color or Brother thread name/code (default Black).");
        props["id"] = schema_prop("STRING", "Optional element ID.");
        decls.push_back(make_tool_decl(
            "add_border",
            "Add a clean satin, bean, or running patch border around selected elements or the entire design.",
            std::move(props)));
    }

    {
        json::Value props = json::Value::object();
        props["keep_color_blocks"] = schema_prop("BOOLEAN", "Group identical thread colors together to minimize spool changes (default true).");
        decls.push_back(make_tool_decl(
            "optimize_stitch_order",
            "Reorder elements by color block and nearest-neighbor proximity to minimize jump stitches and thread trims.",
            std::move(props)));
    }

    decls.push_back(make_tool_decl("undo", "Undo the last embroidery edit transaction.", json::Value::object()));
    decls.push_back(make_tool_decl("redo", "Redo the last undone edit transaction.", json::Value::object()));

    return decls;
}

std::string EmbroideryAPI::gemini_function_declarations_json() {
    return json::stringify(gemini_function_declarations());
}

} // namespace eatstitch
