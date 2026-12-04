#include "eatstitch/ai/gemini_settings.hpp"
#include "eatstitch/api/json.hpp"

#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <sstream>

namespace eatstitch::ai {

std::string gemini_settings_path() {
#if defined(_WIN32)
    if (const char* appdata = std::getenv("APPDATA"); appdata && appdata[0] != '\0') {
        return (std::filesystem::path(appdata) / "Eatstitch" / "settings.json").string();
    }
    return "eatstitch_settings.json";
#elif defined(__EMSCRIPTEN__)
    return "/eatstitch_settings.json";
#else
    if (const char* xdg = std::getenv("XDG_CONFIG_HOME"); xdg && xdg[0] != '\0') {
        return (std::filesystem::path(xdg) / "eatstitch" / "settings.json").string();
    }
    if (const char* home = std::getenv("HOME"); home && home[0] != '\0') {
        return (std::filesystem::path(home) / ".config" / "eatstitch" / "settings.json").string();
    }
    return "eatstitch_settings.json";
#endif
}

GeminiSettings load_gemini_settings() {
    GeminiSettings settings;
    const std::string path = gemini_settings_path();

    std::ifstream in(path, std::ios::binary);
    if (in) {
        std::ostringstream oss;
        oss << in.rdbuf();
        auto parsed = json::parse(oss.str());
        if (parsed.ok && parsed.value.is_object()) {
            const auto& obj = parsed.value;
            if (obj.contains("api_key") && obj.get("api_key").is_string()) {
                settings.api_key = obj.get("api_key").as_string();
            }
            if (obj.contains("model") && obj.get("model").is_string() && !obj.get("model").as_string().empty()) {
                settings.model = obj.get("model").as_string();
            }
            if (obj.contains("image_model") && obj.get("image_model").is_string() && !obj.get("image_model").as_string().empty()) {
                settings.image_model = obj.get("image_model").as_string();
            }
            if (obj.contains("base_url") && obj.get("base_url").is_string() && !obj.get("base_url").as_string().empty()) {
                settings.base_url = obj.get("base_url").as_string();
            }
            if (obj.contains("send_canvas_snapshot") && obj.get("send_canvas_snapshot").is_bool()) {
                settings.send_canvas_snapshot = obj.get("send_canvas_snapshot").as_bool();
            }
        }
    }

    if (settings.api_key.empty()) {
        if (const char* env_key = std::getenv("GEMINI_API_KEY"); env_key && env_key[0] != '\0') {
            settings.api_key = env_key;
        }
    }

    return settings;
}

bool save_gemini_settings(const GeminiSettings& settings) {
    const std::filesystem::path path(gemini_settings_path());
    std::error_code ec;
    if (path.has_parent_path()) {
        std::filesystem::create_directories(path.parent_path(), ec);
    }

    json::Value root = json::Value::object();
    root["api_key"] = settings.api_key;
    root["model"] = settings.model;
    root["image_model"] = settings.image_model;
    root["base_url"] = settings.base_url;
    root["send_canvas_snapshot"] = settings.send_canvas_snapshot;

    std::ofstream out(path, std::ios::binary | std::ios::trunc);
    if (!out) return false;
    out << json::stringify(root, true, 2) << "\n";
    return out.good();
}

} // namespace eatstitch::ai
