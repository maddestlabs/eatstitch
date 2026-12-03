#pragma once

namespace eatstitch {

class Camera2D {
public:
    float center_x_mm = 0.0f;
    float center_y_mm = 0.0f;
    float px_per_mm = 4.0f;
    float viewport_w = 1280.0f;
    float viewport_h = 720.0f;

    void set_viewport(float w, float h);
    void fit_rect(float width_mm, float height_mm, float margin = 0.82f);
    void pan_pixels(float dx_px, float dy_px);
    void zoom_at_pixel(float factor, float px, float py);

    void screen_to_mm(float px, float py, float& out_x_mm, float& out_y_mm) const;
};

} // namespace eatstitch
