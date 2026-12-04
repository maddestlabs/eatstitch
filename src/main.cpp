#include "eatstitch/api/embroidery_api.hpp"
#include "eatstitch/io/pes_io.hpp"
#include "eatstitch/render/camera_2d.hpp"
#include "eatstitch/render/stitch_renderer.hpp"
#include "eatstitch/stitch/stitch_engine.hpp"
#include "eatstitch/stitch/stitch_plan.hpp"
#include "eatstitch/svg/svg_document.hpp"

#include <GLFW/glfw3.h>
#ifdef __EMSCRIPTEN__
#include <emscripten/emscripten.h>
#include <emscripten/html5.h>
#endif

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <memory>
#include <string>
#include <vector>

namespace {

bool ends_with_ci(const std::string& s, const std::string& suffix) {
    if (s.size() < suffix.size()) return false;
    size_t off = s.size() - suffix.size();
    for (size_t i = 0; i < suffix.size(); ++i) {
        if (std::tolower(static_cast<unsigned char>(s[off + i])) !=
            std::tolower(static_cast<unsigned char>(suffix[i]))) {
            return false;
        }
    }
    return true;
}

struct AppState {
    GLFWwindow* window = nullptr;
    std::unique_ptr<eatstitch::StitchRenderer> renderer;
    eatstitch::Camera2D camera;
    eatstitch::StitchPlan plan;
    eatstitch::StitchBounds bounds;

    bool has_svg = false;
    eatstitch::SvgDocument svg_doc;
    eatstitch::StitchEngineOverrides overrides;

    int hoop_index = 0;
    bool out_of_hoop = false;
    bool show_jumps = true;

    float sim_progress = 1.0f;
    bool sim_playing = false;
    double last_time = 0.0;

    bool dragging = false;
    double last_mouse_x = 0.0;
    double last_mouse_y = 0.0;

    std::vector<uint8_t> export_cache;
    std::string svg_export_cache;
    eatstitch::EmbroideryAPI api;
    std::string api_response_cache;
    std::string api_declarations_cache;

    void auto_pick_hoop() {
        for (int i = 0; i < eatstitch::kBrotherHoopCount; ++i) {
            if (plan.fits_in_hoop(eatstitch::kBrotherHoops[i].width_mm,
                                  eatstitch::kBrotherHoops[i].height_mm)) {
                hoop_index = i;
                return;
            }
        }
        hoop_index = eatstitch::kBrotherHoopCount - 1;
    }

    void apply_plan(eatstitch::StitchPlan new_plan, bool recenter_camera = true) {
        plan = std::move(new_plan);
        bounds = plan.compute_bounds();
        if (recenter_camera) auto_pick_hoop();
        update_hoop_fit();
        if (renderer) renderer->upload_plan(plan);
        if (recenter_camera) fit_camera();
    }

    void restitch_svg(bool recenter_camera = false) {
        if (!has_svg) return;
        eatstitch::StitchPlan p = eatstitch::generate_stitch_plan(svg_doc, overrides);
        apply_plan(std::move(p), recenter_camera);
    }

    void update_hoop_fit() {
        const auto& h = eatstitch::kBrotherHoops[hoop_index];
        out_of_hoop = !plan.fits_in_hoop(h.width_mm, h.height_mm);
    }

