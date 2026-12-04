#include "eatstitch/geom/raster_tracer.hpp"
#include "eatstitch/io/brother_palette.hpp"

#include <clipper2/clipper.h>

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <limits>
#include <queue>
#include <unordered_map>
#include <utility>
#include <vector>

namespace eatstitch {

namespace {

constexpr double kTraceClipperScale = 1000.0; // 0.001 mm integer precision

struct RGBf {
    float r = 0.0f;
    float g = 0.0f;
    float b = 0.0f;
};

float rgb_dist2(RGBf a, RGBf b) {
    // Perceptually weighted Euclidean distance (redmean-inspired)
    float dr = a.r - b.r;
    float dg = a.g - b.g;
    float db = a.b - b.b;
    return 0.30f * dr * dr + 0.59f * dg * dg + 0.11f * db * db;
}

// Box-filter downscale to keep tracing fast (< 20 ms) and suppress JPEG/AA noise.
void downscale_rgba(const uint8_t* src, int sw, int sh, int max_dim,
                    std::vector<uint8_t>& dst, int& dw, int& dh) {
    if (sw <= max_dim && sh <= max_dim) {
        dw = sw;
        dh = sh;
        dst.assign(src, src + static_cast<size_t>(sw) * static_cast<size_t>(sh) * 4);
        return;
    }
    float scale = static_cast<float>(max_dim) / static_cast<float>(std::max(sw, sh));
    dw = std::max(4, static_cast<int>(std::round(sw * scale)));
    dh = std::max(4, static_cast<int>(std::round(sh * scale)));
    dst.resize(static_cast<size_t>(dw) * static_cast<size_t>(dh) * 4);

    for (int y = 0; y < dh; ++y) {
        int y0 = (y * sh) / dh;
        int y1 = std::max(y0 + 1, ((y + 1) * sh) / dh);
        y1 = std::min(y1, sh);
        for (int x = 0; x < dw; ++x) {
            int x0 = (x * sw) / dw;
            int x1 = std::max(x0 + 1, ((x + 1) * sw) / dw);
            x1 = std::min(x1, sw);
            uint32_t sr = 0, sg = 0, sb = 0, sa = 0, cnt = 0;
            for (int sy = y0; sy < y1; ++sy) {
                for (int sx = x0; sx < x1; ++sx) {
                    const uint8_t* p = src + (static_cast<size_t>(sy) * sw + sx) * 4;
                    sr += p[0];
                    sg += p[1];
                    sb += p[2];
                    sa += p[3];
                    ++cnt;
                }
            }
            uint8_t* out = dst.data() + (static_cast<size_t>(y) * dw + x) * 4;
            out[0] = static_cast<uint8_t>(sr / cnt);
            out[1] = static_cast<uint8_t>(sg / cnt);
            out[2] = static_cast<uint8_t>(sb / cnt);
            out[3] = static_cast<uint8_t>(sa / cnt);
        }
    }
}

uint32_t xorshift32(uint32_t& state) {
    uint32_t x = state;
    x ^= x << 13;
    x ^= x >> 17;
    x ^= x << 5;
    state = x;
    return x;
}

// Marching squares using integer half-pixel coordinates (2*x, 2*y) so endpoints stitch exactly.
using GridPt = std::pair<int, int>;

struct GridPtHash {
    size_t operator()(const GridPt& p) const noexcept {
        uint64_t key = (static_cast<uint64_t>(static_cast<uint32_t>(p.first)) << 32) |
                       static_cast<uint64_t>(static_cast<uint32_t>(p.second));
        return std::hash<uint64_t>{}(key);
    }
};

std::vector<std::vector<GridPt>> extract_marching_squares_loops(const std::vector<uint8_t>& mask, int w, int h) {
    // Padded (w+2) x (h+2) binary grid so all contours are guaranteed closed.
    int pw = w + 2;
    int ph = h + 2;
    auto at = [&](int x, int y) -> uint8_t {
        if (x <= 0 || y <= 0 || x > w || y > h) return 0;
        return mask[static_cast<size_t>(y - 1) * w + (x - 1)];
    };

    // Directed segments: start -> list of ends (usually 1; saddle points can have 2)
    std::unordered_map<GridPt, std::vector<GridPt>, GridPtHash> adj;
    adj.reserve(static_cast<size_t>(w + h) * 8);

    auto add_seg = [&](GridPt a, GridPt b) {
        adj[a].push_back(b);
    };

    // Cell (x, y) has corners:
    //   tl = (x, y), tr = (x+1, y), br = (x+1, y+1), bl = (x, y+1)
    // Edge midpoints in half-pixel coords (2*x, 2*y):
    //   top    = (2x+1, 2y)
    //   right  = (2x+2, 2y+1)
    //   bottom = (2x+1, 2y+2)
    //   left   = (2x,   2y+1)
    // Orientation: keep foreground (1) on the right side of directed segment.
    for (int y = 0; y < ph - 1; ++y) {
        for (int x = 0; x < pw - 1; ++x) {
            int tl = at(x, y) ? 8 : 0;
            int tr = at(x + 1, y) ? 4 : 0;
            int br = at(x + 1, y + 1) ? 2 : 0;
            int bl = at(x, y + 1) ? 1 : 0;
            int code = tl | tr | br | bl;
            if (code == 0 || code == 15) continue;

            GridPt top{2 * x + 1, 2 * y};
            GridPt right{2 * x + 2, 2 * y + 1};
            GridPt bottom{2 * x + 1, 2 * y + 2};
            GridPt left{2 * x, 2 * y + 1};

            switch (code) {
                case 1:  add_seg(bottom, left); break;
                case 2:  add_seg(right, bottom); break;
                case 3:  add_seg(right, left); break;
                case 4:  add_seg(top, right); break;
                case 5:  add_seg(top, left); add_seg(bottom, right); break; // saddle
                case 6:  add_seg(top, bottom); break;
                case 7:  add_seg(top, left); break;
                case 8:  add_seg(left, top); break;
                case 9:  add_seg(bottom, top); break;
                case 10: add_seg(left, bottom); add_seg(right, top); break; // saddle
                case 11: add_seg(right, top); break;
                case 12: add_seg(left, right); break;
                case 13: add_seg(bottom, right); break;
                case 14: add_seg(left, bottom); break;
                default: break;
            }
        }
    }

    std::vector<std::vector<GridPt>> loops;
    for (auto& kv : adj) {
        while (!kv.second.empty()) {
            GridPt start = kv.first;
            GridPt cur = kv.second.back();
            kv.second.pop_back();

            std::vector<GridPt> loop;
            loop.push_back(start);
            size_t guard = 0;
            while (cur != start && guard < 200000) {
                loop.push_back(cur);
                auto it = adj.find(cur);
                if (it == adj.end() || it->second.empty()) break;
                GridPt next = it->second.back();
                it->second.pop_back();
                cur = next;
                ++guard;
            }
            if (loop.size() >= 3) {
                loops.push_back(std::move(loop));
            }
        }
    }
    return loops;
}

Clipper2Lib::Path64 chaikin_smooth_closed(const Clipper2Lib::Path64& in) {
    if (in.size() < 4) return in;
    Clipper2Lib::Path64 out;
    out.reserve(in.size() * 2);
    const size_t n = in.size();
    for (size_t i = 0; i < n; ++i) {
        const auto& a = in[i];
        const auto& b = in[(i + 1) % n];
        out.emplace_back((3 * a.x + b.x) / 4, (3 * a.y + b.y) / 4);
        out.emplace_back((a.x + 3 * b.x) / 4, (a.y + 3 * b.y) / 4);
    }
    return out;
}

double path_perimeter_mm(const Clipper2Lib::Path64& p) {
    if (p.size() < 2) return 0.0;
    double perim = 0.0;
    for (size_t i = 0; i < p.size(); ++i) {
        const auto& a = p[i];
        const auto& b = p[(i + 1) % p.size()];
        double dx = static_cast<double>(b.x - a.x) / kTraceClipperScale;
        double dy = static_cast<double>(b.y - a.y) / kTraceClipperScale;
        perim += std::hypot(dx, dy);
    }
    return perim;
}

std::string paths64_to_svg_d(const Clipper2Lib::Paths64& paths) {
    std::string d;
    char buf[64];
    for (const auto& path : paths) {
        if (path.size() < 3) continue;
        for (size_t i = 0; i < path.size(); ++i) {
            double x = static_cast<double>(path[i].x) / kTraceClipperScale;
            double y = static_cast<double>(path[i].y) / kTraceClipperScale;
            std::snprintf(buf, sizeof(buf), "%s%.2f %.2f", (i == 0 ? (d.empty() ? "M " : " M ") : " L "), x, y);
            d += buf;
        }
        d += " Z";
    }
    return d;
}

} // namespace

TraceReport trace_rgba_to_svg(const uint8_t* rgba,
                              int width,
                              int height,
                              const TraceOptions& opts,
                              SvgDocument& doc) {
    TraceReport report;
    if (!rgba || width < 4 || height < 4) {
        report.error = "Invalid image dimensions for tracing.";
        return report;
    }

    // 1. Downscale to max_image_dim
    std::vector<uint8_t> img;
    int w = 0, h = 0;
    downscale_rgba(rgba, width, height, std::clamp(opts.max_image_dim, 64, 1024), img, w, h);
    const size_t npix = static_cast<size_t>(w) * static_cast<size_t>(h);

    // Collect opaque pixel samples for K-means++
    std::vector<RGBf> samples;
    const size_t stride = std::max<size_t>(1, npix / 16000);
    samples.reserve(std::min<size_t>(npix, 16000));
    for (size_t i = 0; i < npix; i += stride) {
        if (img[i * 4 + 3] >= 128) {
            samples.push_back({static_cast<float>(img[i * 4]),
                               static_cast<float>(img[i * 4 + 1]),
                               static_cast<float>(img[i * 4 + 2])});
        }
    }
    if (samples.empty()) {
        report.error = "Image has no opaque pixels to trace.";
        return report;
    }

    // 2. K-means++ palette quantization
    int max_c = std::clamp(opts.max_colors, 2, 8);
    // Reserve one extra cluster for the background if remove_background is enabled
    int K = opts.remove_background ? std::min(max_c + 1, 9) : max_c;
    K = std::min<int>(K, static_cast<int>(samples.size()));

    uint32_t rng = 0xE475717Cu;
    std::vector<RGBf> centroids;
    centroids.reserve(static_cast<size_t>(K));
    centroids.push_back(samples[xorshift32(rng) % samples.size()]);

    std::vector<float> min_d2(samples.size(), std::numeric_limits<float>::max());
    for (int k = 1; k < K; ++k) {
        double total_d2 = 0.0;
        for (size_t i = 0; i < samples.size(); ++i) {
            float d2 = rgb_dist2(samples[i], centroids.back());
            if (d2 < min_d2[i]) min_d2[i] = d2;
            total_d2 += min_d2[i];
        }
        if (total_d2 < 1e-3) break;
        double r = (static_cast<double>(xorshift32(rng)) / 4294967296.0) * total_d2;
        double acc = 0.0;
        size_t chosen = samples.size() - 1;
        for (size_t i = 0; i < samples.size(); ++i) {
            acc += min_d2[i];
            if (acc >= r) { chosen = i; break; }
        }
        centroids.push_back(samples[chosen]);
    }
    K = static_cast<int>(centroids.size());

    // Lloyd iterations on samples
    for (int iter = 0; iter < 10; ++iter) {
        std::vector<double> sr(K, 0.0), sg(K, 0.0), sb(K, 0.0);
        std::vector<size_t> cnt(K, 0);
        for (const auto& s : samples) {
            int best = 0;
            float best_d = std::numeric_limits<float>::max();
            for (int k = 0; k < K; ++k) {
                float d = rgb_dist2(s, centroids[k]);
                if (d < best_d) { best_d = d; best = k; }
            }
            sr[best] += s.r;
            sg[best] += s.g;
            sb[best] += s.b;
            cnt[best] += 1;
        }
        for (int k = 0; k < K; ++k) {
            if (cnt[k] > 0) {
                centroids[k].r = static_cast<float>(sr[k] / cnt[k]);
                centroids[k].g = static_cast<float>(sg[k] / cnt[k]);
                centroids[k].b = static_cast<float>(sb[k] / cnt[k]);
            }
        }
    }

    // Assign all pixels to nearest centroid (-1 = transparent/background)
    std::vector<int8_t> labels(npix, -1);
    for (size_t i = 0; i < npix; ++i) {
        if (img[i * 4 + 3] < 128) continue;
        RGBf p{static_cast<float>(img[i * 4]),
               static_cast<float>(img[i * 4 + 1]),
               static_cast<float>(img[i * 4 + 2])};
        int best = 0;
        float best_d = std::numeric_limits<float>::max();
        for (int k = 0; k < K; ++k) {
            float d = rgb_dist2(p, centroids[k]);
            if (d < best_d) { best_d = d; best = k; }
        }
        labels[i] = static_cast<int8_t>(best);
    }

    // 3. Background flood-fill from image borders
    if (opts.remove_background) {
        std::vector<size_t> border_counts(K, 0);
        size_t total_border = 0;
        auto count_border = [&](int x, int y) {
            int8_t lb = labels[static_cast<size_t>(y) * w + x];
            ++total_border;
            if (lb >= 0) border_counts[lb]++;
        };
        for (int x = 0; x < w; ++x) { count_border(x, 0); count_border(x, h - 1); }
        for (int y = 1; y < h - 1; ++y) { count_border(0, y); count_border(w - 1, y); }

        int bg_label = -1;
        size_t best_cnt = 0;
        for (int k = 0; k < K; ++k) {
            if (border_counts[k] > best_cnt) { best_cnt = border_counts[k]; bg_label = k; }
        }
        if (bg_label >= 0 && best_cnt * 4 >= total_border) {
            std::queue<std::pair<int, int>> q;
            auto try_seed = [&](int x, int y) {
                size_t idx = static_cast<size_t>(y) * w + x;
                if (labels[idx] == bg_label) {
                    labels[idx] = -1;
                    q.push({x, y});
                }
            };
            for (int x = 0; x < w; ++x) { try_seed(x, 0); try_seed(x, h - 1); }
            for (int y = 1; y < h - 1; ++y) { try_seed(0, y); try_seed(w - 1, y); }
            const int dx4[4] = {1, -1, 0, 0};
            const int dy4[4] = {0, 0, 1, -1};
            while (!q.empty()) {
                auto [cx, cy] = q.front();
                q.pop();
                for (int d = 0; d < 4; ++d) {
                    int nx = cx + dx4[d];
                    int ny = cy + dy4[d];
                    if (nx < 0 || ny < 0 || nx >= w || ny >= h) continue;
                    size_t nidx = static_cast<size_t>(ny) * w + nx;
                    if (labels[nidx] == bg_label) {
                        labels[nidx] = -1;
                        q.push({nx, ny});
                    }
                }
            }
        }
    }

    // 4. Anti-alias fringe cleanup: 2 passes of 3x3 majority filter
    std::vector<int8_t> tmp_labels = labels;
    for (int pass = 0; pass < 2; ++pass) {
        for (int y = 1; y < h - 1; ++y) {
            for (int x = 1; x < w - 1; ++x) {
                int8_t cur = labels[static_cast<size_t>(y) * w + x];
                int counts[10] = {}; // index 0 = -1 (bg), index k+1 = label k
                int cur_cnt = 0;
                for (int dy = -1; dy <= 1; ++dy) {
                    for (int dx = -1; dx <= 1; ++dx) {
                        int8_t nb = labels[static_cast<size_t>(y + dy) * w + (x + dx)];
                        counts[nb + 1]++;
                        if (nb == cur) ++cur_cnt;
                    }
                }
                if (cur_cnt <= 3) {
                    int best_idx = cur + 1;
                    int best_c = cur_cnt;
                    for (int idx = 0; idx <= K; ++idx) {
                        if (counts[idx] > best_c) { best_c = counts[idx]; best_idx = idx; }
                    }
                    tmp_labels[static_cast<size_t>(y) * w + x] = static_cast<int8_t>(best_idx - 1);
                } else {
                    tmp_labels[static_cast<size_t>(y) * w + x] = cur;
                }
            }
        }
        labels.swap(tmp_labels);
    }

    // 5. Merge clusters that snap to the same Brother thread (or are nearly identical)
    std::vector<int8_t> remap(K, -1);
    std::vector<ColorRGB> merged_colors;
    std::vector<uint8_t> merged_brother;
    for (int k = 0; k < K; ++k) {
        ColorRGB rgb{
            static_cast<uint8_t>(std::clamp(std::lround(centroids[k].r), 0L, 255L)),
            static_cast<uint8_t>(std::clamp(std::lround(centroids[k].g), 0L, 255L)),
            static_cast<uint8_t>(std::clamp(std::lround(centroids[k].b), 0L, 255L))
        };
        uint8_t b_idx = nearest_brother_palette_index(rgb);
        ColorRGB final_rgb = opts.snap_to_brother_palette ? brother_palette_color(b_idx) : rgb;

        int found = -1;
        for (size_t m = 0; m < merged_colors.size(); ++m) {
            if (opts.snap_to_brother_palette) {
                if (merged_brother[m] == b_idx) { found = static_cast<int>(m); break; }
            } else {
                float d2 = rgb_dist2({static_cast<float>(final_rgb.r), static_cast<float>(final_rgb.g), static_cast<float>(final_rgb.b)},
                                     {static_cast<float>(merged_colors[m].r), static_cast<float>(merged_colors[m].g), static_cast<float>(merged_colors[m].b)});
                if (d2 < 320.0f) { found = static_cast<int>(m); break; }
            }
        }
        if (found >= 0) {
            remap[k] = static_cast<int8_t>(found);
        } else {
            remap[k] = static_cast<int8_t>(merged_colors.size());
            merged_colors.push_back(final_rgb);
            merged_brother.push_back(b_idx);
        }
    }

    // Remap labels & compute tight foreground bounding box
    int min_x = w, min_y = h, max_x = -1, max_y = -1;
    for (int y = 0; y < h; ++y) {
        for (int x = 0; x < w; ++x) {
            size_t idx = static_cast<size_t>(y) * w + x;
            if (labels[idx] >= 0) {
                labels[idx] = remap[labels[idx]];
                min_x = std::min(min_x, x);
                min_y = std::min(min_y, y);
                max_x = std::max(max_x, x);
                max_y = std::max(max_y, y);
            }
        }
    }
    if (max_x < min_x || max_y < min_y) {
        report.error = "No foreground shapes remained after background removal.";
        return report;
    }

    const double fg_w_px = static_cast<double>(max_x - min_x + 1);
    const double fg_h_px = static_cast<double>(max_y - min_y + 1);
    const double mm_per_px = std::min(static_cast<double>(opts.target_width_mm) / fg_w_px,
                                      static_cast<double>(opts.target_height_mm) / fg_h_px);
    const double traced_w_mm = fg_w_px * mm_per_px;
    const double traced_h_mm = fg_h_px * mm_per_px;
    const double origin_x_mm = 0.5 * (static_cast<double>(opts.canvas_width_mm) - traced_w_mm);
    const double origin_y_mm = 0.5 * (static_cast<double>(opts.canvas_height_mm) - traced_h_mm);

    report.traced_width_mm = static_cast<float>(traced_w_mm);
    report.traced_height_mm = static_cast<float>(traced_h_mm);

    // 6. Marching squares + Clipper2 cleanup per color
    struct TracedLayer {
        ColorRGB color;
        uint8_t brother_idx = 0;
        Clipper2Lib::Paths64 paths;
        double area_mm2 = 0.0;
        double perimeter_mm = 0.0;
    };

    std::vector<TracedLayer> layers;
    std::vector<uint8_t> mask(npix, 0);
    const double min_area_scaled = static_cast<double>(opts.min_region_area_mm2) * kTraceClipperScale * kTraceClipperScale;
    const double simplify_eps = std::clamp(static_cast<double>(opts.simplify_tolerance_mm), 0.05, 1.5) * kTraceClipperScale;

    for (size_t c = 0; c < merged_colors.size(); ++c) {
        size_t px_count = 0;
        for (size_t i = 0; i < npix; ++i) {
            uint8_t hit = (labels[i] == static_cast<int8_t>(c)) ? 1 : 0;
            mask[i] = hit;
            px_count += hit;
        }
        if (px_count < 4) continue;

        auto loops = extract_marching_squares_loops(mask, w, h);
        if (loops.empty()) continue;

        Clipper2Lib::Paths64 raw_paths;
        raw_paths.reserve(loops.size());
        for (const auto& loop : loops) {
            Clipper2Lib::Path64 p;
            p.reserve(loop.size());
            for (const auto& gp : loop) {
                // Convert padded half-pixel coord -> image pixel coord -> physical mm
                double px = 0.5 * static_cast<double>(gp.first) - 1.0;
                double py = 0.5 * static_cast<double>(gp.second) - 1.0;
                double x_mm = origin_x_mm + (px - min_x) * mm_per_px;
                double y_mm = origin_y_mm + (py - min_y) * mm_per_px;
                p.emplace_back(static_cast<int64_t>(std::llround(x_mm * kTraceClipperScale)),
                               static_cast<int64_t>(std::llround(y_mm * kTraceClipperScale)));
            }
            if (p.size() >= 3) raw_paths.push_back(std::move(p));
        }

        // Clean topology via Union + slight morphological open to remove 1-px spikes
        Clipper2Lib::Paths64 clean = Clipper2Lib::Union(raw_paths, Clipper2Lib::FillRule::EvenOdd);
        if (clean.empty()) continue;

        // Smooth & simplify contours, dropping tiny unstitchable speckles
        Clipper2Lib::Paths64 final_paths;
        double total_area = 0.0;
        double total_perim = 0.0;
        for (const auto& path : clean) {
            double area_s = std::abs(Clipper2Lib::Area(path));
            if (area_s < min_area_scaled) {
                report.dropped_speckles++;
                continue;
            }
            Clipper2Lib::Path64 smoothed = chaikin_smooth_closed(path);
            Clipper2Lib::Path64 simplified = Clipper2Lib::SimplifyPath(smoothed, simplify_eps, true);
            if (simplified.size() < 3) continue;
            double a_mm2 = std::abs(Clipper2Lib::Area(simplified)) / (kTraceClipperScale * kTraceClipperScale);
            if (a_mm2 < opts.min_region_area_mm2) {
                report.dropped_speckles++;
                continue;
            }
            total_area += a_mm2;
            total_perim += path_perimeter_mm(simplified);
            final_paths.push_back(std::move(simplified));
        }

        if (!final_paths.empty()) {
            layers.push_back({merged_colors[c], merged_brother[c], std::move(final_paths), total_area, total_perim});
        }
    }

    if (layers.empty()) {
        report.error = "All traced regions were smaller than min_region_area_mm2.";
        return report;
    }

    // 7. Sort largest-area-first (base fills stitch first, small details/outlines stitch last)
    std::sort(layers.begin(), layers.end(), [](const TracedLayer& a, const TracedLayer& b) {
        return a.area_mm2 > b.area_mm2;
    });

    // 8. Pull-compensated overlap subtraction: cut upper layers (inset by overlap_comp_mm)
    //    out of lower layers so dense tatami never double-stitches, yet adjacent colors tuck under cleanly.
    if (opts.subtract_overlaps && layers.size() > 1) {
        Clipper2Lib::Paths64 upper_union;
        const double inset_scaled = -std::clamp(static_cast<double>(opts.overlap_comp_mm), 0.0, 1.0) * kTraceClipperScale;
        for (int i = static_cast<int>(layers.size()) - 1; i >= 0; --i) {
            if (!upper_union.empty()) {
                Clipper2Lib::Paths64 cut_mask = (inset_scaled < -1.0)
                    ? Clipper2Lib::InflatePaths(upper_union, inset_scaled, Clipper2Lib::JoinType::Round, Clipper2Lib::EndType::Polygon, 2.0, 25.0)
                    : upper_union;
                if (!cut_mask.empty()) {
                    Clipper2Lib::Paths64 diff = Clipper2Lib::Difference(layers[i].paths, cut_mask, Clipper2Lib::FillRule::EvenOdd);
                    Clipper2Lib::Paths64 filtered;
                    for (const auto& p : diff) {
                        if (std::abs(Clipper2Lib::Area(p)) >= min_area_scaled) {
                            filtered.push_back(p);
                        }
                    }
                    if (!filtered.empty()) {
                        layers[i].paths = std::move(filtered);
                    }
                }
            }
            Clipper2Lib::Paths64 next_union = upper_union;
            next_union.insert(next_union.end(), layers[i].paths.begin(), layers[i].paths.end());
            upper_union = Clipper2Lib::Union(next_union, Clipper2Lib::FillRule::NonZero);
        }
    }

    // 9. Emit into SvgDocument with alternating fill angles to minimize fabric puckering
    if (!opts.append_to_existing) {
        doc.init_blank(opts.canvas_width_mm, opts.canvas_height_mm, opts.doc_name);
    }

    const float kFillAngles[6] = {45.0f, -45.0f, 0.0f, 90.0f, 30.0f, -30.0f};
    for (size_t i = 0; i < layers.size(); ++i) {
        const auto& lyr = layers[i];
        std::string svg_d = paths64_to_svg_d(lyr.paths);
        if (svg_d.empty()) continue;

        EmbroideryParams params;
        params.angle_deg = kFillAngles[i % 6];
        params.row_spacing_mm = 0.28f;
        params.fill_underlay = (lyr.area_mm2 >= 25.0);

        char id_buf[64];
        std::snprintf(id_buf, sizeof(id_buf), "traced_layer_%zu", i + 1);
        std::string created_id;
        if (doc.add_path_mm(id_buf, svg_d, ElementKind::Fill, lyr.color, params, created_id)) {
            float approx_w = (lyr.perimeter_mm > 1e-3)
                ? static_cast<float>((2.0 * lyr.area_mm2) / lyr.perimeter_mm)
                : 0.0f;
            bool thin = (approx_w > 0.0f && approx_w < 1.8f);

            TracedLayerSummary sum;
            sum.id = created_id;
            sum.color = lyr.color;
            sum.brother_thread = brother_palette_name(lyr.brother_idx);
            sum.area_mm2 = static_cast<float>(lyr.area_mm2);
            sum.approx_width_mm = approx_w;
            sum.likely_thin_outline = thin;

            report.created_ids.push_back(created_id);
            if (thin) report.thin_outline_ids.push_back(created_id);
            report.layers.push_back(std::move(sum));
        }
    }

    report.ok = !report.created_ids.empty();
    if (!report.ok) {
        report.error = "Failed to add traced paths to SVG document.";
    }
    return report;
}

} // namespace eatstitch
