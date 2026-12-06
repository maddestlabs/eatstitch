cmake_minimum_required(VERSION 3.20)
project(eatstitch_webgl_project VERSION 0.1.0 LANGUAGES C CXX)

if(NOT EMSCRIPTEN)
    message(FATAL_ERROR "web-webgl/CMakeLists.txt is an Emscripten-only WebGL2 build project. Run via emcmake cmake.")
endif()

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
set(CMAKE_CXX_SCAN_FOR_MODULES OFF)

get_filename_component(EATSTITCH_ROOT "${CMAKE_CURRENT_SOURCE_DIR}/.." ABSOLUTE)

# Safari 15.2+ / older iPad compatible flags:
# - Omit -msimd128 (WASM SIMD requires Safari 16.4+)
# - Single-threaded (no -pthread / SharedArrayBuffer / COOP-COEP requirement)
# - -fwasm-exceptions (supported in Safari 15.2+, Chrome 95+, Firefox 100+)
add_compile_options(-Wall -Wextra -O3 -fwasm-exceptions -flto)
add_compile_definitions(NOMINMAX WIN32_LEAN_AND_MEAN)

# 1. Eatstitch Core Library
add_library(eatstitch_core STATIC
    ${EATSTITCH_ROOT}/third_party/pugixml/pugixml.cpp
    ${EATSTITCH_ROOT}/third_party/clipper2/src/clipper.engine.cpp
    ${EATSTITCH_ROOT}/third_party/clipper2/src/clipper.offset.cpp
    ${EATSTITCH_ROOT}/third_party/clipper2/src/clipper.rectclip.cpp
    ${EATSTITCH_ROOT}/third_party/clipper2/src/clipper.triangulation.cpp
    ${EATSTITCH_ROOT}/src/stitch/stitch_plan.cpp
    ${EATSTITCH_ROOT}/src/stitch/stitch_engine.cpp
    ${EATSTITCH_ROOT}/src/geom/stroke_font.cpp
    ${EATSTITCH_ROOT}/src/geom/inkstitch_font.cpp
    ${EATSTITCH_ROOT}/src/geom/raster_tracer.cpp
    ${EATSTITCH_ROOT}/src/svg/svg_document.cpp
    ${EATSTITCH_ROOT}/src/io/brother_palette.cpp
    ${EATSTITCH_ROOT}/src/io/pes_io.cpp
    ${EATSTITCH_ROOT}/src/api/json.cpp
    ${EATSTITCH_ROOT}/src/api/embroidery_api.cpp
)
target_include_directories(eatstitch_core PUBLIC
    ${EATSTITCH_ROOT}/include
    ${EATSTITCH_ROOT}/third_party/pugixml
    ${EATSTITCH_ROOT}/third_party/clipper2/include
)

# 2. Standalone WebGL2 Application (Safari 15.2+ / iPadOS)
add_executable(eatstitch_webgl
    ${EATSTITCH_ROOT}/src/render/camera_2d.cpp
    ${EATSTITCH_ROOT}/src/render/stitch_renderer_webgl.cpp
    ${EATSTITCH_ROOT}/src/main.cpp
)
target_compile_options(eatstitch_webgl PRIVATE -O3 -fwasm-exceptions -flto)
target_compile_definitions(eatstitch_webgl PRIVATE NDEBUG EATSTITCH_ENABLE_WEBGL2)
target_link_libraries(eatstitch_webgl PRIVATE eatstitch_core)

set_target_properties(eatstitch_webgl PROPERTIES
    OUTPUT_NAME "eatstitch"
    SUFFIX ".html"
    LINK_FLAGS "-O3 -flto -fwasm-exceptions -sUSE_WEBGL2=1 -sFULL_ES3=1 -sUSE_GLFW=3 -sNO_EXIT_RUNTIME=1 -sALLOW_MEMORY_GROWTH=1 -sSTACK_SIZE=2097152 -sINITIAL_MEMORY=33554432 -sEXPORTED_FUNCTIONS=['_main','_malloc','_free','_eatstitch_load_pes_from_web','_eatstitch_load_svg_from_web','_eatstitch_update_fill_params','_eatstitch_on_web_resize','_eatstitch_pan_touch','_eatstitch_zoom_touch','_eatstitch_set_sim_progress','_eatstitch_set_sim_playing','_eatstitch_set_show_jumps','_eatstitch_get_jump_count','_eatstitch_set_hoop_preset','_eatstitch_get_hoop_preset','_eatstitch_reset_camera','_eatstitch_get_stitch_count','_eatstitch_get_color_count','_eatstitch_get_width_mm','_eatstitch_get_height_mm','_eatstitch_is_out_of_hoop','_eatstitch_has_svg','_eatstitch_export_pes_size','_eatstitch_export_pes_data','_eatstitch_export_svg_size','_eatstitch_export_svg_data','_eatstitch_api_call','_eatstitch_api_declarations_json','_eatstitch_api_begin_transaction','_eatstitch_api_commit_transaction','_eatstitch_api_rollback_transaction','_eatstitch_api_undo','_eatstitch_api_redo','_eatstitch_api_can_undo','_eatstitch_api_can_redo','_eatstitch_api_undo_depth','_eatstitch_api_rollback_to_depth','_eatstitch_trace_rgba','_eatstitch_add_inkstitch_text','_eatstitch_get_camera_json','_eatstitch_get_elements_json','_eatstitch_pick_at_pixel','_eatstitch_query_region_pixels'] -sEXPORTED_RUNTIME_METHODS=['ccall','cwrap','HEAPU8','UTF8ToString'] --shell-file \"${CMAKE_CURRENT_SOURCE_DIR}/index.html\""
    LINK_DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/index.html"
)

add_custom_command(TARGET eatstitch_webgl POST_BUILD
    COMMAND ${CMAKE_COMMAND} -E copy_if_different
        "${CMAKE_BINARY_DIR}/eatstitch.html"
        "${CMAKE_BINARY_DIR}/index.html"
    COMMAND ${CMAKE_COMMAND} -E copy_if_different
        "${EATSTITCH_ROOT}/web/eatstitch_ui.css"
        "${CMAKE_BINARY_DIR}/eatstitch_ui.css"
    COMMAND ${CMAKE_COMMAND} -E copy_if_different
        "${EATSTITCH_ROOT}/web/eatstitch_ui.js"
        "${CMAKE_BINARY_DIR}/eatstitch_ui.js"
    COMMAND ${CMAKE_COMMAND} -E copy_directory
        "${EATSTITCH_ROOT}/assets/fonts"
        "${CMAKE_BINARY_DIR}/fonts"
    COMMENT "Copying eatstitch.html, shared UI assets, and Ink/Stitch fonts to WebGL2 build"
)
