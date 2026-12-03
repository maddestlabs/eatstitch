#include "eatstitch/render/stitch_renderer.hpp"

#include <GLES3/gl3.h>
#include <GLFW/glfw3.h>

#include <algorithm>
#include <cstdio>
#include <vector>

namespace eatstitch {

namespace {

const char* kBgVertSrc = R"(#version 300 es
precision highp float;
const vec2 kPos[3] = vec2[3](
    vec2(-1.0, -1.0),
    vec2( 3.0, -1.0),
    vec2(-1.0,  3.0)
);
out vec2 vNdc;
void main() {
    vNdc = kPos[gl_VertexID];
    gl_Position = vec4(vNdc, 0.0, 1.0);
}
)";

const char* kBgFragSrc = R"(#version 300 es
precision highp float;
in vec2 vNdc;
out vec4 fragColor;

uniform vec4 uCam;       // cx_mm, cy_mm, px_per_mm, aspect_unused
uniform vec2 uViewport;  // width_px, height_px
uniform vec4 uHoop;      // hoop_w_mm, hoop_h_mm, out_of_hoop (0/1), pad

float roundedBoxSdf(vec2 p, vec2 b, float r) {
    vec2 q = abs(p) - b + vec2(r);
    return length(max(q, 0.0)) + min(max(q.x, q.y), 0.0) - r;
}

void main() {
    // Convert NDC to pixel offset (Y-down world mm)
    vec2 pxOffset = vec2(vNdc.x * 0.5 * uViewport.x, -vNdc.y * 0.5 * uViewport.y);
    vec2 mm = uCam.xy + pxOffset / uCam.z;

    // Subtle woven fabric base
    vec3 deskCol = vec3(0.085, 0.095, 0.11);
    vec3 fabricCol = vec3(0.155, 0.165, 0.18);
    float weaveX = sin(mm.x * 16.0) * 0.5 + 0.5;
    float weaveY = sin(mm.y * 16.0) * 0.5 + 0.5;
    float weave = mix(weaveX, weaveY, 0.5) * 0.018;
    fabricCol += vec3(weave);

    vec2 halfHoop = 0.5 * uHoop.xy;
    float hoopR = min(14.0, min(halfHoop.x, halfHoop.y) * 0.22);
    float dHoop = roundedBoxSdf(mm, halfHoop, hoopR);

    vec3 col = (dHoop <= 0.0) ? fabricCol : deskCol;

    // 10mm grid + 1mm subtle subdivisions inside hoop
    if (dHoop <= 0.0) {
        vec2 g10 = abs(fract(mm / 10.0 + 0.5) - 0.5) * 10.0 * uCam.z;
        float line10 = 1.0 - smoothstep(0.4, 1.3, min(g10.x, g10.y));
        col = mix(col, vec3(0.24, 0.27, 0.31), line10 * 0.45);

        // Center crosshairs
        vec2 axisPx = abs(mm) * uCam.z;
        float axisLine = 1.0 - smoothstep(0.5, 1.5, min(axisPx.x, axisPx.y));
        col = mix(col, vec3(0.32, 0.48, 0.62), axisLine * 0.5);
    }

    // Brother hoop ring border
    float borderPx = abs(dHoop) * uCam.z;
    float borderMask = 1.0 - smoothstep(0.8, 2.2, borderPx);
    vec3 okBorder = vec3(0.48, 0.68, 0.85);
    vec3 warnBorder = vec3(0.95, 0.28, 0.24);
    vec3 hoopCol = mix(okBorder, warnBorder, uHoop.z);
    col = mix(col, hoopCol, borderMask * 0.85);

    fragColor = vec4(col, 1.0);
}
)";

const char* kStitchVertSrc = R"(#version 300 es
precision highp float;

layout(location = 0) in vec2 aQuad;     // [-0.5..0.5] x [-0.5..0.5]
layout(location = 1) in vec4 aSeg;      // x0, y0, x1, y1 (mm)
layout(location = 2) in vec4 aColorW;   // r, g, b, width_mm
layout(location = 3) in vec4 aMeta;     // order_t, is_jump, pad0, pad1

uniform vec4 uCam;       // cx_mm, cy_mm, px_per_mm, pad
uniform vec2 uViewport;  // width_px, height_px
uniform vec4 uSim;       // sim_progress, show_jumps, pad0, pad1

out vec2 vUv;            // u in [0..1] along length, v in [-1..1] across width
out vec3 vColor;
out float vLenMm;
out float vIsJump;

