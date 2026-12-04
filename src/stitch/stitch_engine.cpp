#include "eatstitch/stitch/stitch_engine.hpp"
#include "eatstitch/io/brother_palette.hpp"

#include <clipper2/clipper.h>

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <limits>
#include <map>
#include <vector>

namespace eatstitch {

namespace {

constexpr double kClipperScale = 1000.0; // 0.001 mm integer precision
constexpr double kPi = 3.14159265358979323846;
constexpr double kCollapseLenMm = 3.0;   // Ink/Stitch default collapse_len_mm

struct Pt {
    double x = 0.0;
    double y = 0.0;
};

double dist_pt(Pt a, Pt b) {
    return std::hypot(b.x - a.x, b.y - a.y);
}

Pt rotate_pt(Pt p, double cos_a, double sin_a) {
    return {p.x * cos_a - p.y * sin_a, p.x * sin_a + p.y * cos_a};
}

bool is_point_in_region(const Clipper2Lib::Paths64& region, Pt p) {
    Clipper2Lib::Point64 ip(static_cast<int64_t>(std::llround(p.x * kClipperScale)),
                            static_cast<int64_t>(std::llround(p.y * kClipperScale)));
    bool inside = false;
    for (const auto& poly : region) {
        if (poly.size() < 3) continue;
        auto res = Clipper2Lib::PointInPolygon(ip, poly);
        if (res != Clipper2Lib::PointInPolygonResult::IsOutside) {
            // Even-odd toggle across simplified Union contours & holes
            inside = !inside;
        }
    }
    return inside;
}

bool can_underpath_straight(const Clipper2Lib::Paths64& region, Pt a, Pt b) {
    if (region.empty()) return false;
    double d = dist_pt(a, b);
    if (d < 0.2) return true;
    int samples = std::clamp(static_cast<int>(std::ceil(d / 0.5)), 2, 128);
    for (int i = 1; i < samples; ++i) {
        double t = static_cast<double>(i) / static_cast<double>(samples);
        Pt m{a.x + (b.x - a.x) * t, a.y + (b.y - a.y) * t};
        if (!is_point_in_region(region, m)) return false;
    }
    return true;
}

void emit_lock_stitches(std::vector<StitchPoint>& out, Pt p, Pt dir_target) {
    double d = dist_pt(p, dir_target);
    double dx = (d > 1e-4) ? ((dir_target.x - p.x) / d) * 0.45 : 0.45;
    double dy = (d > 1e-4) ? ((dir_target.y - p.y) / d) * 0.45 : 0.0;
    out.push_back({static_cast<float>(p.x), static_cast<float>(p.y), StitchOp::Stitch});
    out.push_back({static_cast<float>(p.x + dx), static_cast<float>(p.y + dy), StitchOp::Stitch});
    out.push_back({static_cast<float>(p.x), static_cast<float>(p.y), StitchOp::Stitch});
}

void emit_running_segment(std::vector<StitchPoint>& out, Pt a, Pt b, double max_len, int bean_repeats = 0) {
    double d = dist_pt(a, b);
    if (d < 0.08) return;
    int steps = std::max(1, static_cast<int>(std::ceil(d / std::max(0.4, max_len))));
    Pt prev = a;
    for (int i = 1; i <= steps; ++i) {
        double t = static_cast<double>(i) / static_cast<double>(steps);
        Pt cur{a.x + (b.x - a.x) * t, a.y + (b.y - a.y) * t};
        out.push_back({static_cast<float>(cur.x), static_cast<float>(cur.y), StitchOp::Stitch});
        for (int r = 0; r < bean_repeats; ++r) {
            out.push_back({static_cast<float>(prev.x), static_cast<float>(prev.y), StitchOp::Stitch});
            out.push_back({static_cast<float>(cur.x), static_cast<float>(cur.y), StitchOp::Stitch});
        }
        prev = cur;
    }
}

// Ink/Stitch-style transition between two stitch points within the same color block:
// 1. Short move (<= collapse_len_mm): running stitch (no jump/trim)
// 2. Move staying inside the fill region: hidden underpath running stitch
// 3. Disconnected jump across empty fabric: lock-out ties -> TRIM -> lock-in ties
void emit_smart_transition(std::vector<StitchPoint>& out,
                           const Clipper2Lib::Paths64& region,
                           Pt from, Pt to, Pt next_dir_target,
                           bool allow_ties) {
    double d = dist_pt(from, to);
    if (d < 0.15) return;

    if (d <= kCollapseLenMm) {
        emit_running_segment(out, from, to, 2.5);
        return;
    }

    if (can_underpath_straight(region, from, to)) {
        emit_running_segment(out, from, to, 2.5);
        return;
    }

    // Disconnected jump: tie off, emit Brother TRIM, jump to destination, tie in
    if (allow_ties) {
        emit_lock_stitches(out, from, to);
    }
    out.push_back({static_cast<float>(to.x), static_cast<float>(to.y), StitchOp::Trim});
    if (allow_ties) {
        emit_lock_stitches(out, to, next_dir_target);
    } else {
        out.push_back({static_cast<float>(to.x), static_cast<float>(to.y), StitchOp::Stitch});
    }
}

struct ScanSegment {
    double x0 = 0.0;
    double x1 = 0.0;
    double y = 0.0;
    int row_idx = 0;
    bool grouped = false;
};

struct Strip {
    std::vector<ScanSegment> segs;
    bool visited = false;
};

struct PenState {
    bool has_pen = false;
    Pt pos{0.0, 0.0};
};

void emit_tatami_pass(const Clipper2Lib::Paths64& region,
                      double angle_deg,
                      double row_spacing_mm,
                      double max_stitch_len_mm,
                      int stagger,
                      bool with_ties,
                      PenState& pen,
                      std::vector<StitchPoint>& out) {
    if (region.empty()) return;

    const double rad = -angle_deg * kPi / 180.0;
    const double cs = std::cos(rad);
    const double sn = std::sin(rad);
    const double inv_cs = std::cos(-rad);
    const double inv_sn = std::sin(-rad);

    // Rotate region into horizontal scanline space
    Clipper2Lib::Paths64 rot_region;
    rot_region.reserve(region.size());
    int64_t min_x = std::numeric_limits<int64_t>::max();
    int64_t max_x = std::numeric_limits<int64_t>::lowest();
    int64_t min_y = std::numeric_limits<int64_t>::max();
    int64_t max_y = std::numeric_limits<int64_t>::lowest();

    for (const auto& path : region) {
        if (path.size() < 3) continue;
        Clipper2Lib::Path64 rp;
        rp.reserve(path.size());
        for (const auto& pt : path) {
            double mx = static_cast<double>(pt.x) / kClipperScale;
            double my = static_cast<double>(pt.y) / kClipperScale;
            Pt r = rotate_pt({mx, my}, cs, sn);
            int64_t rx = static_cast<int64_t>(std::llround(r.x * kClipperScale));
            int64_t ry = static_cast<int64_t>(std::llround(r.y * kClipperScale));
            rp.emplace_back(rx, ry);
            min_x = std::min(min_x, rx);
            max_x = std::max(max_x, rx);
            min_y = std::min(min_y, ry);
            max_y = std::max(max_y, ry);
        }
        rot_region.push_back(std::move(rp));
    }
    if (rot_region.empty() || max_y <= min_y || max_x <= min_x) return;

    int64_t step_y = std::max<int64_t>(100, static_cast<int64_t>(std::llround(row_spacing_mm * kClipperScale)));
    int64_t pad_x = static_cast<int64_t>(2.0 * kClipperScale);

    // Build open horizontal scanlines
    Clipper2Lib::Paths64 scanlines;
    int64_t est_rows = (max_y - min_y) / step_y + 2;
    scanlines.reserve(static_cast<size_t>(std::max<int64_t>(1, est_rows)));

    for (int64_t y = min_y + step_y / 2; y < max_y; y += step_y) {
        Clipper2Lib::Path64 line;
        line.emplace_back(min_x - pad_x, y);
        line.emplace_back(max_x + pad_x, y);
        scanlines.push_back(std::move(line));
    }
    if (scanlines.empty()) return;

    // Clip open scanlines against the polygon region
    Clipper2Lib::Clipper64 clipper;
    clipper.AddOpenSubject(scanlines);
    clipper.AddClip(rot_region);
    Clipper2Lib::Paths64 closed_dummy;
    Clipper2Lib::Paths64 clipped_lines;
    clipper.Execute(Clipper2Lib::ClipType::Intersection, Clipper2Lib::FillRule::NonZero, closed_dummy, clipped_lines);
    if (clipped_lines.empty()) return;

    // Group clipped segments by row index
    std::map<int, std::vector<ScanSegment>> rows;
    for (const auto& seg : clipped_lines) {
        if (seg.size() < 2) continue;
        double x0 = static_cast<double>(seg.front().x) / kClipperScale;
        double x1 = static_cast<double>(seg.back().x) / kClipperScale;
        double y = static_cast<double>(seg.front().y) / kClipperScale;
        if (x0 > x1) std::swap(x0, x1);
        if (x1 - x0 < 0.15) continue;
        int r_idx = static_cast<int>(std::llround(static_cast<double>(seg.front().y - min_y) / static_cast<double>(step_y)));
        rows[r_idx].push_back({x0, x1, y, r_idx, false});
    }

    std::vector<int> row_keys;
    row_keys.reserve(rows.size());
    for (auto& kv : rows) {
        std::sort(kv.second.begin(), kv.second.end(), [](const ScanSegment& a, const ScanSegment& b) {
            return a.x0 < b.x0;
        });
        row_keys.push_back(kv.first);
    }

    // Partition segments into maximal connected vertical strips
    std::vector<Strip> strips;
    for (size_t ri = 0; ri < row_keys.size(); ++ri) {
        auto& row_segs = rows[row_keys[ri]];
        for (size_t si = 0; si < row_segs.size(); ++si) {
            if (row_segs[si].grouped) continue;
            Strip strip;
            size_t cur_ri = ri;
            size_t cur_si = si;
            while (true) {
                ScanSegment& seg = rows[row_keys[cur_ri]][cur_si];
                seg.grouped = true;
                strip.segs.push_back(seg);

                if (cur_ri + 1 >= row_keys.size()) break;
                if (row_keys[cur_ri + 1] != row_keys[cur_ri] + 1) break;

                auto& next_row = rows[row_keys[cur_ri + 1]];
                int best_next = -1;
                double best_overlap = 0.0;
                for (size_t ni = 0; ni < next_row.size(); ++ni) {
                    if (next_row[ni].grouped) continue;
                    double ov = std::min(seg.x1, next_row[ni].x1) - std::max(seg.x0, next_row[ni].x0);
                    if (ov > best_overlap) {
                        best_overlap = ov;
                        best_next = static_cast<int>(ni);
                    }
                }
                if (best_next < 0) break;
                cur_ri += 1;
                cur_si = static_cast<size_t>(best_next);
            }
            strips.push_back(std::move(strip));
        }
    }

    const double stitch_len = std::max(0.6, max_stitch_len_mm);
    const int stag = std::max(1, stagger);

    auto stitch_one_segment = [&](const ScanSegment& seg, bool left_to_right, bool is_first_in_strip) {
        double sx = left_to_right ? seg.x0 : seg.x1;
        double ex = left_to_right ? seg.x1 : seg.x0;
        Pt start_w = rotate_pt({sx, seg.y}, inv_cs, inv_sn);
        Pt end_w = rotate_pt({ex, seg.y}, inv_cs, inv_sn);

        if (!pen.has_pen) {
            out.push_back({static_cast<float>(start_w.x), static_cast<float>(start_w.y), StitchOp::Jump});
            if (with_ties) emit_lock_stitches(out, start_w, end_w);
            else out.push_back({static_cast<float>(start_w.x), static_cast<float>(start_w.y), StitchOp::Stitch});
        } else if (is_first_in_strip) {
            emit_smart_transition(out, region, pen.pos, start_w, end_w, with_ties);
        } else {
            out.push_back({static_cast<float>(start_w.x), static_cast<float>(start_w.y), StitchOp::Stitch});
        }

        double offset = (static_cast<double>(std::abs(seg.row_idx) % stag) / static_cast<double>(stag)) * stitch_len;
        if (left_to_right) {
            double first_x = std::floor((seg.x0 - offset) / stitch_len) * stitch_len + offset;
            while (first_x <= seg.x0 + 0.35) first_x += stitch_len;
            for (double x = first_x; x < seg.x1 - 0.35; x += stitch_len) {
                Pt pw = rotate_pt({x, seg.y}, inv_cs, inv_sn);
                out.push_back({static_cast<float>(pw.x), static_cast<float>(pw.y), StitchOp::Stitch});
            }
        } else {
            double first_x = std::ceil((seg.x1 - offset) / stitch_len) * stitch_len + offset;
            while (first_x >= seg.x1 - 0.35) first_x -= stitch_len;
            for (double x = first_x; x > seg.x0 + 0.35; x -= stitch_len) {
                Pt pw = rotate_pt({x, seg.y}, inv_cs, inv_sn);
                out.push_back({static_cast<float>(pw.x), static_cast<float>(pw.y), StitchOp::Stitch});
            }
        }

        out.push_back({static_cast<float>(end_w.x), static_cast<float>(end_w.y), StitchOp::Stitch});
        pen.pos = end_w;
        pen.has_pen = true;
    };

    // Visit strips in nearest-endpoint order (checking top/bottom x left/right)
    for (size_t visited_count = 0; visited_count < strips.size(); ++visited_count) {
        size_t best_idx = 0;
        bool best_reverse_rows = false;
        bool best_start_ltr = true;
        double best_dist = std::numeric_limits<double>::max();

        for (size_t i = 0; i < strips.size(); ++i) {
            if (strips[i].visited) continue;
            if (!pen.has_pen) {
                best_idx = i;
                best_reverse_rows = false;
                best_start_ltr = true;
                break;
            }
            const ScanSegment& top_s = strips[i].segs.front();
            const ScanSegment& bot_s = strips[i].segs.back();
            Pt cands[4] = {
                rotate_pt({top_s.x0, top_s.y}, inv_cs, inv_sn),
                rotate_pt({top_s.x1, top_s.y}, inv_cs, inv_sn),
                rotate_pt({bot_s.x0, bot_s.y}, inv_cs, inv_sn),
                rotate_pt({bot_s.x1, bot_s.y}, inv_cs, inv_sn),
            };
            bool rev_flags[4] = {false, false, true, true};
            bool ltr_flags[4] = {true, false, true, false};

            for (int c = 0; c < 4; ++c) {
                double d = dist_pt(pen.pos, cands[c]);
                if (d < best_dist) {
                    best_dist = d;
                    best_idx = i;
                    best_reverse_rows = rev_flags[c];
                    best_start_ltr = ltr_flags[c];
                }
            }
        }

        Strip& st = strips[best_idx];
        st.visited = true;
        bool ltr = best_start_ltr;

        if (!best_reverse_rows) {
            for (size_t k = 0; k < st.segs.size(); ++k) {
                stitch_one_segment(st.segs[k], ltr, k == 0);
                ltr = !ltr;
            }
        } else {
            for (size_t k = st.segs.size(); k-- > 0;) {
                stitch_one_segment(st.segs[k], ltr, k == st.segs.size() - 1);
                ltr = !ltr;
            }
        }
    }
}

void generate_fill_element(const EmbroideryElement& elem, const EmbroideryParams& p,
                           PenState& pen, std::vector<StitchPoint>& out) {
    Clipper2Lib::Paths64 raw_paths;
    raw_paths.reserve(elem.subpaths.size());
    for (const auto& sp : elem.subpaths) {
        if (sp.points.size() < 3) continue;
        Clipper2Lib::Path64 cp;
        cp.reserve(sp.points.size());
        for (const auto& pt : sp.points) {
            cp.emplace_back(static_cast<int64_t>(std::llround(pt.x * kClipperScale)),
                            static_cast<int64_t>(std::llround(pt.y * kClipperScale)));
        }
        raw_paths.push_back(std::move(cp));
    }
    if (raw_paths.empty()) return;

    auto fill_rule = elem.fill_even_odd ? Clipper2Lib::FillRule::EvenOdd : Clipper2Lib::FillRule::NonZero;
    Clipper2Lib::Paths64 region = Clipper2Lib::Union(raw_paths, fill_rule);
    if (region.empty()) return;

    if (std::abs(p.expand_mm) > 0.01f) {
        region = Clipper2Lib::InflatePaths(region, static_cast<double>(p.expand_mm) * kClipperScale,
                                           Clipper2Lib::JoinType::Round, Clipper2Lib::EndType::Polygon);
        if (region.empty()) return;
    }

    const bool allow_ties = (p.ties == 0 || p.ties == 1 || p.ties == 2);

    // 1. Optional Ink/Stitch-style fill underlay (inset contour + perpendicular coarse tatami)
    if (p.fill_underlay) {
        double inset = -std::max(0.15, static_cast<double>(p.fill_underlay_inset_mm)) * kClipperScale;
        Clipper2Lib::Paths64 underlay_region = Clipper2Lib::InflatePaths(
            region, inset, Clipper2Lib::JoinType::Miter, Clipper2Lib::EndType::Polygon);

        // Contour walk on inset rings, starting at vertex nearest to current pen
        for (const auto& ring : underlay_region) {
            if (ring.size() < 3) continue;
            size_t start_vi = 0;
            if (pen.has_pen) {
                double best_d = std::numeric_limits<double>::max();
                for (size_t i = 0; i < ring.size(); ++i) {
                    Pt v{static_cast<double>(ring[i].x) / kClipperScale, static_cast<double>(ring[i].y) / kClipperScale};
                    double d = dist_pt(pen.pos, v);
                    if (d < best_d) { best_d = d; start_vi = i; }
                }
            }

            Pt p0{static_cast<double>(ring[start_vi].x) / kClipperScale,
                  static_cast<double>(ring[start_vi].y) / kClipperScale};
            Pt p1{static_cast<double>(ring[(start_vi + 1) % ring.size()].x) / kClipperScale,
                  static_cast<double>(ring[(start_vi + 1) % ring.size()].y) / kClipperScale};

            if (!pen.has_pen) {
                out.push_back({static_cast<float>(p0.x), static_cast<float>(p0.y), StitchOp::Jump});
                if (allow_ties) emit_lock_stitches(out, p0, p1);
                else out.push_back({static_cast<float>(p0.x), static_cast<float>(p0.y), StitchOp::Stitch});
            } else {
                emit_smart_transition(out, region, pen.pos, p0, p1, allow_ties);
            }

            Pt prev = p0;
            for (size_t i = 1; i <= ring.size(); ++i) {
                const auto& c = ring[(start_vi + i) % ring.size()];
                Pt cur{static_cast<double>(c.x) / kClipperScale, static_cast<double>(c.y) / kClipperScale};
                emit_running_segment(out, prev, cur, std::max(1.0, static_cast<double>(p.fill_underlay_max_stitch_length_mm)));
                prev = cur;
            }
            pen.pos = prev;
            pen.has_pen = true;
        }

        // Perpendicular coarse tatami underlay
        if (!underlay_region.empty()) {
            emit_tatami_pass(underlay_region,
                             static_cast<double>(p.angle_deg) + 90.0,
                             std::max(0.8, static_cast<double>(p.fill_underlay_row_spacing_mm)),
                             std::max(1.0, static_cast<double>(p.fill_underlay_max_stitch_length_mm)),
                             2, allow_ties, pen, out);
        }
    }

    // 2. Main top tatami fill
    emit_tatami_pass(region,
                     static_cast<double>(p.angle_deg),
                     std::clamp(static_cast<double>(p.row_spacing_mm), 0.15, 5.0),
                     std::clamp(static_cast<double>(p.max_stitch_length_mm), 0.8, 12.0),
                     std::max(1, p.stagger),
                     allow_ties, pen, out);
}

void generate_running_element(const EmbroideryElement& elem, const EmbroideryParams& p,
                              PenState& pen, std::vector<StitchPoint>& out) {
    double max_len = std::clamp(static_cast<double>(p.running_stitch_length_mm), 0.5, 10.0);
    const bool allow_ties = (p.ties == 0 || p.ties == 1 || p.ties == 2);
    Clipper2Lib::Paths64 empty_region;

    for (const auto& sp : elem.subpaths) {
        if (sp.points.size() < 2) continue;
        Pt p0{sp.points[0].x, sp.points[0].y};
        Pt p1{sp.points[1].x, sp.points[1].y};
        if (!pen.has_pen) {
            out.push_back({static_cast<float>(p0.x), static_cast<float>(p0.y), StitchOp::Jump});
            if (allow_ties) emit_lock_stitches(out, p0, p1);
            else out.push_back({static_cast<float>(p0.x), static_cast<float>(p0.y), StitchOp::Stitch});
        } else {
            emit_smart_transition(out, empty_region, pen.pos, p0, p1, allow_ties);
        }
        Pt prev = p0;
        for (size_t i = 1; i < sp.points.size(); ++i) {
            Pt cur{sp.points[i].x, sp.points[i].y};
            emit_running_segment(out, prev, cur, max_len, p.bean_stitch_repeats);
            prev = cur;
        }
        if (sp.closed) {
            emit_running_segment(out, prev, p0, max_len, p.bean_stitch_repeats);
            prev = p0;
        }
        pen.pos = prev;
        pen.has_pen = true;
    }
}

double polyline_length(const Polyline& pl) {
    double len = 0.0;
    for (size_t i = 1; i < pl.points.size(); ++i) {
        len += std::hypot(pl.points[i].x - pl.points[i - 1].x, pl.points[i].y - pl.points[i - 1].y);
    }
    return len;
}

Pt sample_polyline(const Polyline& pl, double frac) {
    double total = polyline_length(pl);
    if (total < 1e-6 || pl.points.empty()) {
        return pl.points.empty() ? Pt{} : Pt{pl.points[0].x, pl.points[0].y};
    }
    double target = std::clamp(frac, 0.0, 1.0) * total;
    double acc = 0.0;
    for (size_t i = 1; i < pl.points.size(); ++i) {
        double seg = std::hypot(pl.points[i].x - pl.points[i - 1].x, pl.points[i].y - pl.points[i - 1].y);
        if (acc + seg >= target && seg > 1e-6) {
            double t = (target - acc) / seg;
            return {
                pl.points[i - 1].x + (pl.points[i].x - pl.points[i - 1].x) * t,
                pl.points[i - 1].y + (pl.points[i].y - pl.points[i - 1].y) * t
            };
        }
        acc += seg;
    }
    return {pl.points.back().x, pl.points.back().y};
}

void generate_satin_element(const EmbroideryElement& elem, const EmbroideryParams& p,
                            PenState& pen, std::vector<StitchPoint>& out) {
    if (elem.subpaths.size() < 2) {
        generate_running_element(elem, p, pen, out);
        return;
    }

    std::vector<size_t> idx(elem.subpaths.size());
    for (size_t i = 0; i < idx.size(); ++i) idx[i] = i;
    std::sort(idx.begin(), idx.end(), [&](size_t a, size_t b) {
        return polyline_length(elem.subpaths[a]) > polyline_length(elem.subpaths[b]);
    });

    const Polyline& rail_a = elem.subpaths[idx[0]];
    const Polyline& rail_b = elem.subpaths[idx[1]];
    double avg_len = 0.5 * (polyline_length(rail_a) + polyline_length(rail_b));
    double spacing = std::clamp(static_cast<double>(p.zigzag_spacing_mm), 0.2, 2.0);
    int steps = std::max(4, static_cast<int>(std::ceil(avg_len / (spacing * 0.5))));

    bool reverse_b = false;
    Pt a0{rail_a.points.front().x, rail_a.points.front().y};
    Pt b0{rail_b.points.front().x, rail_b.points.front().y};
    Pt b1{rail_b.points.back().x, rail_b.points.back().y};
    if (dist_pt(a0, b1) < dist_pt(a0, b0)) reverse_b = true;

    const bool allow_ties = (p.ties == 0 || p.ties == 1 || p.ties == 2);
    Clipper2Lib::Paths64 empty_region;

    for (int i = 0; i <= steps; ++i) {
        double u = static_cast<double>(i) / static_cast<double>(steps);
        Pt pa = sample_polyline(rail_a, u);
        Pt pb = sample_polyline(rail_b, reverse_b ? (1.0 - u) : u);

        if (std::abs(p.pull_compensation_mm) > 0.01f) {
            double d = dist_pt(pa, pb);
            if (d > 1e-4) {
                double nx = (pb.x - pa.x) / d;
                double ny = (pb.y - pa.y) / d;
                pa.x -= nx * p.pull_compensation_mm;
                pa.y -= ny * p.pull_compensation_mm;
                pb.x += nx * p.pull_compensation_mm;
                pb.y += ny * p.pull_compensation_mm;
            }
        }

        Pt target = (i % 2 == 0) ? pa : pb;
        if (i == 0) {
            if (!pen.has_pen) {
                out.push_back({static_cast<float>(target.x), static_cast<float>(target.y), StitchOp::Jump});
                if (allow_ties) emit_lock_stitches(out, target, pb);
                else out.push_back({static_cast<float>(target.x), static_cast<float>(target.y), StitchOp::Stitch});
            } else {
                emit_smart_transition(out, empty_region, pen.pos, target, pb, allow_ties);
            }
        } else {
            out.push_back({static_cast<float>(target.x), static_cast<float>(target.y), StitchOp::Stitch});
        }
        pen.pos = target;
        pen.has_pen = true;
    }
}

} // namespace

StitchPlan generate_stitch_plan(const SvgDocument& doc, const StitchEngineOverrides& overrides) {
    StitchPlan plan;
    plan.name = doc.name;

    PenState pen;
    uint8_t last_brother_idx = 0;

    for (const auto& elem : doc.elements) {
        EmbroideryParams p = elem.params;
        if (overrides.enabled && elem.kind == ElementKind::Fill) {
            p.row_spacing_mm = overrides.row_spacing_mm;
            p.angle_deg = overrides.angle_deg;
            p.max_stitch_length_mm = overrides.max_stitch_length_mm;
            p.fill_underlay = overrides.fill_underlay;
        }

        ColorRGB rgb = (elem.kind == ElementKind::Fill) ? elem.fill_color : elem.stroke_color;
        uint8_t b_idx = nearest_brother_palette_index(rgb);

        bool same_color_block = (!plan.blocks.empty() && last_brother_idx == b_idx);
        if (!same_color_block) {
            // Tie off previous color block before spool change
            if (!plan.blocks.empty() && pen.has_pen) {
                emit_lock_stitches(plan.blocks.back().stitches, pen.pos, {pen.pos.x + 0.45, pen.pos.y});
            }
            pen = PenState{};
        }

        std::vector<StitchPoint> elem_stitches;
        if (elem.kind == ElementKind::SatinColumn) {
            generate_satin_element(elem, p, pen, elem_stitches);
        } else if (elem.kind == ElementKind::Fill) {
            generate_fill_element(elem, p, pen, elem_stitches);
        } else {
            generate_running_element(elem, p, pen, elem_stitches);
        }

        if (elem_stitches.empty()) continue;

        if (same_color_block) {
            auto& dst = plan.blocks.back().stitches;
            dst.insert(dst.end(), elem_stitches.begin(), elem_stitches.end());
        } else {
            ColorBlock blk;
            blk.brother_index = b_idx;
            blk.color = rgb;
            blk.thread_name = brother_palette_name(b_idx);
            blk.stitches = std::move(elem_stitches);
            plan.blocks.push_back(std::move(blk));
            last_brother_idx = b_idx;
        }
    }

    // Final tie-off on the last color block
    if (!plan.blocks.empty() && pen.has_pen) {
        emit_lock_stitches(plan.blocks.back().stitches, pen.pos, {pen.pos.x + 0.45, pen.pos.y});
    }

    plan.center_at_origin();
    return plan;
}

} // namespace eatstitch
