#pragma once

#include <string>

namespace eatstitch::ai {

struct GeminiSettings {
    std::string api_key;
    std::string model = "gemini-2.5-flash";
    std::string image_model = "gemini-2.5-flash-image";
    std::string base_url = "https://generativelanguage.googleapis.com/v1beta/models";
    bool send_canvas_snapshot = false;

    bool has_api_key() const noexcept { return !api_key.empty(); }
};

// Returns the platform-appropriate local settings file path:
//   Windows:     %APPDATA%\Eatstitch\settings.json
//   macOS/Linux: $XDG_CONFIG_HOME/eatstitch/settings.json (or ~/.config/eatstitch/settings.json)
std::string gemini_settings_path();

// Loads persisted settings from disk; falls back to GEMINI_API_KEY env var if no saved key exists.
GeminiSettings load_gemini_settings();

// Persists settings to disk (creating parent directories if needed).
bool save_gemini_settings(const GeminiSettings& settings);

} // namespace eatstitch::ai