void main() {
    bool hidden = (aMeta.x > uSim.x) || (aMeta.y > 0.5 && uSim.y < 0.5);
    if (hidden) {
        gl_Position = vec4(2.0, 2.0, 2.0, 1.0);
        vUv = vec2(0.0);
        vColor = vec3(0.0);
        vLenMm = 0.0;
        vIsJump = 0.0;
        return;
    }

    vec2 p0 = aSeg.xy;
    vec2 p1 = aSeg.zw;
    vec2 d = p1 - p0;
    float len = length(d);
    vec2 dir = (len > 1e-4) ? (d / len) : vec2(1.0, 0.0);
    vec2 perp = vec2(-dir.y, dir.x);

    // Ensure stitch is at least ~1.2 px wide when zoomed far out
    float minWidthMm = 1.25 / max(uCam.z, 0.5);
    float w = max(aColorW.w, minWidthMm);
    float capPad = w * 0.45;
    float totalLen = len + capPad * 2.0;

    float along = (aQuad.x + 0.5) * totalLen - capPad;
    float across = aQuad.y * w;
    vec2 worldMm = p0 + dir * along + perp * across;

    vec2 px = (worldMm - uCam.xy) * uCam.z;
    vec2 ndc = vec2(px.x / (0.5 * uViewport.x), -px.y / (0.5 * uViewport.y));

    gl_Position = vec4(ndc, 0.0, 1.0);
    vUv = vec2(aQuad.x + 0.5, aQuad.y * 2.0);
    vColor = aColorW.rgb;
    vLenMm = totalLen;
    vIsJump = aMeta.y;
}
)";

const char* kStitchFragSrc = R"(#version 300 es
precision highp float;

in vec2 vUv;
in vec3 vColor;
in float vLenMm;
in float vIsJump;

out vec4 fragColor;

void main() {
    if (vIsJump > 0.5) {
        float dash = fract(vUv.x * max(2.0, vLenMm * 1.2));
        if (dash > 0.55) discard;
        fragColor = vec4(vColor, 0.65);
        return;
    }

    // Rounded capsule ends + soft anti-aliased edge
    float rAcross = abs(vUv.y);
    float endCap = max(0.0, (abs(vUv.x - 0.5) - 0.5) * 2.0);
    float dist = length(vec2(endCap, rAcross));
    if (dist > 1.0) discard;

    // 3D cylindrical thread normal & anisotropic sheen
    float cylZ = sqrt(max(0.0, 1.0 - rAcross * rAcross));
    float twist = sin(vUv.x * vLenMm * 14.0 + vUv.y * 2.2) * 0.08;
    float needleDip = smoothstep(0.0, 0.14, vUv.x) * smoothstep(1.0, 0.86, vUv.x);

    float diffuse = 0.45 + 0.55 * cylZ;
    float sheen = pow(max(0.0, cylZ + twist), 6.0) * 0.32;
    vec3 lit = vColor * diffuse * mix(0.68, 1.05, needleDip) + vec3(sheen);

    float alpha = 1.0 - smoothstep(0.84, 1.0, dist);
    fragColor = vec4(lit, alpha);
}
)";

GLuint compile_shader(GLenum type, const char* src) {
    GLuint s = glCreateShader(type);
    glShaderSource(s, 1, &src, nullptr);
    glCompileShader(s);
    GLint ok = 0;
    glGetShaderiv(s, GL_COMPILE_STATUS, &ok);
    if (!ok) {
        char log[1024];
        glGetShaderInfoLog(s, sizeof(log), nullptr, log);
        std::fprintf(stderr, "[Eatstitch WebGL2] Shader compile error:\n%s\n", log);
        glDeleteShader(s);
        return 0;
    }
    return s;
}

GLuint link_program(const char* vs_src, const char* fs_src) {
    GLuint vs = compile_shader(GL_VERTEX_SHADER, vs_src);
    GLuint fs = compile_shader(GL_FRAGMENT_SHADER, fs_src);
    if (!vs || !fs) {
        if (vs) glDeleteShader(vs);
        if (fs) glDeleteShader(fs);
        return 0;
    }
    GLuint p = glCreateProgram();
    glAttachShader(p, vs);
    glAttachShader(p, fs);
    glLinkProgram(p);
    glDeleteShader(vs);
    glDeleteShader(fs);

    GLint ok = 0;
    glGetProgramiv(p, GL_LINK_STATUS, &ok);
    if (!ok) {
        char log[1024];
        glGetProgramInfoLog(p, sizeof(log), nullptr, log);
        std::fprintf(stderr, "[Eatstitch WebGL2] Program link error:\n%s\n", log);
        glDeleteProgram(p);
        return 0;
    }
    return p;
}

