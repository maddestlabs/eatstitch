#pragma once

#include "eatstitch/svg/svg_document.hpp"

#include <cstdint>
#include <string>
#include <vector>

namespace eatstitch {

struct TraceOptions {
    float target_width_mm = 86.0f;       // Max width in physical mm
    float target_height_mm = 86.0f;      // Max height in physical mm
    float canvas_width_mm = 100.0f;      // Target SVG canvas width (e.g. active hoop width)
    float canvas_height_mm = 100.0f;     // Target SVG canvas height (e.g. active hoop height)
    int max_colors = 5;                  // 2..8 solid thread colors
    int max_image_dim = 512;             // Downscale cap for fast WASM/native tracing
    bool remove_background = true;       // Flood-fill dominant border color out
    float min_region_area_mm2 = 1.5f;    // Drop unstitchable tiny speckles
    float simplify_tolerance_mm = 0.22f; // RDP simplification epsilon
    float overlap_comp_mm = 0.25f;       // Pull-comp tuck under upper layers
    bool subtract_overlaps = true;       // Prevent double-tatami pileups
    bool snap_to_brother_palette = true; // Map quantized colors to Brother threads
    bool append_to_existing = false;     // If false, initializes a fresh blank SVG document
    std::string doc_name = "Traced Design";
};

struct TracedLayerSummary {
    std::string id;
    ColorRGB color{0, 0, 0};
    std::string brother_thread;
    float area_mm2 = 0.0f;
    float approx_width_mm = 0.0f;
    bool likely_thin_outline = false;
};

struct TraceReport {
    bool ok = false;
    std::string error;
    std::vector<TracedLayerSummary> layers;
    std::vector<std::string> created_ids;
    std::vector<std::string> thin_outline_ids;
    int dropped_speckles = 0;
    float traced_width_mm = 0.0f;
    float traced_height_mm = 0.0f;
};

// Traces raw 8-bit RGBA pixels (row-major, w * h * 4 bytes) into clean,
// embroidery-ready SVG paths inside `doc` using palette quantization,
// marching squares, and Clipper2 overlap/speckle cleanup.
TraceReport trace_rgba_to_svg(const uint8_t* rgba,
                              int width,
                              int height,
                              const TraceOptions& opts,
                              SvgDocument& doc);

} // namespace eatstitch
