#pragma once

#include "eatstitch/svg/svg_document.hpp"

#include <string>
#include <vector>

namespace eatstitch::geom {

struct InkStitchTextResult {
    bool ok = false;
    std::string error;
    std::vector<std::string> created_ids;
    float width_mm = 0.0f;
    float height_mm = 0.0f;
    float applied_scale = 1.0f;
    bool scale_warning = false;
};

// Lays out `text` using an Ink/Stitch font package (`font.json` + glyph `.svg`)
// and appends the real pre-digitized satin/running SVG paths into `doc`, centered at (x_mm, y_mm).
// `arc_radius_mm`: 0 = straight horizontal text, >0 = top circular arch, <0 = bottom circular arch.
InkStitchTextResult add_inkstitch_font_text(SvgDocument& doc,
                                            const std::string& font_json,
                                            const std::string& font_svg,
                                            const std::string& text,
                                            float x_mm,
                                            float y_mm,
                                            float height_mm,
                                            ColorRGB color,
                                            const std::string& id_prefix = "font_text",
                                            float arc_radius_mm = 0.0f);

} // namespace eatstitch::geom
