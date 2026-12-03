#include "eatstitch/render/stitch_renderer.hpp"

#include <GLFW/glfw3.h>
#include <webgpu/webgpu.h>

#if defined(__EMSCRIPTEN__)
#include <emscripten.h>
#include <emscripten/html5.h>
#elif defined(_WIN32)
#define GLFW_EXPOSE_NATIVE_WIN32
#include <GLFW/glfw3native.h>
#include <windows.h>
#endif

#include <algorithm>
#include <cstdio>
#include <cstring>
#include <vector>

namespace eatstitch {

namespace {

struct alignas(16) FrameUniforms {
    float cam[4];      // cx_mm, cy_mm, px_per_mm, pad
    float viewport[4]; // w, h, sim_progress, show_jumps
    float hoop[4];     // hoop_w_mm, hoop_h_mm, out_of_hoop, pad
};

const char* kBgWgsl = R"(
struct FrameUniforms {
    cam : vec4<f32>,
    viewport : vec4<f32>,
    hoop : vec4<f32>,
};
@group(0) @binding(0) var<uniform> u : FrameUniforms;

struct VsOut {
    @builtin(position) pos : vec4<f32>,
    @location(0) ndc : vec2<f32>,
};

@vertex
fn vs_main(@builtin(vertex_index) vid : u32) -> VsOut {
    var pts = array<vec2<f32>, 3>(
        vec2<f32>(-1.0, -1.0),
        vec2<f32>( 3.0, -1.0),
        vec2<f32>(-1.0,  3.0)
    );
    var out : VsOut;
    out.ndc = pts[vid];
    out.pos = vec4<f32>(out.ndc, 0.0, 1.0);
    return out;
}

fn roundedBoxSdf(p : vec2<f32>, b : vec2<f32>, r : f32) -> f32 {
    let q = abs(p) - b + vec2<f32>(r);
    return length(max(q, vec2<f32>(0.0))) + min(max(q.x, q.y), 0.0) - r;
}

@fragment
fn fs_main(in : VsOut) -> @location(0) vec4<f32> {
    let pxOffset = vec2<f32>(in.ndc.x * 0.5 * u.viewport.x, -in.ndc.y * 0.5 * u.viewport.y);
    let mm = u.cam.xy + pxOffset / u.cam.z;

    let deskCol = vec3<f32>(0.085, 0.095, 0.11);
    var fabricCol = vec3<f32>(0.155, 0.165, 0.18);
    let weaveX = sin(mm.x * 16.0) * 0.5 + 0.5;
    let weaveY = sin(mm.y * 16.0) * 0.5 + 0.5;
    fabricCol += vec3<f32>(mix(weaveX, weaveY, 0.5) * 0.018);

    let halfHoop = 0.5 * u.hoop.xy;
    let hoopR = min(14.0, min(halfHoop.x, halfHoop.y) * 0.22);
    let dHoop = roundedBoxSdf(mm, halfHoop, hoopR);

    var col = select(deskCol, fabricCol, dHoop <= 0.0);

    if (dHoop <= 0.0) {
        let g10 = abs(fract(mm / 10.0 + vec2<f32>(0.5)) - vec2<f32>(0.5)) * 10.0 * u.cam.z;
        let line10 = 1.0 - smoothstep(0.4, 1.3, min(g10.x, g10.y));
        col = mix(col, vec3<f32>(0.24, 0.27, 0.31), line10 * 0.45);

        let axisPx = abs(mm) * u.cam.z;
        let axisLine = 1.0 - smoothstep(0.5, 1.5, min(axisPx.x, axisPx.y));
        col = mix(col, vec3<f32>(0.32, 0.48, 0.62), axisLine * 0.5);
    }

    let borderPx = abs(dHoop) * u.cam.z;
    let borderMask = 1.0 - smoothstep(0.8, 2.2, borderPx);
    let hoopCol = mix(vec3<f32>(0.48, 0.68, 0.85), vec3<f32>(0.95, 0.28, 0.24), u.hoop.z);
    col = mix(col, hoopCol, borderMask * 0.85);

    return vec4<f32>(col, 1.0);
}
)";

const char* kStitchWgsl = R"(
struct FrameUniforms {
    cam : vec4<f32>,
    viewport : vec4<f32>,
    hoop : vec4<f32>,
};
@group(0) @binding(0) var<uniform> u : FrameUniforms;

struct VsIn {
    @location(0) quad : vec2<f32>,
    @location(1) seg : vec4<f32>,
    @location(2) colorW : vec4<f32>,
    @location(3) stitchMeta : vec4<f32>,
};

struct VsOut {
    @builtin(position) pos : vec4<f32>,
    @location(0) uv : vec2<f32>,
    @location(1) color : vec3<f32>,
    @location(2) lenMm : f32,
    @location(3) isJump : f32,
};

@vertex
fn vs_main(in : VsIn) -> VsOut {
    var out : VsOut;
    let hidden = (in.stitchMeta.x > u.viewport.z) || (in.stitchMeta.y > 0.5 && u.viewport.w < 0.5);
    if (hidden) {
        out.pos = vec4<f32>(2.0, 2.0, 2.0, 1.0);
        out.uv = vec2<f32>(0.0);
        out.color = vec3<f32>(0.0);
        out.lenMm = 0.0;
        out.isJump = 0.0;
        return out;
    }

    let p0 = in.seg.xy;
    let p1 = in.seg.zw;
    let d = p1 - p0;
    let len = length(d);
    let dir = select(vec2<f32>(1.0, 0.0), d / len, len > 1e-4);
    let perp = vec2<f32>(-dir.y, dir.x);

    let minWidthMm = 1.25 / max(u.cam.z, 0.5);
    let w = max(in.colorW.w, minWidthMm);
    let capPad = w * 0.45;
    let totalLen = len + capPad * 2.0;

    let along = (in.quad.x + 0.5) * totalLen - capPad;
    let across = in.quad.y * w;
    let worldMm = p0 + dir * along + perp * across;

    let px = (worldMm - u.cam.xy) * u.cam.z;
    let ndc = vec2<f32>(px.x / (0.5 * u.viewport.x), -px.y / (0.5 * u.viewport.y));

    out.pos = vec4<f32>(ndc, 0.0, 1.0);
    out.uv = vec2<f32>(in.quad.x + 0.5, in.quad.y * 2.0);
    out.color = in.colorW.rgb;
    out.lenMm = totalLen;
    out.isJump = in.stitchMeta.y;
    return out;
}

@fragment
fn fs_main(in : VsOut) -> @location(0) vec4<f32> {
    if (in.isJump > 0.5) {
        let dash = fract(in.uv.x * max(2.0, in.lenMm * 1.2));
        if (dash > 0.55) { discard; }
        return vec4<f32>(in.color, 0.65);
    }

    let rAcross = abs(in.uv.y);
    let endCap = max(0.0, (abs(in.uv.x - 0.5) - 0.5) * 2.0);
    let dist = length(vec2<f32>(endCap, rAcross));
    if (dist > 1.0) { discard; }

    let cylZ = sqrt(max(0.0, 1.0 - rAcross * rAcross));
    let twist = sin(in.uv.x * in.lenMm * 14.0 + in.uv.y * 2.2) * 0.08;
    let needleDip = smoothstep(0.0, 0.14, in.uv.x) * smoothstep(1.0, 0.86, in.uv.x);

    let diffuse = 0.45 + 0.55 * cylZ;
    let sheen = pow(max(0.0, cylZ + twist), 6.0) * 0.32;
    let lit = in.color * diffuse * mix(0.68, 1.05, needleDip) + vec3<f32>(sheen);

    let alpha = 1.0 - smoothstep(0.84, 1.0, dist);
    return vec4<f32>(lit, alpha);
}
)";