    void fit_camera() {
        const auto& h = eatstitch::kBrotherHoops[hoop_index];
        float fw = std::max(h.width_mm, bounds.width() * 1.15f);
        float fh = std::max(h.height_mm, bounds.height() * 1.15f);
        camera.fit_rect(fw, fh, 0.84f);
    }
};

AppState g_app;

void update_window_title() {
#ifndef __EMSCRIPTEN__
    if (!g_app.window) return;
    const auto& h = eatstitch::kBrotherHoops[g_app.hoop_index];
    char buf[256];
    std::snprintf(buf, sizeof(buf),
                  "Eatstitch - %s | %zu stitches | %zu colors | %.1f x %.1f mm | Hoop: %s%s",
                  g_app.plan.name.c_str(),
                  g_app.plan.total_stitch_count(),
                  g_app.plan.blocks.size(),
                  g_app.bounds.width(),
                  g_app.bounds.height(),
                  h.name,
                  g_app.out_of_hoop ? " [OUT OF HOOP]" : "");
    glfwSetWindowTitle(g_app.window, buf);
#endif
}

bool load_file_path(const std::string& path) {
    if (ends_with_ci(path, ".svg")) {
        eatstitch::SvgDocument doc;
        auto res = doc.load_from_file(path);
        if (!res.ok) {
            std::fprintf(stderr, "[Eatstitch] SVG load failed '%s': %s\n", path.c_str(), res.error.c_str());
            return false;
        }
        g_app.svg_doc = std::move(doc);
        g_app.has_svg = true;
        g_app.overrides = eatstitch::StitchEngineOverrides{};
        g_app.restitch_svg(true);
        g_app.sim_progress = 1.0f;
        g_app.sim_playing = false;
        update_window_title();
        return true;
    }

    eatstitch::StitchPlan loaded;
    auto res = eatstitch::read_pes_file(path, loaded);
    if (!res.ok) {
        std::fprintf(stderr, "[Eatstitch] PES load failed '%s': %s\n", path.c_str(), res.error.c_str());
        return false;
    }
    g_app.has_svg = false;
    g_app.api.clear_history();
    g_app.apply_plan(std::move(loaded), true);
    g_app.sim_progress = 1.0f;
    g_app.sim_playing = false;
    update_window_title();
    return true;
}

void on_framebuffer_size(GLFWwindow*, int w, int h) {
    if (w <= 0 || h <= 0) return;
    g_app.camera.set_viewport(static_cast<float>(w), static_cast<float>(h));
    if (g_app.renderer) g_app.renderer->resize(w, h);
}

void on_drop(GLFWwindow*, int count, const char** paths) {
    if (count > 0 && paths && paths[0]) {
        load_file_path(paths[0]);
    }
}

void on_mouse_button(GLFWwindow* win, int button, int action, int) {
    if (button == GLFW_MOUSE_BUTTON_LEFT || button == GLFW_MOUSE_BUTTON_MIDDLE) {
        if (action == GLFW_PRESS) {
            g_app.dragging = true;
            glfwGetCursorPos(win, &g_app.last_mouse_x, &g_app.last_mouse_y);
        } else if (action == GLFW_RELEASE) {
            g_app.dragging = false;
        }
    }
}

void on_cursor_pos(GLFWwindow* win, double x, double y) {
    if (!g_app.dragging) return;
    int win_w = 1, win_h = 1, fb_w = 1, fb_h = 1;
    glfwGetWindowSize(win, &win_w, &win_h);
    glfwGetFramebufferSize(win, &fb_w, &fb_h);
    float sx = static_cast<float>(fb_w) / static_cast<float>(std::max(1, win_w));
    float sy = static_cast<float>(fb_h) / static_cast<float>(std::max(1, win_h));

    float dx = static_cast<float>(x - g_app.last_mouse_x) * sx;
    float dy = static_cast<float>(y - g_app.last_mouse_y) * sy;
    g_app.last_mouse_x = x;
    g_app.last_mouse_y = y;
    g_app.camera.pan_pixels(dx, dy);
}

void on_scroll(GLFWwindow* win, double, double yoffset) {
    double cx = 0.0, cy = 0.0;
    glfwGetCursorPos(win, &cx, &cy);
    int win_w = 1, win_h = 1, fb_w = 1, fb_h = 1;
    glfwGetWindowSize(win, &win_w, &win_h);
    glfwGetFramebufferSize(win, &fb_w, &fb_h);
    float sx = static_cast<float>(fb_w) / static_cast<float>(std::max(1, win_w));
    float sy = static_cast<float>(fb_h) / static_cast<float>(std::max(1, win_h));

    float factor = (yoffset > 0.0) ? 1.14f : (1.0f / 1.14f);
    g_app.camera.zoom_at_pixel(factor, static_cast<float>(cx) * sx, static_cast<float>(cy) * sy);
}

void on_key(GLFWwindow*, int key, int, int action, int) {
    if (action != GLFW_PRESS) return;
    if (key == GLFW_KEY_SPACE) {
        g_app.sim_playing = !g_app.sim_playing;
        if (g_app.sim_playing && g_app.sim_progress >= 0.999f) {
            g_app.sim_progress = 0.0f;
        }
    } else if (key == GLFW_KEY_R) {
        g_app.fit_camera();
    } else if (key == GLFW_KEY_J) {
        g_app.show_jumps = !g_app.show_jumps;
    } else if (key >= GLFW_KEY_1 && key <= GLFW_KEY_4) {
        g_app.hoop_index = key - GLFW_KEY_1;
        g_app.update_hoop_fit();
        g_app.fit_camera();
        update_window_title();
    } else if (key == GLFW_KEY_E) {
#ifndef __EMSCRIPTEN__
        auto res = eatstitch::write_pes_file(g_app.plan, "eatstitch_export.pes");
        if (res.ok) {
            std::printf("[Eatstitch] Exported eatstitch_export.pes\n");
        } else {
            std::fprintf(stderr, "[Eatstitch] Export failed: %s\n", res.error.c_str());
        }
#endif
    }
}

void frame_tick() {
    glfwPollEvents();

    double now = glfwGetTime();
    double dt = std::clamp(now - g_app.last_time, 0.0, 0.1);
    g_app.last_time = now;

    if (g_app.sim_playing) {
        g_app.sim_progress += static_cast<float>(dt * 0.18);
        if (g_app.sim_progress >= 1.0f) {
            g_app.sim_progress = 1.0f;
            g_app.sim_playing = false;
        }
    }

    const auto& h = eatstitch::kBrotherHoops[g_app.hoop_index];
    eatstitch::RenderFrameParams params;
    params.camera = g_app.camera;
    params.hoop_w_mm = h.width_mm;
    params.hoop_h_mm = h.height_mm;
    params.out_of_hoop = g_app.out_of_hoop;
    params.sim_progress = g_app.sim_progress;
    params.show_jumps = g_app.show_jumps;

    g_app.renderer->render(params);

#if defined(EATSTITCH_ENABLE_WEBGL2)
    glfwSwapBuffers(g_app.window);
#endif
}

} // namespace

