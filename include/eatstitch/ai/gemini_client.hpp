#pragma once

#include "eatstitch/ai/gemini_settings.hpp"
#include "eatstitch/api/embroidery_api.hpp"
#include "eatstitch/api/json.hpp"

#include <string>
#include <vector>

namespace eatstitch::ai {

struct ToolCallLog {
    std::string name;
    std::string args_json;
    std::string response_json;
};

struct ChatTurnResult {
    bool ok = false;
    std::string reply_text;
    std::string error;
    std::vector<ToolCallLog> tool_calls;
};

struct ConceptImageResult {
    bool ok = false;
    std::string mime_type;
    std::string image_base64;
    std::string caption_text;
    std::string error;
};

class GeminiClient {
public:
    explicit GeminiClient(GeminiSettings settings = load_gemini_settings());

    const GeminiSettings& settings() const noexcept { return settings_; }
    void set_settings(GeminiSettings settings, bool persist = true);
    void set_api_key(const std::string& key, bool persist = true);
    bool has_api_key() const noexcept { return settings_.has_api_key(); }

    void clear_history();

    // Runs a full conversational turn with native Gemini Function Calling against EmbroideryAPI.
    // All mutations within the turn are wrapped in a single undoable transaction.
    ChatTurnResult chat_turn(const std::string& user_message, EmbroideryAPI& api);

    // Generates or refines flat-color embroidery concept artwork via Nano Banana (Gemini native image gen).
    ConceptImageResult generate_concept_image(const std::string& user_prompt,
                                              int max_colors = 5,
                                              const std::string& ref_image_base64 = "",
                                              const std::string& ref_mime_type = "image/png");

    static std::string default_system_instruction();
    static std::string build_embroidery_concept_prompt(const std::string& user_prompt, int max_colors = 5);

private:
    GeminiSettings settings_;
    std::vector<json::Value> history_;
    static constexpr int kMaxToolRounds = 6;
    static constexpr size_t kMaxHistoryEntries = 24;

    struct HttpResult {
        bool ok = false;
        int status_code = 0;
        std::string body;
        std::string error;
    };

    HttpResult post_json(const std::string& url, const std::string& body) const;
};

} // namespace eatstitch::ai