WGPUShaderModule create_wgsl_module(WGPUDevice device, const char* code) {
    WGPUShaderSourceWGSL wgsl{};
    wgsl.chain.sType = WGPUSType_ShaderSourceWGSL;
    wgsl.code = {code, WGPU_STRLEN};

    WGPUShaderModuleDescriptor desc{};
    desc.nextInChain = &wgsl.chain;
    return wgpuDeviceCreateShaderModule(device, &desc);
}

class StitchRendererWGPU final : public StitchRenderer {
public:
    bool init(GLFWwindow* window, int fb_width, int fb_height) override {
        fb_w_ = std::max(1, fb_width);
        fb_h_ = std::max(1, fb_height);

        WGPUInstanceDescriptor inst_desc{};
        instance_ = wgpuCreateInstance(&inst_desc);
        if (!instance_) return false;

        // Create surface & acquire device
#if defined(__EMSCRIPTEN__)
        (void)window;
        device_ = emscripten_webgpu_get_device();
        if (!device_) {
            std::fprintf(stderr, "[Eatstitch WebGPU] Failed to get preinitialized browser WebGPU device.\n");
            return false;
        }
        WGPUEmscriptenSurfaceSourceCanvasHTMLSelector canvas_desc{};
        canvas_desc.chain.sType = WGPUSType_EmscriptenSurfaceSourceCanvasHTMLSelector;
        canvas_desc.selector = {"#canvas", WGPU_STRLEN};
        WGPUSurfaceDescriptor surf_desc{};
        surf_desc.nextInChain = &canvas_desc.chain;
        surface_ = wgpuInstanceCreateSurface(instance_, &surf_desc);
        if (!surface_) return false;
        queue_ = wgpuDeviceGetQueue(device_);
        surface_format_ = WGPUTextureFormat_BGRA8Unorm;
#elif defined(_WIN32)
        WGPUSurfaceSourceWindowsHWND hwnd_desc{};
        hwnd_desc.chain.sType = WGPUSType_SurfaceSourceWindowsHWND;
        hwnd_desc.hinstance = GetModuleHandle(nullptr);
        hwnd_desc.hwnd = glfwGetWin32Window(window);
        WGPUSurfaceDescriptor surf_desc{};
        surf_desc.nextInChain = &hwnd_desc.chain;
        surface_ = wgpuInstanceCreateSurface(instance_, &surf_desc);
        if (!surface_) return false;

        // Request adapter synchronously (wgpu-native requires AllowProcessEvents + ProcessEvents)
        struct AdapterState { WGPUAdapter adapter = nullptr; bool done = false; } astate;
        WGPURequestAdapterOptions aopts{};
        aopts.compatibleSurface = surface_;
        aopts.powerPreference = WGPUPowerPreference_HighPerformance;
        WGPURequestAdapterCallbackInfo acb{};
        acb.mode = WGPUCallbackMode_AllowProcessEvents;
        acb.userdata1 = &astate;
        acb.callback = [](WGPURequestAdapterStatus status, WGPUAdapter adapter, WGPUStringView, void* ud1, void*) {
            auto* s = static_cast<AdapterState*>(ud1);
            if (status == WGPURequestAdapterStatus_Success) s->adapter = adapter;
            s->done = true;
        };
        wgpuInstanceRequestAdapter(instance_, &aopts, acb);
        wgpuInstanceProcessEvents(instance_);
        adapter_ = astate.adapter;
        if (!adapter_) {
            std::fprintf(stderr, "[Eatstitch WebGPU] Failed to acquire WGPUAdapter.\n");
            return false;
        }

        // Request device
        struct DeviceState { WGPUDevice device = nullptr; bool done = false; } dstate;
        WGPUDeviceDescriptor ddesc{};
        ddesc.uncapturedErrorCallbackInfo.callback = [](WGPUDevice const*, WGPUErrorType type, WGPUStringView msg, void*, void*) {
            std::fprintf(stderr, "[Eatstitch WebGPU Error %d] %.*s\n",
                         static_cast<int>(type), static_cast<int>(msg.length), msg.data ? msg.data : "");
            std::string text(msg.data ? msg.data : "Unknown WebGPU error", msg.data ? msg.length : 20);
            MessageBoxA(nullptr, text.c_str(), "Eatstitch WebGPU Error", MB_OK | MB_ICONERROR);
        };
        WGPURequestDeviceCallbackInfo dcb{};
        dcb.mode = WGPUCallbackMode_AllowProcessEvents;
        dcb.userdata1 = &dstate;
        dcb.callback = [](WGPURequestDeviceStatus status, WGPUDevice device, WGPUStringView, void* ud1, void*) {
            auto* s = static_cast<DeviceState*>(ud1);
            if (status == WGPURequestDeviceStatus_Success) s->device = device;
            s->done = true;
        };
        wgpuAdapterRequestDevice(adapter_, &ddesc, dcb);
        wgpuInstanceProcessEvents(instance_);
        device_ = dstate.device;
        if (!device_) {
            std::fprintf(stderr, "[Eatstitch WebGPU] Failed to acquire WGPUDevice.\n");
            return false;
        }

        queue_ = wgpuDeviceGetQueue(device_);

        // Query preferred surface format (prefer UNORM for direct sRGB thread colors)
        WGPUSurfaceCapabilities caps{};
        wgpuSurfaceGetCapabilities(surface_, adapter_, &caps);
        surface_format_ = WGPUTextureFormat_BGRA8Unorm;
        bool found_unorm = false;
        for (size_t i = 0; i < caps.formatCount; ++i) {
            if (caps.formats[i] == WGPUTextureFormat_BGRA8Unorm ||
                caps.formats[i] == WGPUTextureFormat_RGBA8Unorm) {
                surface_format_ = caps.formats[i];
                found_unorm = true;
                break;
            }
        }
        if (!found_unorm && caps.formatCount > 0) {
            surface_format_ = caps.formats[0];
        }
        wgpuSurfaceCapabilitiesFreeMembers(caps);
#else
        (void)window;
        return false;
#endif

        configure_surface();
        create_resources();
        return true;
    }

