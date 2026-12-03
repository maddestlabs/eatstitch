#pragma once

#include "eatstitch/stitch/stitch_plan.hpp"
#include "eatstitch/svg/svg_document.hpp"

namespace eatstitch {

struct StitchEngineOverrides {
    bool enabled = false;
    float row_spacing_mm = 0.25f;
    float angle_deg = 0.0f;
    float max_stitch_length_mm = 3.0f;
    bool fill_underlay = true;
};

// Generates a complete StitchPlan in physical mm (centered at origin) from a loaded SvgDocument.
StitchPlan generate_stitch_plan(const SvgDocument& doc, const StitchEngineOverrides& overrides = {});

} // namespace eatstitch
