#include "eatstitch/ai/gemini_client.hpp"

#include <utility>

#if defined(_WIN32)
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#include <winhttp.h>
#endif

namespace eatstitch::ai {

GeminiClient::GeminiClient(GeminiSettings settings) : settings_(std::move(settings)) {}

void GeminiClient::set_settings(GeminiSettings settings, bool persist) {
    settings_ = std::move(settings);
    if (persist) save_gemini_settings(settings_);
}

void GeminiClient::set_api_key(const std::string& key, bool persist) {
    settings_.api_key = key;
    if (persist) save_gemini_settings(settings_);
}

void GeminiClient::clear_history() {
    history_.clear();
}

std::string GeminiClient::default_system_instruction() {
    return
        "You are the Eatstitch embroidery copilot for an Ink/Stitch-compatible Brother machine embroidery app. "
        "Always use the provided tools to inspect the current design (get_document_summary, diagnose_design, get_element_details) "
        "before making assumptions about element IDs, bounds, or stitch settings. "
        "All dimensions are in physical millimeters (mm). "
        "Use add_text for plain/clean standard utility lettering/words (pass over_element_id to center over an element); "
        "for stylized, decorative, handwritten, or custom-font typography, prefer concept image generation and raster tracing. "
        "ALWAYS prefer add_shape (with replace_id when swapping an existing shape like star -> cross) for standard geometric shapes. "
        "Use fit_to_hoop to scale/center designs into a Brother hoop, add_border for satin/bean/running patch borders, "
        "offset_element for inset/outset contours, boolean_op for Clipper2 union/difference/intersection/xor, "
        "and optimize_stitch_order to group color blocks and minimize jump stitches. "
        "Use add_path / replace_element_path only for custom freeform paths, transform_elements to move/scale/rotate, and delete_elements to remove items. "
        "Keep replies concise, practical, and focused on stitch quality (density, underlay, pull compensation, jump stitches, Brother hoop fit, and thread colors).";
}

std::string GeminiClient::build_embroidery_concept_prompt(const std::string& user_prompt, int max_colors) {
    int colors = (max_colors < 2) ? 2 : (max_colors > 8 ? 8 : max_colors);
    return
        "Bold flat-color 2D vector enamel-pin / embroidered patch artwork of: " + user_prompt + ". "
        "STRICT EMBROIDERY PATCH REQUIREMENTS for clean vector tracing: "
        "use at most " + std::to_string(colors) + " solid flat thread colors with sharp crisp edges; "
        "pure solid white background (#FFFFFF) with generous margin around the centered subject; "
        "bold simple chunky shapes with thick clean strokes (no tiny speckles, no thin hairlines); "
        "if typography or lettering is included, render it with bold thick readable strokes suitable for machine embroidery; "
        "NO gradients, NO shading, NO drop shadows, NO halftone, NO photorealistic fabric or 3D thread texture.";
}

GeminiClient::HttpResult GeminiClient::post_json(const std::string& url, const std::string& body) const {
    HttpResult res;
#if defined(_WIN32)
    std::wstring wurl(url.begin(), url.end());
    URL_COMPONENTS comp{};
    comp.dwStructSize = sizeof(comp);
    wchar_t host[256]{};
    wchar_t path[1024]{};
    comp.lpszHostName = host;
    comp.dwHostNameLength = 256;
    comp.lpszUrlPath = path;
    comp.dwUrlPathLength = 1024;

    if (!WinHttpCrackUrl(wurl.c_str(), static_cast<DWORD>(wurl.size()), 0, &comp)) {
        res.error = "Invalid Gemini API URL.";
        return res;
    }

    HINTERNET session = WinHttpOpen(L"Eatstitch/0.1", WINHTTP_ACCESS_TYPE_DEFAULT_PROXY,
                                    WINHTTP_NO_PROXY_NAME, WINHTTP_NO_PROXY_BYPASS, 0);
    if (!session) {
        res.error = "WinHttpOpen failed.";
        return res;
    }

    HINTERNET connect = WinHttpConnect(session, host, comp.nPort, 0);
    if (!connect) {
        WinHttpCloseHandle(session);
        res.error = "WinHttpConnect failed.";
        return res;
    }

    DWORD flags = (comp.nScheme == INTERNET_SCHEME_HTTPS) ? WINHTTP_FLAG_SECURE : 0;
    HINTERNET req = WinHttpOpenRequest(connect, L"POST", path, nullptr,
                                       WINHTTP_NO_REFERER, WINHTTP_DEFAULT_ACCEPT_TYPES, flags);
    if (!req) {
        WinHttpCloseHandle(connect);
        WinHttpCloseHandle(session);
        res.error = "WinHttpOpenRequest failed.";
        return res;
    }

    DWORD timeout_ms = 30000;
    WinHttpSetOption(req, WINHTTP_OPTION_RECEIVE_TIMEOUT, &timeout_ms, sizeof(timeout_ms));

    std::wstring headers = L"Content-Type: application/json\r\n";
    BOOL sent = WinHttpSendRequest(req, headers.c_str(), static_cast<DWORD>(headers.size()),
                                   const_cast<char*>(body.data()), static_cast<DWORD>(body.size()),
                                   static_cast<DWORD>(body.size()), 0);

    if (!sent || !WinHttpReceiveResponse(req, nullptr)) {
        WinHttpCloseHandle(req);
        WinHttpCloseHandle(connect);
        WinHttpCloseHandle(session);
        res.error = "HTTP request failed or timed out.";
        return res;
    }

    DWORD status = 0;
    DWORD status_sz = sizeof(status);
    WinHttpQueryHeaders(req, WINHTTP_QUERY_STATUS_CODE | WINHTTP_QUERY_FLAG_NUMBER,
                        WINHTTP_HEADER_NAME_BY_INDEX, &status, &status_sz, WINHTTP_NO_HEADER_INDEX);
    res.status_code = static_cast<int>(status);

    DWORD bytes_read = 0;
    char buf[4096];
    do {
        if (!WinHttpReadData(req, buf, sizeof(buf), &bytes_read)) break;
        if (bytes_read > 0) res.body.append(buf, bytes_read);
    } while (bytes_read > 0);

    WinHttpCloseHandle(req);
    WinHttpCloseHandle(connect);
    WinHttpCloseHandle(session);

    res.ok = (res.status_code >= 200 && res.status_code < 300);
    if (!res.ok) {
        res.error = "Gemini API returned HTTP " + std::to_string(res.status_code);
    }
    return res;
#else
    (void)url;
    (void)body;
    res.error = "Native HTTP transport is not implemented on this platform (use Web fetch bridge).";
    return res;
#endif
}

ChatTurnResult GeminiClient::chat_turn(const std::string& user_message, EmbroideryAPI& api) {
    ChatTurnResult result;
    if (!has_api_key()) {
        result.error = "Gemini API key is not configured.";
        return result;
    }

    // Append user message to conversation history
    json::Value user_content = json::Value::object();
    user_content["role"] = "user";
    json::Value user_parts = json::Value::array();
    json::Value text_part = json::Value::object();
    text_part["text"] = user_message;
    user_parts.push_back(std::move(text_part));
    user_content["parts"] = std::move(user_parts);
    history_.push_back(std::move(user_content));

    if (history_.size() > kMaxHistoryEntries) {
        history_.erase(history_.begin(), history_.begin() + (history_.size() - kMaxHistoryEntries));
    }

    api.begin_transaction();

    const std::string endpoint =
        settings_.base_url + "/" + settings_.model + ":generateContent?key=" + settings_.api_key;

    for (int round = 0; round < kMaxToolRounds; ++round) {
        json::Value req = json::Value::object();

        json::Value contents = json::Value::array();
        for (const auto& entry : history_) contents.push_back(entry);
        req["contents"] = std::move(contents);

        json::Value sys = json::Value::object();
        json::Value sys_parts = json::Value::array();
        json::Value sys_text = json::Value::object();
        sys_text["text"] = default_system_instruction();
        sys_parts.push_back(std::move(sys_text));
        sys["parts"] = std::move(sys_parts);
        req["systemInstruction"] = std::move(sys);

        json::Value tools = json::Value::array();
        json::Value tool_obj = json::Value::object();
        tool_obj["functionDeclarations"] = EmbroideryAPI::gemini_function_declarations();
        tools.push_back(std::move(tool_obj));
        req["tools"] = std::move(tools);

        json::Value gen_cfg = json::Value::object();
        gen_cfg["temperature"] = 0.25;
        req["generationConfig"] = std::move(gen_cfg);

        HttpResult http = post_json(endpoint, json::stringify(req));
        if (!http.ok) {
            api.rollback_transaction();
            result.error = http.error;
            return result;
        }

        auto parsed = json::parse(http.body);
        if (!parsed.ok || !parsed.value.is_object()) {
            api.rollback_transaction();
            result.error = "Failed to parse Gemini response JSON.";
            return result;
        }

        const auto& candidates = parsed.value.get("candidates");
        if (!candidates.is_array() || candidates.size() == 0) {
            api.rollback_transaction();
            result.error = "Gemini returned no candidates.";
            return result;
        }

        const auto& model_content = candidates.as_array()[0].get("content");
        const auto& parts = model_content.get("parts");
        if (!parts.is_array()) {
            api.rollback_transaction();
            result.error = "Gemini response contained no content parts.";
            return result;
        }

        // Preserve model turn in history
        history_.push_back(model_content);

        // Execute any functionCall parts
        json::Value fn_response_parts = json::Value::array();
        std::string combined_text;
        for (const auto& part : parts.as_array()) {
            if (part.contains("text") && part.get("text").is_string()) {
                if (!combined_text.empty()) combined_text += "\n";
                combined_text += part.get("text").as_string();
            }
            if (part.contains("functionCall") && part.get("functionCall").is_object()) {
                const auto& fc = part.get("functionCall");
                std::string fn_name = fc.get("name").as_string();
                json::Value fn_args = fc.contains("args") ? fc.get("args") : json::Value::object();
                json::Value fn_res = api.call_tool(fn_name, fn_args);

                result.tool_calls.push_back({
                    fn_name,
                    json::stringify(fn_args),
                    json::stringify(fn_res)
                });

                json::Value resp_part = json::Value::object();
                json::Value fr = json::Value::object();
                fr["name"] = fn_name;
                fr["response"] = std::move(fn_res);
                resp_part["functionResponse"] = std::move(fr);
                fn_response_parts.push_back(std::move(resp_part));
            }
        }

        if (fn_response_parts.size() == 0) {
            api.commit_transaction();
            result.ok = true;
            result.reply_text = combined_text;
            return result;
        }

        // Feed functionResponse parts back to Gemini for the next round
        json::Value tool_turn = json::Value::object();
        tool_turn["role"] = "user";
        tool_turn["parts"] = std::move(fn_response_parts);
        history_.push_back(std::move(tool_turn));
    }

    api.commit_transaction();
    result.ok = true;
    result.reply_text = "Completed embroidery tool updates.";
    return result;
}

ConceptImageResult GeminiClient::generate_concept_image(const std::string& user_prompt,
                                                        int max_colors,
                                                        const std::string& ref_image_base64,
                                                        const std::string& ref_mime_type) {
    ConceptImageResult res;
    if (!has_api_key()) {
        res.error = "No Gemini API key configured.";
        return res;
    }

    const std::string img_model = settings_.image_model.empty() ? "gemini-2.5-flash-image" : settings_.image_model;
    const std::string url = settings_.base_url + "/" + img_model + ":generateContent?key=" + settings_.api_key;

    json::Value parts = json::Value::array();
    if (!ref_image_base64.empty()) {
        json::Value img_part = json::Value::object();
        json::Value inline_data = json::Value::object();
        inline_data["mimeType"] = ref_mime_type.empty() ? "image/png" : ref_mime_type;
        inline_data["data"] = ref_image_base64;
        img_part["inlineData"] = std::move(inline_data);
        parts.push_back(std::move(img_part));
    }

    json::Value text_part = json::Value::object();
    text_part["text"] = ref_image_base64.empty()
        ? build_embroidery_concept_prompt(user_prompt, max_colors)
        : ("Edit this flat-color embroidery concept artwork: " + user_prompt +
           ". Keep flat solid colors (max " + std::to_string(max_colors) +
           " colors), pure white background, bold simple shapes, no gradients, no drop shadows, no realistic thread texture.");
    parts.push_back(std::move(text_part));

    json::Value content = json::Value::object();
    content["role"] = "user";
    content["parts"] = std::move(parts);

    json::Value contents = json::Value::array();
    contents.push_back(std::move(content));

    json::Value modalities = json::Value::array();
    modalities.push_back("IMAGE");
    modalities.push_back("TEXT");

    json::Value gen_cfg = json::Value::object();
    gen_cfg["responseModalities"] = std::move(modalities);

    json::Value req = json::Value::object();
    req["contents"] = std::move(contents);
    req["generationConfig"] = std::move(gen_cfg);

    HttpResult http = post_json(url, json::stringify(req));
    if (!http.ok) {
        auto parsed = json::parse(http.body);
        if (parsed.ok && parsed.value.is_object() && parsed.value.contains("error")) {
            std::string api_msg = parsed.value.get("error").get("message").as_string();
            if (!api_msg.empty()) {
                res.error = api_msg;
                return res;
            }
        }
        res.error = http.error.empty() ? "Nano Banana image request failed." : http.error;
        return res;
    }

    auto parsed = json::parse(http.body);
    if (!parsed.ok || !parsed.value.is_object()) {
        res.error = "Invalid JSON response from Gemini image API.";
        return res;
    }

    const auto& candidates = parsed.value.get("candidates");
    if (!candidates.is_array() || candidates.size() == 0) {
        res.error = "Gemini image API returned no candidates.";
        return res;
    }
    const auto& out_parts = candidates.as_array()[0].get("content").get("parts");
    if (out_parts.is_array()) {
        for (const auto& p : out_parts.as_array()) {
            if (p.contains("text") && p.get("text").is_string()) {
                if (!res.caption_text.empty()) res.caption_text += "\n";
                res.caption_text += p.get("text").as_string();
            }
            if (p.contains("inlineData") && p.get("inlineData").is_object()) {
                const auto& idata = p.get("inlineData");
                res.mime_type = idata.get("mimeType").as_string_or("image/png");
                res.image_base64 = idata.get("data").as_string();
            }
        }
    }

    if (res.image_base64.empty()) {
        res.error = res.caption_text.empty() ? "No image returned by model." : res.caption_text;
        return res;
    }
    res.ok = true;
    return res;
}

} // namespace eatstitch::ai
