#include "eatstitch/render/camera_2d.hpp"

#include <algorithm>

namespace eatstitch {

void Camera2D::set_viewport(float w, float h) {
    viewport_w = std::max(1.0f, w);
    viewport_h = std::max(1.0f, h);
}

void Camera2D::fit_rect(float width_mm, float height_mm, float margin) {
    float rw = std::max(10.0f, width_mm);
    float rh = std::max(10.0f, height_mm);
    float sx = (viewport_w * margin) / rw;
    float sy = (viewport_h * margin) / rh;
    px_per_mm = std::clamp(std::min(sx, sy), 0.5f, 80.0f);
    center_x_mm = 0.0f;
    center_y_mm = 0.0f;
}

void Camera2D::pan_pixels(float dx_px, float dy_px) {
    center_x_mm -= dx_px / px_per_mm;
    center_y_mm -= dy_px / px_per_mm;
}

void Camera2D::zoom_at_pixel(float factor, float px, float py) {
    float before_x = 0.0f;
    float before_y = 0.0f;
    screen_to_mm(px, py, before_x, before_y);

    px_per_mm = std::clamp(px_per_mm * factor, 0.5f, 120.0f);

    float after_x = 0.0f;
    float after_y = 0.0f;
    screen_to_mm(px, py, after_x, after_y);

    center_x_mm += (before_x - after_x);
    center_y_mm += (before_y - after_y);
}

void Camera2D::screen_to_mm(float px, float py, float& out_x_mm, float& out_y_mm) const {
    out_x_mm = center_x_mm + (px - 0.5f * viewport_w) / px_per_mm;
    out_y_mm = center_y_mm + (py - 0.5f * viewport_h) / px_per_mm;
}

} // namespace eatstitch