// C-linkage Web / iPadOS JavaScript Bridge
extern "C" {

int eatstitch_load_pes_from_web(const uint8_t* data, int size) {
    if (!data || size <= 0) return 0;
    eatstitch::StitchPlan loaded;
    auto res = eatstitch::read_pes_memory(data, static_cast<size_t>(size), loaded);
    if (!res.ok) {
        std::fprintf(stderr, "[Eatstitch] PES load failed: %s\n", res.error.c_str());
        return 0;
    }
    g_app.has_svg = false;
    g_app.api.clear_history();
    g_app.apply_plan(std::move(loaded), true);
    g_app.sim_progress = 1.0f;
    g_app.sim_playing = false;
    return 1;
}

int eatstitch_load_svg_from_web(const uint8_t* data, int size) {
    if (!data || size <= 0) return 0;
    eatstitch::SvgDocument doc;
    auto res = doc.load_from_memory(reinterpret_cast<const char*>(data), static_cast<size_t>(size));
    if (!res.ok) {
        std::fprintf(stderr, "[Eatstitch] SVG load failed: %s\n", res.error.c_str());
        return 0;
    }
    g_app.svg_doc = std::move(doc);
    g_app.has_svg = true;
    g_app.overrides = eatstitch::StitchEngineOverrides{};
    g_app.api.clear_history();
    g_app.restitch_svg(true);
    g_app.sim_progress = 1.0f;
    g_app.sim_playing = false;
    return 1;
}

void eatstitch_update_fill_params(float row_spacing_mm, float angle_deg, float max_stitch_len_mm, int underlay) {
    if (!g_app.has_svg) return;
    g_app.overrides.enabled = true;
    g_app.overrides.row_spacing_mm = std::clamp(row_spacing_mm, 0.15f, 2.0f);
    g_app.overrides.angle_deg = angle_deg;
    g_app.overrides.max_stitch_length_mm = std::clamp(max_stitch_len_mm, 1.0f, 8.0f);
    g_app.overrides.fill_underlay = (underlay != 0);

    for (auto& el : g_app.svg_doc.elements) {
        if (el.kind == eatstitch::ElementKind::Fill) {
            el.params.row_spacing_mm = g_app.overrides.row_spacing_mm;
            el.params.angle_deg = g_app.overrides.angle_deg;
            el.params.max_stitch_length_mm = g_app.overrides.max_stitch_length_mm;
            el.params.fill_underlay = g_app.overrides.fill_underlay;
        }
    }
    g_app.restitch_svg(false);
}

void eatstitch_on_web_resize(int fb_w, int fb_h) {
    if (fb_w <= 0 || fb_h <= 0) return;
    if (g_app.window) {
        glfwSetWindowSize(g_app.window, fb_w, fb_h);
    }
    g_app.camera.set_viewport(static_cast<float>(fb_w), static_cast<float>(fb_h));
    if (g_app.renderer) g_app.renderer->resize(fb_w, fb_h);
}

void eatstitch_pan_touch(float dx_px, float dy_px) {
    g_app.camera.pan_pixels(dx_px, dy_px);
}

void eatstitch_zoom_touch(float factor, float px, float py) {
    g_app.camera.zoom_at_pixel(factor, px, py);
}

void eatstitch_set_sim_progress(float progress) {
    g_app.sim_progress = std::clamp(progress, 0.0f, 1.0f);
}

void eatstitch_set_sim_playing(int playing) {
    g_app.sim_playing = (playing != 0);
    if (g_app.sim_playing && g_app.sim_progress >= 0.999f) {
        g_app.sim_progress = 0.0f;
    }
}

void eatstitch_set_show_jumps(int show) {
    g_app.show_jumps = (show != 0);
}

int eatstitch_get_jump_count() {
    return static_cast<int>(g_app.plan.total_jump_count());
}

void eatstitch_set_hoop_preset(int idx) {
    g_app.hoop_index = std::clamp(idx, 0, eatstitch::kBrotherHoopCount - 1);
    g_app.update_hoop_fit();
    g_app.fit_camera();
}

int eatstitch_get_hoop_preset() {
    return g_app.hoop_index;
}

void eatstitch_reset_camera() {
    g_app.fit_camera();
}

int eatstitch_get_stitch_count() {
    return static_cast<int>(g_app.plan.total_stitch_count());
}

int eatstitch_get_color_count() {
    return static_cast<int>(g_app.plan.blocks.size());
}

float eatstitch_get_width_mm() {
    return g_app.bounds.width();
}

float eatstitch_get_height_mm() {
    return g_app.bounds.height();
}

int eatstitch_is_out_of_hoop() {
    return g_app.out_of_hoop ? 1 : 0;
}

int eatstitch_has_svg() {
    return g_app.has_svg ? 1 : 0;
}

int eatstitch_export_pes_size() {
    g_app.export_cache.clear();
    auto res = eatstitch::write_pes_memory(g_app.plan, g_app.export_cache);
    if (!res.ok) return 0;
    return static_cast<int>(g_app.export_cache.size());
}

const uint8_t* eatstitch_export_pes_data() {
    return g_app.export_cache.empty() ? nullptr : g_app.export_cache.data();
}

int eatstitch_export_svg_size() {
    if (!g_app.has_svg) return 0;
    g_app.svg_doc.sync_params_to_dom();
    g_app.svg_export_cache = g_app.svg_doc.save_to_string();
    return static_cast<int>(g_app.svg_export_cache.size());
}

const uint8_t* eatstitch_export_svg_data() {
    return g_app.svg_export_cache.empty()
               ? nullptr
               : reinterpret_cast<const uint8_t*>(g_app.svg_export_cache.data());
}

const char* eatstitch_api_call(const char* tool_name, const char* args_json) {
    g_app.api_response_cache = g_app.api.call_tool_json(
        tool_name ? tool_name : "",
        args_json ? args_json : "{}");
    return g_app.api_response_cache.c_str();
}

const char* eatstitch_api_declarations_json() {
    if (g_app.api_declarations_cache.empty()) {
        g_app.api_declarations_cache = eatstitch::EmbroideryAPI::gemini_function_declarations_json();
    }
    return g_app.api_declarations_cache.c_str();
}

void eatstitch_api_begin_transaction() {
    g_app.api.begin_transaction();
}

void eatstitch_api_commit_transaction() {
    g_app.api.commit_transaction();
}

void eatstitch_api_rollback_transaction() {
    g_app.api.rollback_transaction();
}

int eatstitch_api_undo() {
    return g_app.api.undo() ? 1 : 0;
}

int eatstitch_api_redo() {
    return g_app.api.redo() ? 1 : 0;
}

int eatstitch_api_can_undo() {
    return g_app.api.can_undo() ? 1 : 0;
}

int eatstitch_api_can_redo() {
    return g_app.api.can_redo() ? 1 : 0;
}

const char* eatstitch_trace_rgba(const uint8_t* rgba, int width, int height, const char* opts_json) {
    g_app.api_response_cache = g_app.api.trace_rgba_json(
        rgba, width, height, opts_json ? opts_json : "{}");
    return g_app.api_response_cache.c_str();
}

} // extern "C"

