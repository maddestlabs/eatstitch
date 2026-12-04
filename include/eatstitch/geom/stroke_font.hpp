#pragma once

#include <string>

namespace eatstitch::geom {

// Generates an SVG path 'd' string in physical millimeters for the given text string,
// centered horizontally & vertically at (center_x_mm, center_y_mm).
// - When as_filled_outline == false: emits clean single-stroke polylines (ideal for running / bean stitch).
// - When as_filled_outline == true: inflates strokes with Clipper2 into bold closed polygons (ideal for tatami fill).
std::string generate_text_svg_path_mm(const std::string& text,
                                      float center_x_mm,
                                      float center_y_mm,
                                      float height_mm,
                                      bool as_filled_outline,
                                      float letter_spacing_ratio = 0.25f);

// Generates an exact SVG path 'd' string in physical millimeters for common embroidery shapes,
// centered at (center_x_mm, center_y_mm) with the given width and height.
// Supported shapes: "star", "cross", "heart", "circle", "ellipse", "rect", "rounded_rect",
// "diamond", "triangle", "hexagon".
std::string generate_shape_svg_path_mm(const std::string& shape_name,
                                       float center_x_mm,
                                       float center_y_mm,
                                       float width_mm,
                                       float height_mm,
                                       int points = 5);

} // namespace eatstitch::geom
