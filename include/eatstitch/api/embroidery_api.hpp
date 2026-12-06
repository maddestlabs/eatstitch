#pragma once

#include "eatstitch/api/json.hpp"
#include "eatstitch/geom/raster_tracer.hpp"
#include "eatstitch/stitch/stitch_engine.hpp"
#include "eatstitch/stitch/stitch_plan.hpp"
#include "eatstitch/svg/svg_document.hpp"

#include <functional>
#include <string>
#include <vector>

namespace eatstitch {

struct UndoSnapshot {
    std::string svg_xml;
    int hoop_index = 0;
};

struct EmbroiderySessionHooks {
    // Bound to the host app's live document, plan, and hoop state.
    SvgDocument* svg_doc = nullptr;
    StitchPlan* plan = nullptr;
    StitchBounds* bounds = nullptr;
    bool* has_svg = nullptr;
    int* hoop_index = nullptr;
    bool* out_of_hoop = nullptr;
    StitchEngineOverrides* overrides = nullptr;

    // Called whenever a mutation recalculates the StitchPlan or changes the hoop.
    std::function<void(bool recenter_camera)> on_updated;
};

class EmbroideryAPI {
public:
    explicit EmbroideryAPI(EmbroiderySessionHooks hooks = {}) : hooks_(std::move(hooks)) {}

    void bind(EmbroiderySessionHooks hooks) { hooks_ = std::move(hooks); }

    // Transaction boundaries: wrap all tool calls of a single Gemini turn so Undo reverts the whole turn.
    void begin_transaction();
    void commit_transaction();
    void rollback_transaction();
    bool in_transaction() const noexcept { return in_transaction_; }

    // Undo / Redo history
    bool can_undo() const noexcept { return !undo_stack_.empty(); }
    bool can_redo() const noexcept { return !redo_stack_.empty(); }
    int undo_depth() const noexcept { return static_cast<int>(undo_stack_.size()); }
    void clear_history();
    bool undo();
    bool redo();
    bool rollback_to_depth(int target_depth);

    // Execute a named tool with JSON arguments.
    json::Value call_tool(const std::string& name, const json::Value& args);
    std::string call_tool_json(const std::string& name, const std::string& args_json);

    // Trace raw RGBA image bytes into clean embroidery SVG paths inside an undoable mutation.
    json::Value trace_rgba(const uint8_t* rgba, int width, int height, const TraceOptions& opts);
    std::string trace_rgba_json(const uint8_t* rgba, int width, int height, const std::string& opts_json);

    // Lays out pre-digitized Ink/Stitch font glyphs (`font.json` + glyph `.svg`) into the live SVG document.
    std::string add_inkstitch_text_json(const std::string& font_json,
                                        const std::string& font_svg,
                                        const std::string& opts_json);

    // Returns the Gemini REST API `functionDeclarations` array for all registered tools.
    static json::Value gemini_function_declarations();
    static std::string gemini_function_declarations_json();

private:
    EmbroiderySessionHooks hooks_;
    std::vector<UndoSnapshot> undo_stack_;
    std::vector<UndoSnapshot> redo_stack_;
    bool in_transaction_ = false;
    bool transaction_mutated_ = false;
    UndoSnapshot pending_snapshot_;
    static constexpr size_t kMaxUndoDepth = 40;

    UndoSnapshot capture_snapshot() const;
    bool restore_snapshot(const UndoSnapshot& snap);
    void record_mutation_before_edit();
    void restitch_and_notify(bool recenter_camera = false);

    // Tool implementations
    json::Value tool_get_document_summary();
    json::Value tool_get_element_details(const json::Value& args);
    json::Value tool_diagnose_design();
    json::Value tool_set_stitch_params(const json::Value& args);
    json::Value tool_set_thread_color(const json::Value& args);
    json::Value tool_set_stitch_type(const json::Value& args);
    json::Value tool_reorder_elements(const json::Value& args);
    json::Value tool_set_hoop(const json::Value& args);
    json::Value tool_replace_element_path(const json::Value& args);
    json::Value tool_add_path(const json::Value& args);
    json::Value tool_add_text(const json::Value& args);
    json::Value tool_add_shape(const json::Value& args);
    json::Value tool_delete_elements(const json::Value& args);
    json::Value tool_transform_elements(const json::Value& args);
    json::Value tool_fit_to_hoop(const json::Value& args);
    json::Value tool_boolean_op(const json::Value& args);
    json::Value tool_offset_element(const json::Value& args);
    json::Value tool_add_border(const json::Value& args);
    json::Value tool_optimize_stitch_order(const json::Value& args);
    json::Value tool_undo();
    json::Value tool_redo();

    json::Value build_compact_stats() const;
    json::Value build_diagnostics_array() const;
    std::vector<size_t> resolve_element_indices(const json::Value& ids_val) const;
};

} // namespace eatstitch