    void resize(int fb_width, int fb_height) override {
        fb_w_ = std::max(1, fb_width);
        fb_h_ = std::max(1, fb_height);
        configure_surface();
    }

    void upload_plan(const StitchPlan& plan) override {
        std::vector<StitchInstance> instances = build_stitch_instances(plan);
        instance_count_ = static_cast<uint32_t>(instances.size());
        if (instance_buf_) {
            wgpuBufferRelease(instance_buf_);
            instance_buf_ = nullptr;
        }
        size_t byte_size = std::max<size_t>(sizeof(StitchInstance), instances.size() * sizeof(StitchInstance));
        WGPUBufferDescriptor desc{};
        desc.size = byte_size;
        desc.usage = WGPUBufferUsage_Vertex | WGPUBufferUsage_CopyDst;
        instance_buf_ = wgpuDeviceCreateBuffer(device_, &desc);
        if (!instances.empty()) {
            wgpuQueueWriteBuffer(queue_, instance_buf_, 0, instances.data(), instances.size() * sizeof(StitchInstance));
        }
    }

    void render(const RenderFrameParams& params) override {
        if (!device_ || !surface_) return;

        WGPUSurfaceTexture surf_tex{};
        wgpuSurfaceGetCurrentTexture(surface_, &surf_tex);
        if (surf_tex.status != WGPUSurfaceGetCurrentTextureStatus_SuccessOptimal &&
            surf_tex.status != WGPUSurfaceGetCurrentTextureStatus_SuccessSuboptimal) {
            if (surf_tex.texture) wgpuTextureRelease(surf_tex.texture);
            return;
        }

        FrameUniforms u{};
        u.cam[0] = params.camera.center_x_mm;
        u.cam[1] = params.camera.center_y_mm;
        u.cam[2] = params.camera.px_per_mm;
        u.viewport[0] = static_cast<float>(fb_w_);
        u.viewport[1] = static_cast<float>(fb_h_);
        u.viewport[2] = params.sim_progress;
        u.viewport[3] = params.show_jumps ? 1.0f : 0.0f;
        u.hoop[0] = params.hoop_w_mm;
        u.hoop[1] = params.hoop_h_mm;
        u.hoop[2] = params.out_of_hoop ? 1.0f : 0.0f;
        wgpuQueueWriteBuffer(queue_, uniform_buf_, 0, &u, sizeof(u));

        WGPUTextureViewDescriptor view_desc{};
        view_desc.format = surface_format_;
        view_desc.dimension = WGPUTextureViewDimension_2D;
        view_desc.baseMipLevel = 0;
        view_desc.mipLevelCount = 1;
        view_desc.baseArrayLayer = 0;
        view_desc.arrayLayerCount = 1;
        view_desc.aspect = WGPUTextureAspect_All;
        WGPUTextureView view = wgpuTextureCreateView(surf_tex.texture, &view_desc);
        if (!view) {
            wgpuTextureRelease(surf_tex.texture);
            return;
        }
        WGPUCommandEncoder enc = wgpuDeviceCreateCommandEncoder(device_, nullptr);

        WGPURenderPassColorAttachment color_att{};
        color_att.view = view;
        color_att.depthSlice = WGPU_DEPTH_SLICE_UNDEFINED;
        color_att.loadOp = WGPULoadOp_Clear;
        color_att.storeOp = WGPUStoreOp_Store;
        color_att.clearValue = {0.085, 0.095, 0.11, 1.0};

        WGPURenderPassDescriptor rp_desc{};
        rp_desc.colorAttachmentCount = 1;
        rp_desc.colorAttachments = &color_att;

        WGPURenderPassEncoder pass = wgpuCommandEncoderBeginRenderPass(enc, &rp_desc);

        // 1. Fabric + Hoop background
        if (bg_pipeline_ && bind_group_) {
            wgpuRenderPassEncoderSetPipeline(pass, bg_pipeline_);
            wgpuRenderPassEncoderSetBindGroup(pass, 0, bind_group_, 0, nullptr);
            wgpuRenderPassEncoderDraw(pass, 3, 1, 0, 0);
        }

        // 2. Instanced 3D stitches
        if (stitch_pipeline_ && bind_group_ && instance_count_ > 0 && instance_buf_) {
            wgpuRenderPassEncoderSetPipeline(pass, stitch_pipeline_);
            wgpuRenderPassEncoderSetBindGroup(pass, 0, bind_group_, 0, nullptr);
            wgpuRenderPassEncoderSetVertexBuffer(pass, 0, quad_buf_, 0, 12 * sizeof(float));
            wgpuRenderPassEncoderSetVertexBuffer(pass, 1, instance_buf_, 0,
                                                 static_cast<uint64_t>(instance_count_) * sizeof(StitchInstance));
            wgpuRenderPassEncoderDraw(pass, 6, instance_count_, 0, 0);
        }

        wgpuRenderPassEncoderEnd(pass);
        wgpuRenderPassEncoderRelease(pass);

        WGPUCommandBuffer cmd = wgpuCommandEncoderFinish(enc, nullptr);
        wgpuQueueSubmit(queue_, 1, &cmd);
        wgpuCommandBufferRelease(cmd);
        wgpuCommandEncoderRelease(enc);

#ifndef __EMSCRIPTEN__
        wgpuSurfacePresent(surface_);
#endif
        wgpuTextureViewRelease(view);
        wgpuTextureRelease(surf_tex.texture);
    }