int main(int argc, char** argv) {
    if (!glfwInit()) {
        std::fprintf(stderr, "[Eatstitch] Failed to initialize GLFW.\n");
        return 1;
    }

#if defined(EATSTITCH_ENABLE_WEBGL2)
    glfwWindowHint(GLFW_CLIENT_API, GLFW_OPENGL_ES_API);
    glfwWindowHint(GLFW_CONTEXT_VERSION_MAJOR, 3);
    glfwWindowHint(GLFW_CONTEXT_VERSION_MINOR, 0);
#else
    glfwWindowHint(GLFW_CLIENT_API, GLFW_NO_API);
#endif

    int init_w = 1280;
    int init_h = 800;
#ifdef __EMSCRIPTEN__
    {
        double css_w = 0.0;
        double css_h = 0.0;
        emscripten_get_element_css_size("#canvas", &css_w, &css_h);
        if (css_w <= 0.0 || css_h <= 0.0) {
            css_w = EM_ASM_DOUBLE({ return window.innerWidth || 1280; });
            css_h = EM_ASM_DOUBLE({ return window.innerHeight || 800; });
        }
        double dpr = std::clamp(emscripten_get_device_pixel_ratio(), 1.0, 2.0);
        init_w = std::max(1, static_cast<int>(std::floor(css_w * dpr)));
        init_h = std::max(1, static_cast<int>(std::floor(css_h * dpr)));
    }
#endif
    g_app.window = glfwCreateWindow(init_w, init_h, "Eatstitch", nullptr, nullptr);
    if (!g_app.window) {
        std::fprintf(stderr, "[Eatstitch] Failed to create window.\n");
        glfwTerminate();
        return 1;
    }

#if defined(EATSTITCH_ENABLE_WEBGL2)
    glfwMakeContextCurrent(g_app.window);
#endif

    glfwSetFramebufferSizeCallback(g_app.window, on_framebuffer_size);
    glfwSetDropCallback(g_app.window, on_drop);
    glfwSetMouseButtonCallback(g_app.window, on_mouse_button);
    glfwSetCursorPosCallback(g_app.window, on_cursor_pos);
    glfwSetScrollCallback(g_app.window, on_scroll);
    glfwSetKeyCallback(g_app.window, on_key);

    int fb_w = init_w;
    int fb_h = init_h;
    glfwGetFramebufferSize(g_app.window, &fb_w, &fb_h);
    g_app.camera.set_viewport(static_cast<float>(fb_w), static_cast<float>(fb_h));

    g_app.renderer = eatstitch::create_stitch_renderer();
    if (!g_app.renderer || !g_app.renderer->init(g_app.window, fb_w, fb_h)) {
        std::fprintf(stderr, "[Eatstitch] Failed to initialize graphics backend.\n");
        glfwDestroyWindow(g_app.window);
        glfwTerminate();
        return 1;
    }

    g_app.api.bind(eatstitch::EmbroiderySessionHooks{
        &g_app.svg_doc,
        &g_app.plan,
        &g_app.bounds,
        &g_app.has_svg,
        &g_app.hoop_index,
        &g_app.out_of_hoop,
        &g_app.overrides,
        [](bool recenter_camera) {
            if (g_app.renderer) g_app.renderer->upload_plan(g_app.plan);
            if (recenter_camera) g_app.fit_camera();
            update_window_title();
        }
    });

    bool loaded_cli = false;
    if (argc >= 2 && argv[1] && argv[1][0] != '\0') {
        loaded_cli = load_file_path(argv[1]);
    }
    if (!loaded_cli) {
        g_app.svg_doc.init_demo_design();
        g_app.has_svg = true;
        g_app.overrides = eatstitch::StitchEngineOverrides{};
        g_app.restitch_svg(true);
        update_window_title();
    }
    g_app.last_time = glfwGetTime();

#ifdef __EMSCRIPTEN__
    emscripten_set_main_loop(frame_tick, 0, false);
#else
    while (!glfwWindowShouldClose(g_app.window)) {
        frame_tick();
    }
    g_app.renderer->shutdown();
    glfwDestroyWindow(g_app.window);
    glfwTerminate();
#endif
    return 0;
}
