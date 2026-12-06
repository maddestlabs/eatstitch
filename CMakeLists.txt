cmake_minimum_required(VERSION 3.20)
project(eatstitch VERSION 0.1.0 LANGUAGES C CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
set(CMAKE_CXX_SCAN_FOR_MODULES OFF)

if(MSVC)
    add_compile_options(/W4 /O2 /permissive- /wd4244 /wd4267 /wd4324)
    add_compile_definitions(_CRT_SECURE_NO_WARNINGS NOMINMAX WIN32_LEAN_AND_MEAN)
elseif(EMSCRIPTEN)
    add_compile_options(-Wall -Wextra -O3 -fwasm-exceptions -flto)
    add_compile_definitions(NOMINMAX WIN32_LEAN_AND_MEAN)
else()
    add_compile_options(-Wall -Wextra -O3)
    add_compile_definitions(NOMINMAX WIN32_LEAN_AND_MEAN)
endif()

# 1. Bundled GLFW 3.4 Windowing (Desktop Native)
if(NOT EMSCRIPTEN)
    set(GLFW_BUILD_DOCS OFF CACHE BOOL "" FORCE)
    set(GLFW_BUILD_TESTS OFF CACHE BOOL "" FORCE)
    set(GLFW_BUILD_EXAMPLES OFF CACHE BOOL "" FORCE)
    set(GLFW_INSTALL OFF CACHE BOOL "" FORCE)
    add_subdirectory(third_party/glfw EXCLUDE_FROM_ALL)
endif()

# 2. Eatstitch Core Library (Headless: pugixml, Clipper2, StitchPlan, Machine I/O)
add_library(eatstitch_core STATIC
    third_party/pugixml/pugixml.cpp
    third_party/clipper2/src/clipper.engine.cpp
    third_party/clipper2/src/clipper.offset.cpp
    third_party/clipper2/src/clipper.rectclip.cpp
    third_party/clipper2/src/clipper.triangulation.cpp
    src/stitch/stitch_plan.cpp
    src/stitch/stitch_engine.cpp
    src/geom/stroke_font.cpp
    src/geom/inkstitch_font.cpp
    src/geom/raster_tracer.cpp
    src/svg/svg_document.cpp
    src/io/brother_palette.cpp
    src/io/pes_io.cpp
    src/api/json.cpp
    src/api/embroidery_api.cpp
    src/ai/gemini_settings.cpp
    src/ai/gemini_client.cpp
)
target_include_directories(eatstitch_core PUBLIC
    ${CMAKE_CURRENT_SOURCE_DIR}/include
    ${CMAKE_CURRENT_SOURCE_DIR}/third_party/pugixml
    ${CMAKE_CURRENT_SOURCE_DIR}/third_party/clipper2/include
)

# 3. Eatstitch Application (WebGPU Desktop + WebGPU WASM)
set(EATSTITCH_APP_SOURCES
    src/render/camera_2d.cpp
    src/render/stitch_renderer_wgpu.cpp
    src/main.cpp
)

if(EMSCRIPTEN)
    add_executable(eatstitch_web ${EATSTITCH_APP_SOURCES})
    target_compile_options(eatstitch_web PRIVATE -O3 -fwasm-exceptions -flto --use-port=emdawnwebgpu)
    target_compile_definitions(eatstitch_web PRIVATE NDEBUG EATSTITCH_ENABLE_WEBGPU)
    target_link_libraries(eatstitch_web PRIVATE eatstitch_core)

    set_target_properties(eatstitch_web PROPERTIES
        OUTPUT_NAME "eatstitch"
        SUFFIX ".html"
        LINK_FLAGS "-O3 -flto -fwasm-exceptions --use-port=emdawnwebgpu -sUSE_GLFW=3 -sNO_EXIT_RUNTIME=1 -sALLOW_MEMORY_GROWTH=1 -sSTACK_SIZE=2097152 -sINITIAL_MEMORY=67108864 -sEXPORTED_FUNCTIONS=['_main','_malloc','_free','_eatstitch_load_pes_from_web','_eatstitch_load_svg_from_web','_eatstitch_update_fill_params','_eatstitch_on_web_resize','_eatstitch_pan_touch','_eatstitch_zoom_touch','_eatstitch_set_sim_progress','_eatstitch_set_sim_playing','_eatstitch_set_show_jumps','_eatstitch_get_jump_count','_eatstitch_set_hoop_preset','_eatstitch_get_hoop_preset','_eatstitch_reset_camera','_eatstitch_get_stitch_count','_eatstitch_get_color_count','_eatstitch_get_width_mm','_eatstitch_get_height_mm','_eatstitch_is_out_of_hoop','_eatstitch_has_svg','_eatstitch_export_pes_size','_eatstitch_export_pes_data','_eatstitch_export_svg_size','_eatstitch_export_svg_data','_eatstitch_api_call','_eatstitch_api_declarations_json','_eatstitch_api_begin_transaction','_eatstitch_api_commit_transaction','_eatstitch_api_rollback_transaction','_eatstitch_api_undo','_eatstitch_api_redo','_eatstitch_api_can_undo','_eatstitch_api_can_redo','_eatstitch_api_undo_depth','_eatstitch_api_rollback_to_depth','_eatstitch_trace_rgba','_eatstitch_add_inkstitch_text','_eatstitch_get_camera_json','_eatstitch_get_elements_json','_eatstitch_pick_at_pixel','_eatstitch_query_region_pixels'] -sEXPORTED_RUNTIME_METHODS=['ccall','cwrap','HEAPU8','UTF8ToString'] --shell-file \"${CMAKE_CURRENT_SOURCE_DIR}/web/index.html\""
        LINK_DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/web/index.html"
    )
    add_custom_command(TARGET eatstitch_web POST_BUILD
        COMMAND ${CMAKE_COMMAND} -E copy_if_different
            "${CMAKE_BINARY_DIR}/eatstitch.html"
            "${CMAKE_BINARY_DIR}/index.html"
        COMMAND ${CMAKE_COMMAND} -E copy_if_different
            "${CMAKE_CURRENT_SOURCE_DIR}/web/eatstitch_ui.css"
            "${CMAKE_BINARY_DIR}/eatstitch_ui.css"
        COMMAND ${CMAKE_COMMAND} -E copy_if_different
            "${CMAKE_CURRENT_SOURCE_DIR}/web/eatstitch_ui.js"
            "${CMAKE_BINARY_DIR}/eatstitch_ui.js"
        COMMAND ${CMAKE_COMMAND} -E copy_directory
            "${CMAKE_CURRENT_SOURCE_DIR}/assets/fonts"
            "${CMAKE_BINARY_DIR}/fonts"
        COMMENT "Copying eatstitch.html, shared UI assets, and Ink/Stitch fonts to build-web"
    )
else()
    if(WIN32)
        add_executable(eatstitch WIN32 ${EATSTITCH_APP_SOURCES})
        if(MSVC)
            set_target_properties(eatstitch PROPERTIES
                LINK_FLAGS "/ENTRY:mainCRTStartup"
            )
        endif()
    else()
        add_executable(eatstitch ${EATSTITCH_APP_SOURCES})
    endif()

    target_include_directories(eatstitch PRIVATE
        ${CMAKE_CURRENT_SOURCE_DIR}/third_party/glfw/include
        ${CMAKE_CURRENT_SOURCE_DIR}/third_party/wgpu/include
    )
    target_compile_definitions(eatstitch PRIVATE EATSTITCH_ENABLE_WEBGPU)
    target_link_libraries(eatstitch PRIVATE eatstitch_core glfw)

    if(WIN32)
        set(WGPU_NATIVE_LIB "${CMAKE_CURRENT_SOURCE_DIR}/third_party/wgpu/lib/wgpu_native.dll.lib")
        set(WGPU_NATIVE_DLL "${CMAKE_CURRENT_SOURCE_DIR}/third_party/wgpu/lib/wgpu_native.dll")
        target_link_libraries(eatstitch PRIVATE
            user32 gdi32 shell32 ole32 opengl32 winhttp "${WGPU_NATIVE_LIB}"
        )
        add_custom_command(TARGET eatstitch POST_BUILD
            COMMAND ${CMAKE_COMMAND} -E copy_if_different
                "${WGPU_NATIVE_DLL}"
                "$<TARGET_FILE_DIR:eatstitch>/wgpu_native.dll"
            COMMENT "Copying wgpu_native.dll next to eatstitch.exe"
        )
    elseif(UNIX AND NOT APPLE)
        target_link_libraries(eatstitch PRIVATE pthread dl m)
    endif()
endif()