    void shutdown() override {
        if (instance_buf_) wgpuBufferRelease(instance_buf_);
        if (quad_buf_) wgpuBufferRelease(quad_buf_);
        if (uniform_buf_) wgpuBufferRelease(uniform_buf_);
        if (bind_group_) wgpuBindGroupRelease(bind_group_);
        if (stitch_pipeline_) wgpuRenderPipelineRelease(stitch_pipeline_);
        if (bg_pipeline_) wgpuRenderPipelineRelease(bg_pipeline_);
        if (queue_) wgpuQueueRelease(queue_);
        if (device_) wgpuDeviceRelease(device_);
        if (adapter_) wgpuAdapterRelease(adapter_);
        if (surface_) wgpuSurfaceRelease(surface_);
        if (instance_) wgpuInstanceRelease(instance_);
    }

private:
    void configure_surface() {
        if (!device_ || !surface_) return;
        WGPUSurfaceConfiguration cfg{};
        cfg.device = device_;
        cfg.format = surface_format_;
        cfg.usage = WGPUTextureUsage_RenderAttachment;
        cfg.width = static_cast<uint32_t>(fb_w_);
        cfg.height = static_cast<uint32_t>(fb_h_);
        cfg.presentMode = WGPUPresentMode_Fifo;
        cfg.alphaMode = WGPUCompositeAlphaMode_Auto;
        wgpuSurfaceConfigure(surface_, &cfg);
    }