class StitchRendererWebGL final : public StitchRenderer {
public:
    bool init(GLFWwindow* /*window*/, int fb_width, int fb_height) override {
        fb_w_ = std::max(1, fb_width);
        fb_h_ = std::max(1, fb_height);

        bg_prog_ = link_program(kBgVertSrc, kBgFragSrc);
        stitch_prog_ = link_program(kStitchVertSrc, kStitchFragSrc);
        if (!bg_prog_ || !stitch_prog_) return false;

        glGenVertexArrays(1, &bg_vao_);

        glGenVertexArrays(1, &stitch_vao_);
        glBindVertexArray(stitch_vao_);

        const float quad_verts[12] = {
            -0.5f, -0.5f,
             0.5f, -0.5f,
             0.5f,  0.5f,
            -0.5f, -0.5f,
             0.5f,  0.5f,
            -0.5f,  0.5f,
        };
        glGenBuffers(1, &quad_vbo_);
        glBindBuffer(GL_ARRAY_BUFFER, quad_vbo_);
        glBufferData(GL_ARRAY_BUFFER, sizeof(quad_verts), quad_verts, GL_STATIC_DRAW);
        glEnableVertexAttribArray(0);
        glVertexAttribPointer(0, 2, GL_FLOAT, GL_FALSE, 2 * sizeof(float), reinterpret_cast<void*>(0));

        glGenBuffers(1, &instance_vbo_);
        glBindBuffer(GL_ARRAY_BUFFER, instance_vbo_);
        glBufferData(GL_ARRAY_BUFFER, sizeof(StitchInstance), nullptr, GL_DYNAMIC_DRAW);

        glEnableVertexAttribArray(1);
        glVertexAttribPointer(1, 4, GL_FLOAT, GL_FALSE, sizeof(StitchInstance), reinterpret_cast<void*>(0));
        glVertexAttribDivisor(1, 1);

        glEnableVertexAttribArray(2);
        glVertexAttribPointer(2, 4, GL_FLOAT, GL_FALSE, sizeof(StitchInstance), reinterpret_cast<void*>(16));
        glVertexAttribDivisor(2, 1);

        glEnableVertexAttribArray(3);
        glVertexAttribPointer(3, 4, GL_FLOAT, GL_FALSE, sizeof(StitchInstance), reinterpret_cast<void*>(32));
        glVertexAttribDivisor(3, 1);

        glBindVertexArray(0);
        return true;
    }

    void resize(int fb_width, int fb_height) override {
        fb_w_ = std::max(1, fb_width);
        fb_h_ = std::max(1, fb_height);
    }

    void upload_plan(const StitchPlan& plan) override {
        std::vector<StitchInstance> instances = build_stitch_instances(plan);
        instance_count_ = static_cast<GLsizei>(instances.size());
        glBindBuffer(GL_ARRAY_BUFFER, instance_vbo_);
        if (!instances.empty()) {
            glBufferData(GL_ARRAY_BUFFER,
                         static_cast<GLsizeiptr>(instances.size() * sizeof(StitchInstance)),
                         instances.data(), GL_STATIC_DRAW);
        }
        glBindBuffer(GL_ARRAY_BUFFER, 0);
    }

    void render(const RenderFrameParams& params) override {
        glViewport(0, 0, fb_w_, fb_h_);
        glDisable(GL_DEPTH_TEST);
        glEnable(GL_BLEND);
        glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);

        // 1. Background fabric + grid + Brother hoop
        glUseProgram(bg_prog_);
        glUniform4f(glGetUniformLocation(bg_prog_, "uCam"),
                    params.camera.center_x_mm, params.camera.center_y_mm, params.camera.px_per_mm, 0.0f);
        glUniform2f(glGetUniformLocation(bg_prog_, "uViewport"),
                    static_cast<float>(fb_w_), static_cast<float>(fb_h_));
        glUniform4f(glGetUniformLocation(bg_prog_, "uHoop"),
                    params.hoop_w_mm, params.hoop_h_mm, params.out_of_hoop ? 1.0f : 0.0f, 0.0f);
        glBindVertexArray(bg_vao_);
        glDrawArrays(GL_TRIANGLES, 0, 3);

        // 2. Instanced 3D-shaded stitches
        if (instance_count_ > 0) {
            glUseProgram(stitch_prog_);
            glUniform4f(glGetUniformLocation(stitch_prog_, "uCam"),
                        params.camera.center_x_mm, params.camera.center_y_mm, params.camera.px_per_mm, 0.0f);
            glUniform2f(glGetUniformLocation(stitch_prog_, "uViewport"),
                        static_cast<float>(fb_w_), static_cast<float>(fb_h_));
            glUniform4f(glGetUniformLocation(stitch_prog_, "uSim"),
                        params.sim_progress, params.show_jumps ? 1.0f : 0.0f, 0.0f, 0.0f);
            glBindVertexArray(stitch_vao_);
            glDrawArraysInstanced(GL_TRIANGLES, 0, 6, instance_count_);
        }
        glBindVertexArray(0);
    }

    void shutdown() override {
        if (instance_vbo_) glDeleteBuffers(1, &instance_vbo_);
        if (quad_vbo_) glDeleteBuffers(1, &quad_vbo_);
        if (stitch_vao_) glDeleteVertexArrays(1, &stitch_vao_);
        if (bg_vao_) glDeleteVertexArrays(1, &bg_vao_);
        if (stitch_prog_) glDeleteProgram(stitch_prog_);
        if (bg_prog_) glDeleteProgram(bg_prog_);
        instance_vbo_ = quad_vbo_ = stitch_vao_ = bg_vao_ = stitch_prog_ = bg_prog_ = 0;
    }

private:
    int fb_w_ = 1280;
    int fb_h_ = 720;
    GLuint bg_prog_ = 0;
    GLuint stitch_prog_ = 0;
    GLuint bg_vao_ = 0;
    GLuint stitch_vao_ = 0;
    GLuint quad_vbo_ = 0;
    GLuint instance_vbo_ = 0;
    GLsizei instance_count_ = 0;
};

} // namespace

std::unique_ptr<StitchRenderer> create_stitch_renderer() {
    return std::make_unique<StitchRendererWebGL>();
}

} // namespace eatstitch