    void create_resources() {
        // Uniform buffer
        WGPUBufferDescriptor udesc{};
        udesc.size = sizeof(FrameUniforms);
        udesc.usage = WGPUBufferUsage_Uniform | WGPUBufferUsage_CopyDst;
        uniform_buf_ = wgpuDeviceCreateBuffer(device_, &udesc);

        // Quad vertex buffer
        const float quad_verts[12] = {
            -0.5f, -0.5f,  0.5f, -0.5f,  0.5f,  0.5f,
            -0.5f, -0.5f,  0.5f,  0.5f, -0.5f,  0.5f,
        };
        WGPUBufferDescriptor qdesc{};
        qdesc.size = sizeof(quad_verts);
        qdesc.usage = WGPUBufferUsage_Vertex | WGPUBufferUsage_CopyDst;
        quad_buf_ = wgpuDeviceCreateBuffer(device_, &qdesc);
        wgpuQueueWriteBuffer(queue_, quad_buf_, 0, quad_verts, sizeof(quad_verts));

        // Shared bind group layout
        WGPUBindGroupLayoutEntry bgl_entry{};
        bgl_entry.binding = 0;
        bgl_entry.visibility = WGPUShaderStage_Vertex | WGPUShaderStage_Fragment;
        bgl_entry.buffer.type = WGPUBufferBindingType_Uniform;
        bgl_entry.buffer.minBindingSize = sizeof(FrameUniforms);

        WGPUBindGroupLayoutDescriptor bgl_desc{};
        bgl_desc.entryCount = 1;
        bgl_desc.entries = &bgl_entry;
        WGPUBindGroupLayout bgl = wgpuDeviceCreateBindGroupLayout(device_, &bgl_desc);

        WGPUBindGroupEntry bg_entry{};
        bg_entry.binding = 0;
        bg_entry.buffer = uniform_buf_;
        bg_entry.size = sizeof(FrameUniforms);
        WGPUBindGroupDescriptor bg_desc{};
        bg_desc.layout = bgl;
        bg_desc.entryCount = 1;
        bg_desc.entries = &bg_entry;
        bind_group_ = wgpuDeviceCreateBindGroup(device_, &bg_desc);

        WGPUPipelineLayoutDescriptor pl_desc{};
        pl_desc.bindGroupLayoutCount = 1;
        pl_desc.bindGroupLayouts = &bgl;
        WGPUPipelineLayout pl = wgpuDeviceCreatePipelineLayout(device_, &pl_desc);

        // Alpha blend state
        WGPUBlendState blend{};
        blend.color.srcFactor = WGPUBlendFactor_SrcAlpha;
        blend.color.dstFactor = WGPUBlendFactor_OneMinusSrcAlpha;
        blend.color.operation = WGPUBlendOperation_Add;
        blend.alpha.srcFactor = WGPUBlendFactor_One;
        blend.alpha.dstFactor = WGPUBlendFactor_OneMinusSrcAlpha;
        blend.alpha.operation = WGPUBlendOperation_Add;

        WGPUColorTargetState color_target{};
        color_target.format = surface_format_;
        color_target.blend = &blend;
        color_target.writeMask = WGPUColorWriteMask_All;

        // 1. Background pipeline
        {
            WGPUShaderModule mod = create_wgsl_module(device_, kBgWgsl);
            WGPUFragmentState frag{};
            frag.module = mod;
            frag.entryPoint = {"fs_main", WGPU_STRLEN};
            frag.targetCount = 1;
            frag.targets = &color_target;

            WGPURenderPipelineDescriptor rp{};
            rp.layout = pl;
            rp.vertex.module = mod;
            rp.vertex.entryPoint = {"vs_main", WGPU_STRLEN};
            rp.primitive.topology = WGPUPrimitiveTopology_TriangleList;
            rp.primitive.frontFace = WGPUFrontFace_CCW;
            rp.primitive.cullMode = WGPUCullMode_None;
            rp.multisample.count = 1;
            rp.multisample.mask = 0xFFFFFFFFu;
            rp.fragment = &frag;
            bg_pipeline_ = wgpuDeviceCreateRenderPipeline(device_, &rp);
            wgpuShaderModuleRelease(mod);
        }

        // 2. Instanced stitch pipeline
        {
            WGPUShaderModule mod = create_wgsl_module(device_, kStitchWgsl);

            WGPUVertexAttribute quad_attr{};
            quad_attr.format = WGPUVertexFormat_Float32x2;
            quad_attr.offset = 0;
            quad_attr.shaderLocation = 0;

            WGPUVertexAttribute inst_attrs[3]{};
            inst_attrs[0].format = WGPUVertexFormat_Float32x4;
            inst_attrs[0].offset = 0;
            inst_attrs[0].shaderLocation = 1;
            inst_attrs[1].format = WGPUVertexFormat_Float32x4;
            inst_attrs[1].offset = 16;
            inst_attrs[1].shaderLocation = 2;
            inst_attrs[2].format = WGPUVertexFormat_Float32x4;
            inst_attrs[2].offset = 32;
            inst_attrs[2].shaderLocation = 3;

            WGPUVertexBufferLayout vbls[2]{};
            vbls[0].arrayStride = 2 * sizeof(float);
            vbls[0].stepMode = WGPUVertexStepMode_Vertex;
            vbls[0].attributeCount = 1;
            vbls[0].attributes = &quad_attr;

            vbls[1].arrayStride = sizeof(StitchInstance);
            vbls[1].stepMode = WGPUVertexStepMode_Instance;
            vbls[1].attributeCount = 3;
            vbls[1].attributes = inst_attrs;

            WGPUFragmentState frag{};
            frag.module = mod;
            frag.entryPoint = {"fs_main", WGPU_STRLEN};
            frag.targetCount = 1;
            frag.targets = &color_target;

            WGPURenderPipelineDescriptor rp{};
            rp.layout = pl;
            rp.vertex.module = mod;
            rp.vertex.entryPoint = {"vs_main", WGPU_STRLEN};
            rp.vertex.bufferCount = 2;
            rp.vertex.buffers = vbls;
            rp.primitive.topology = WGPUPrimitiveTopology_TriangleList;
            rp.primitive.frontFace = WGPUFrontFace_CCW;
            rp.primitive.cullMode = WGPUCullMode_None;
            rp.multisample.count = 1;
            rp.multisample.mask = 0xFFFFFFFFu;
            rp.fragment = &frag;
            stitch_pipeline_ = wgpuDeviceCreateRenderPipeline(device_, &rp);
            wgpuShaderModuleRelease(mod);
        }

        wgpuPipelineLayoutRelease(pl);
        wgpuBindGroupLayoutRelease(bgl);
    }

    int fb_w_ = 1280;
    int fb_h_ = 720;
    WGPUInstance instance_ = nullptr;
    WGPUSurface surface_ = nullptr;
    WGPUAdapter adapter_ = nullptr;
    WGPUDevice device_ = nullptr;
    WGPUQueue queue_ = nullptr;
    WGPUTextureFormat surface_format_ = WGPUTextureFormat_BGRA8Unorm;

    WGPUBuffer uniform_buf_ = nullptr;
    WGPUBuffer quad_buf_ = nullptr;
    WGPUBuffer instance_buf_ = nullptr;
    WGPUBindGroup bind_group_ = nullptr;
    WGPURenderPipeline bg_pipeline_ = nullptr;
    WGPURenderPipeline stitch_pipeline_ = nullptr;
    uint32_t instance_count_ = 0;
};

} // namespace

std::unique_ptr<StitchRenderer> create_stitch_renderer() {
    return std::make_unique<StitchRendererWGPU>();
}

} // namespace eatstitch
