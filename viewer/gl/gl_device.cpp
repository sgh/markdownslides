#include "gl/gl_device.hpp"

#include "gl/shaders.hpp"

#define GL_GLEXT_PROTOTYPES 1
#include <GL/glcorearb.h>
#include <GLFW/glfw3.h>

#include <algorithm>
#include <cmath>
#include <map>

namespace mdsv {

namespace {

constexpr GLenum kMaxAnisotropy = 0x84FE;     // GL_TEXTURE_MAX_ANISOTROPY(_EXT)
constexpr GLenum kMaxMaxAnisotropy = 0x84FF;  // GL_MAX_TEXTURE_MAX_ANISOTROPY(_EXT)

constexpr const char* kFullscreenVs = R"(#version 330 core
out vec2 v_ndc;
void main() {
    vec2 p = vec2(float((gl_VertexID << 1) & 2), float(gl_VertexID & 2));
    v_ndc = p * 2.0 - 1.0;
    gl_Position = vec4(v_ndc, 0.0, 1.0);
}
)";

// Display lists: one quad per rectangle or glyph, in layer pixels (y down). Rectangles are rounded
// boxes evaluated as signed distance fields (fill and outline, anti-aliased); glyphs come from the
// text atlas. Output is premultiplied.
constexpr const char* kOpsVs = R"(#version 330 core
layout(location = 0) in vec2 a_pos;
layout(location = 1) in vec2 a_local;
layout(location = 2) in vec4 a_color;
layout(location = 3) in vec4 a_color2;
layout(location = 4) in vec4 a_rect;
layout(location = 5) in float a_kind;
layout(location = 6) in float a_w;  // depth: 1 for flat ops, > 1 for crawl glyphs further away
uniform vec2 u_layer;
out vec2 v_local;
out vec4 v_color;
out vec4 v_color2;
out vec4 v_rect;
flat out int v_kind;
void main() {
    v_local = a_local;
    v_color = a_color;
    v_color2 = a_color2;
    v_rect = a_rect;
    v_kind = int(a_kind + 0.5);
    // Multiplying by w makes the GPU interpolate the glyph perspective-correctly across a
    // trapezoid (crawl text on its tilted plane); the position on screen is unchanged.
    gl_Position = vec4(vec2(a_pos.x / u_layer.x * 2.0 - 1.0, 1.0 - a_pos.y / u_layer.y * 2.0) * a_w, 0.0, a_w);
}
)";

constexpr const char* kOpsFs = R"(#version 330 core
uniform sampler2D u_atlas;
uniform float u_res;  // target pixels per layer pixel (below 1: the slide is drawn at a reduced scale)
in vec2 v_local;
in vec4 v_color;
in vec4 v_color2;
in vec4 v_rect;
flat in int v_kind;
out vec4 o_color;
void main() {
    if (v_kind == 0) {
        vec2 q = abs(v_local) - v_rect.xy + v_rect.z;
        float d = (length(max(q, 0.0)) + min(max(q.x, q.y), 0.0) - v_rect.z) * u_res;  // in target pixels
        vec4 col = vec4(v_color.rgb * v_color.a, v_color.a) * clamp(0.5 - d, 0.0, 1.0);
        if (v_rect.w > 0.0) {
            float sd = abs(d + v_rect.w * 0.5 * u_res) - v_rect.w * 0.5 * u_res;
            vec4 s = vec4(v_color2.rgb * v_color2.a, v_color2.a) * clamp(0.5 - sd, 0.0, 1.0);
            col = s + col * (1.0 - s.a);
        }
        o_color = col;
    } else if (v_kind == 1) {
        float a = texture(u_atlas, v_local).a;
        a = pow(a, 0.85);  // a touch heavier: linear blending makes light-on-dark text look thin
        o_color = vec4(v_color.rgb * v_color.a, v_color.a) * a;
    } else {
        o_color = texture(u_atlas, v_local) * v_color.a;
    }
}
)";

// The slide's final image (kComposeShader, from shaders/compose/): background (theme colour or
// animated backdrop), then its content with shader effects. The content texture is premultiplied
// and mipmapped; coarse mip levels serve as blurred copies for glows, shadows and the glass
// effect's surface normals.

constexpr const char* kQuadVs = R"(#version 330 core
layout(location = 0) in vec2 a_pos;
uniform mat4 u_mvp;
out vec2 v_uv;
void main() {
    v_uv = a_pos + 0.5;
    gl_Position = u_mvp * vec4(a_pos, 0.0, 1.0);
}
)";

// A layer on its quad (kQuadShader, from shaders/quad/): during a flat transition the previous
// slide's texture is blended in with one of shaders/quad/transitions/.

// Space behind the slides: a soft gradient and stars fixed to directions, so they drift past as
// the camera turns and travels.
constexpr const char* kSkyFs = R"(#version 330 core
in vec2 v_ndc;
uniform vec3 u_right;
uniform vec3 u_up;
uniform vec3 u_forward;
uniform vec2 u_tan;
out vec4 o_color;
float hash(vec2 p) { return fract(sin(dot(p, vec2(127.1, 311.7))) * 43758.5453); }
void main() {
    vec3 d = normalize(u_forward + v_ndc.x * u_tan.x * u_right + v_ndc.y * u_tan.y * u_up);
    vec3 col = mix(vec3(0.010, 0.012, 0.020), vec3(0.030, 0.040, 0.075), d.y * 0.5 + 0.5);
    vec2 sph = vec2(atan(d.z, d.x), asin(clamp(d.y, -1.0, 1.0))) * 90.0;
    vec2 cell = floor(sph);
    vec2 f = fract(sph);
    float h = hash(cell);
    if (h > 0.965) {
        vec2 centre = vec2(hash(cell + 1.3), hash(cell + 7.1)) * 0.6 + 0.2;
        float glow = smoothstep(0.16, 0.0, length(f - centre));
        col += vec3(0.75, 0.80, 1.0) * glow * (h - 0.965) / 0.035;
    }
    o_color = vec4(col, 1.0);
}
)";

constexpr const char* kBlitFs = R"(#version 330 core
uniform sampler2D u_tex;
uniform ivec2 u_origin;
out vec4 o_color;
void main() {
    o_color = texelFetch(u_tex, ivec2(gl_FragCoord.xy) - u_origin, 0);
}
)";

// Native graphics are drawn over a layer in layer pixels (y down from the top edge).
constexpr const char* kRectVs = R"(#version 330 core
layout(location = 0) in vec2 a_pos;
uniform vec4 u_rect;   // x, y (from the top), width, height in layer pixels
uniform vec2 u_layer;  // layer size in pixels
out vec2 v_uv;
void main() {
    v_uv = a_pos + 0.5;
    vec2 p = u_rect.xy + v_uv * u_rect.zw;
    gl_Position = vec4(p.x / u_layer.x * 2.0 - 1.0, 1.0 - p.y / u_layer.y * 2.0, 0.0, 1.0);
}
)";

constexpr const char* kPictureFs = R"(#version 330 core
uniform sampler2D u_tex;
uniform vec4 u_fill;    // used when u_solid != 0
uniform int u_solid;
in vec2 v_uv;
out vec4 o_color;
void main() {
    o_color = u_solid != 0 ? u_fill : texture(u_tex, v_uv);
}
)";

// GPU port of scene.cpp's shade(): each fragment takes 4x4 samples, maps them from scene space
// back into the shape's rest space with the pose the server computed, and tests the shape.
constexpr const char* kShapeFs = R"(#version 330 core
uniform vec2 u_layer;     // layer size in pixels
uniform vec2 u_res;       // target pixels per layer pixel (below 1 when the slide is drawn small)
uniform vec3 u_map;       // scene -> layer pixels: origin x, origin y (from top), pixels per unit
uniform int u_kind;
uniform vec4 u_color;
uniform vec4 u_color2;
uniform vec4 u_geo0;      // x y x2 y2
uniform vec4 u_geo1;      // w h r thickness
uniform vec4 u_geo2;      // count spacing mark belt_offset
uniform float u_scale;
uniform vec4 u_pose0;     // dx dy cos sin
uniform vec4 u_pose1;     // pivot.xy sx sy
uniform vec4 u_pose2;     // anchor.xy alpha hue
uniform vec4 u_clip;
uniform int u_npts;
uniform vec2 u_pts[64];
uniform sampler2D u_bitmap;
out vec4 o_color;

const float PI = 3.14159265358979;

float pmod(float a, float m) { return a - m * floor(a / m); }

float seg_dist(vec2 p, vec2 a, vec2 b) {
    vec2 v = b - a;
    float l2 = dot(v, v);
    float k = l2 > 0.0 ? clamp(dot(p - a, v) / l2, 0.0, 1.0) : 0.0;
    return length(p - (a + k * v));
}

vec3 shift_hue(vec3 c, float deg) {
    float mx = max(c.r, max(c.g, c.b));
    float mn = min(c.r, min(c.g, c.b));
    float d = mx - mn;
    if (d <= 0.0) return c;
    float h;
    if (mx == c.r) h = 60.0 * pmod((c.g - c.b) / d, 6.0);
    else if (mx == c.g) h = 60.0 * ((c.b - c.r) / d + 2.0);
    else h = 60.0 * ((c.r - c.g) / d + 4.0);
    h = pmod(h + deg, 360.0);
    float x = d * (1.0 - abs(pmod(h / 60.0, 2.0) - 1.0));
    int s = int(h / 60.0);
    vec3 o = s == 0 ? vec3(d, x, 0) : s == 1 ? vec3(x, d, 0) : s == 2 ? vec3(0, d, x)
           : s == 3 ? vec3(0, x, d) : s == 4 ? vec3(x, 0, d) : vec3(d, 0, x);
    return o + mn;
}

vec4 shade(vec2 q) {
    float ex = u_geo0.x, ey = u_geo0.y, r = u_geo1.z, th = u_geo1.w;
    vec4 col = u_color;
    vec4 none = vec4(0.0);
    if (u_kind == 0) {  // rect
        if (q.x < ex || q.y < ey || q.x >= ex + u_geo1.x || q.y >= ey + u_geo1.y) return none;
        if (th > 0.0 && q.x >= ex + th && q.y >= ey + th && q.x < ex + u_geo1.x - th && q.y < ey + u_geo1.y - th) return none;
        return col;
    }
    if (u_kind == 1) {  // circle
        float d = length(q - u_geo0.xy);
        if (d > r || (th > 0.0 && d < r - th)) return none;
        return col;
    }
    if (u_kind == 2) {  // wheel
        float d = length(q - u_geo0.xy);
        if (d > r) return none;
        float rim = th > 0.0 ? th : max(1.0, r * 0.18);
        if (d >= r - rim) return col;
        if (d <= max(1.0, r * 0.22)) return u_color2;
        float spokes = u_geo2.x > 0.0 ? u_geo2.x : 5.0;
        float a = atan(q.y - ey, q.x - ex);
        float st = 2.0 * PI / spokes;
        float rel = pmod(a + st / 2.0, st) - st / 2.0;
        float hw = max(0.6, r * 0.07);
        return (abs(d * sin(rel)) <= hw && cos(rel) > 0.0) ? col : none;
    }
    if (u_kind == 3) {  // gear
        float d = length(q - u_geo0.xy);
        float depth = max(1.5, r * 0.2);
        if (d > r) return none;
        if (d <= max(1.0, r * 0.25)) return u_color2;
        if (d <= r - depth) return col;
        float teeth = u_geo2.x > 0.0 ? u_geo2.x : 12.0;
        float f = pmod(atan(q.y - ey, q.x - ex) / (2.0 * PI) * teeth, 1.0);
        float k = (d - (r - depth)) / depth;
        return abs(f - 0.5) <= 0.30 - 0.10 * k ? col : none;
    }
    if (u_kind == 4) {  // belt
        vec2 l = u_geo0.zw - u_geo0.xy;
        float len = length(l);
        vec2 u = len > 0.0 ? l / len : vec2(1.0, 0.0);
        vec2 p = q - u_geo0.xy;
        float along = dot(p, u);
        float across = -p.x * u.y + p.y * u.x;
        float dist;
        float s;
        if (along < 0.0) {
            dist = length(vec2(along, across));
            float psi = atan(across, along);
            if (psi < 0.0) psi += 2.0 * PI;
            s = 2.0 * len + PI * r + (psi - PI / 2.0) * r;
        } else if (along > len) {
            dist = length(vec2(along - len, across));
            s = len + (atan(across, along - len) + PI / 2.0) * r;
        } else {
            dist = abs(across);
            s = across < 0.0 ? along : len + PI * r + (len - along);
        }
        float bt = th > 0.0 ? th : 2.0;
        if (abs(dist - r) > bt / 2.0) return none;
        if (u_geo2.z > 0.0 && pmod(s - u_geo2.w, u_geo2.y) < u_geo2.z) return u_color2;
        return col;
    }
    if (u_kind == 5) {  // line
        float half_w = (th > 0.0 ? th : 1.0) / 2.0;
        return seg_dist(q, u_geo0.xy, u_geo0.zw) <= half_w ? col : none;
    }
    if (u_kind == 6) {  // poly
        bool inside = false;
        for (int i = 0, j = u_npts - 1; i < u_npts; j = i++) {
            vec2 a = u_pts[i];
            vec2 b = u_pts[j];
            if ((a.y > q.y) != (b.y > q.y) && q.x < (b.x - a.x) * (q.y - a.y) / (b.y - a.y) + a.x) inside = !inside;
        }
        return inside ? col : none;
    }
    if (u_kind == 7) {  // text (block-font mask, one texel per font pixel)
        if (q.x < ex || q.y < ey) return none;
        ivec2 t = ivec2(floor((q - u_geo0.xy) / u_scale));
        ivec2 size = textureSize(u_bitmap, 0);
        if (t.x >= size.x || t.y >= size.y) return none;
        return texelFetch(u_bitmap, t, 0).a > 0.5 ? col : none;
    }
    if (u_kind == 8) {  // image
        if (q.x < ex || q.y < ey || q.x >= ex + u_geo1.x || q.y >= ey + u_geo1.y) return none;
        return texture(u_bitmap, (q - u_geo0.xy) / u_geo1.xy);
    }
    return none;
}

void main() {
    // The target pixel's corner from the top-left, samples inside it, then each into layer
    // pixels and scene units.
    vec2 pix = vec2(gl_FragCoord.x, u_layer.y * u_res.y - gl_FragCoord.y) - vec2(0.5);
    vec4 acc = vec4(0.0);  // premultiplied
    for (int j = 0; j < 4; ++j) {
        for (int i = 0; i < 4; ++i) {
            vec2 w = ((pix + (vec2(i, j) + 0.5) / 4.0) / u_res - u_map.xy) / u_map.z;
            if (w.x < u_clip.x || w.x >= u_clip.z || w.y < u_clip.y || w.y >= u_clip.w) continue;
            // Undo the translation, the rotation about the pivot, then the scaling about the anchor.
            vec2 q0 = w - u_pose0.xy - u_pose1.xy;
            vec2 ur = vec2(u_pose0.z * q0.x + u_pose0.w * q0.y, -u_pose0.w * q0.x + u_pose0.z * q0.y) + u_pose1.xy;
            vec2 q = (ur - u_pose2.xy) / u_pose1.zw + u_pose2.xy;
            vec4 c = shade(q);
            if (c.a <= 0.0) continue;
            if (u_pose2.w != 0.0) c.rgb = shift_hue(c.rgb, u_pose2.w);
            float a = c.a * u_pose2.z;
            acc += vec4(c.rgb * a, a);
        }
    }
    o_color = acc / 16.0;
}
)";

unsigned compile(GLenum type, const char* src, std::string& error) {
    const GLuint s = glCreateShader(type);
    glShaderSource(s, 1, &src, nullptr);
    glCompileShader(s);
    GLint ok = 0;
    glGetShaderiv(s, GL_COMPILE_STATUS, &ok);
    if (ok == 0) {
        char log[4096];
        glGetShaderInfoLog(s, sizeof log, nullptr, log);
        error = std::string("shader compile error: ") + log;
        glDeleteShader(s);
        return 0;
    }
    return s;
}

unsigned link(const char* vs, const char* fs, std::string& error) {
    const GLuint v = compile(GL_VERTEX_SHADER, vs, error);
    const GLuint f = v != 0 ? compile(GL_FRAGMENT_SHADER, fs, error) : 0;
    if (f == 0) {
        if (v != 0) {
            glDeleteShader(v);
        }
        return 0;
    }
    const GLuint p = glCreateProgram();
    glAttachShader(p, v);
    glAttachShader(p, f);
    glLinkProgram(p);
    glDeleteShader(v);
    glDeleteShader(f);
    GLint ok = 0;
    glGetProgramiv(p, GL_LINK_STATUS, &ok);
    if (ok == 0) {
        char log[4096];
        glGetProgramInfoLog(p, sizeof log, nullptr, log);
        error = std::string("shader link error: ") + log;
        glDeleteProgram(p);
        return 0;
    }
    return p;
}

GLint loc(unsigned program, const char* name) {
    return glGetUniformLocation(program, name);
}


// How a pass blends into its target.
enum class Blend {
    None,
    Premultiplied,  // one, one minus source alpha
    Straight,       // source alpha, one minus source alpha
    StraightColour, // straight colour, premultiplied alpha (pictures drawn over transparency)
};

struct GlTexture {
    GLuint tex = 0;
    GLuint fbo = 0;  // render textures only
    int w = 0;
    int h = 0;
};

class GlDevice final : public GpuDevice {
public:
    explicit GlDevice(GLFWwindow* window) : window_(window) {}
    ~GlDevice() override { release(); }

    bool init(std::string& error) override;
    void release() override;
    void present() override;
    void set_vsync(bool on) override;
    void finish() override;
    bool set_offscreen(int w, int h, int samples, std::string& error) override;
    void read_pixels(int w, int h, std::vector<std::uint8_t>& rgb) override;
    TextureId create_texture(int w, int h, Sampling sampling, const std::uint8_t* rgba) override;
    TextureId create_render_texture(int w, int h, Sampling sampling) override;
    void update_texture(TextureId texture, int x, int y, int w, int h, const std::uint8_t* rgba) override;
    void destroy_texture(TextureId texture) override;
    void generate_mipmaps(TextureId texture) override;
    void copy_texture(TextureId from, TextureId to, int w, int h) override;
    void set_target(TextureId target, int w, int h) override;
    void clear(float r, float g, float b, float a) override;
    void draw_ops(const OpsPass& pass) override;
    void draw_picture(const PicturePass& pass) override;
    void draw_shape(const ShapePass& pass) override;
    void compose(const ComposePass& pass) override;
    void draw_sky(const SkyPass& pass) override;
    void draw_layer_quad(const LayerQuadPass& pass) override;
    void blit(TextureId texture, int x, int y, int w, int h) override;

private:
    [[nodiscard]] GLuint texture(TextureId id) const;
    [[nodiscard]] GLuint framebuffer(TextureId id) const;
    void set_state(bool depth, bool cull, Blend blend);

    GLFWwindow* window_ = nullptr;
    GLuint ops_program_ = 0;
    GLuint compose_program_ = 0;
    GLuint quad_program_ = 0;
    GLuint sky_program_ = 0;
    GLuint blit_program_ = 0;
    GLuint picture_program_ = 0;
    GLuint shape_program_ = 0;
    GLuint empty_vao_ = 0;
    GLuint quad_vao_ = 0;
    GLuint quad_vbo_ = 0;
    GLuint ops_vao_ = 0;
    GLuint ops_vbo_ = 0;
    float max_aniso_ = 1.0f;
    std::map<TextureId, GlTexture> textures_;
    TextureId next_id_ = 1;
    // set_target: the framebuffer drawn into and its size.
    GLuint target_fbo_ = 0;
    int target_w_ = 0;
    int target_h_ = 0;
    // set_offscreen: frames go to frame_fbo_ (multisampled), read_pixels resolves them into
    // resolve_fbo_. 0: the window.
    GLuint frame_fbo_ = 0;
    GLuint frame_color_ = 0;
    GLuint frame_depth_ = 0;
    GLuint resolve_fbo_ = 0;
    GLuint resolve_color_ = 0;
    int frame_w_ = 0;
    int frame_h_ = 0;
};

bool GlDevice::init(std::string& error) {
    ops_program_ = link(kOpsVs, kOpsFs, error);
    compose_program_ = ops_program_ != 0 ? link(kFullscreenVs, kComposeShader, error) : 0;
    quad_program_ = compose_program_ != 0 ? link(kQuadVs, kQuadShader, error) : 0;
    sky_program_ = quad_program_ != 0 ? link(kFullscreenVs, kSkyFs, error) : 0;
    blit_program_ = sky_program_ != 0 ? link(kFullscreenVs, kBlitFs, error) : 0;
    picture_program_ = blit_program_ != 0 ? link(kRectVs, kPictureFs, error) : 0;
    shape_program_ = picture_program_ != 0 ? link(kRectVs, kShapeFs, error) : 0;
    if (shape_program_ == 0) {
        return false;
    }

    glGenVertexArrays(1, &empty_vao_);
    glGenVertexArrays(1, &quad_vao_);
    glGenBuffers(1, &quad_vbo_);
    glBindVertexArray(quad_vao_);
    glBindBuffer(GL_ARRAY_BUFFER, quad_vbo_);
    const float quad[] = {-0.5f, -0.5f, 0.5f, -0.5f, -0.5f, 0.5f, 0.5f, 0.5f};
    glBufferData(GL_ARRAY_BUFFER, sizeof quad, quad, GL_STATIC_DRAW);
    glEnableVertexAttribArray(0);
    glVertexAttribPointer(0, 2, GL_FLOAT, GL_FALSE, 0, nullptr);

    // Display-list vertices: pos(2) local(2) color(4) color2(4) rect(4) kind(1) w(1).
    glGenVertexArrays(1, &ops_vao_);
    glGenBuffers(1, &ops_vbo_);
    glBindVertexArray(ops_vao_);
    glBindBuffer(GL_ARRAY_BUFFER, ops_vbo_);
    const GLsizei stride = static_cast<GLsizei>(sizeof(float) * kOpVertexFloats);
    const int sizes[] = {2, 2, 4, 4, 4, 1, 1};
    std::size_t offset = 0;
    for (GLuint i = 0; i < 7; ++i) {
        glEnableVertexAttribArray(i);
        glVertexAttribPointer(i, sizes[i], GL_FLOAT, GL_FALSE, stride, reinterpret_cast<const void*>(offset * sizeof(float)));
        offset += static_cast<std::size_t>(sizes[i]);
    }
    glBindVertexArray(0);

    glGetFloatv(kMaxMaxAnisotropy, &max_aniso_);
    if (glGetError() != GL_NO_ERROR || max_aniso_ < 1.0f) {
        max_aniso_ = 1.0f;
    }
    return true;
}

void GlDevice::release() {
    if (ops_program_ == 0) {
        return;  // never initialised, or already released
    }
    for (const auto& entry : textures_) {
        glDeleteTextures(1, &entry.second.tex);
        if (entry.second.fbo != 0) {
            glDeleteFramebuffers(1, &entry.second.fbo);
        }
    }
    textures_.clear();
    GLuint* programs[] = {&ops_program_, &compose_program_, &quad_program_, &sky_program_,
                          &blit_program_, &picture_program_, &shape_program_};
    for (GLuint* p : programs) {
        if (*p != 0) {
            glDeleteProgram(*p);
            *p = 0;
        }
    }
    const GLuint buffers[] = {quad_vbo_, ops_vbo_};
    glDeleteBuffers(2, buffers);
    const GLuint vaos[] = {empty_vao_, quad_vao_, ops_vao_};
    glDeleteVertexArrays(3, vaos);
    quad_vbo_ = ops_vbo_ = 0;
    empty_vao_ = quad_vao_ = ops_vao_ = 0;
    const GLuint fbos[] = {frame_fbo_, resolve_fbo_};
    glDeleteFramebuffers(2, fbos);
    const GLuint rbs[] = {frame_color_, frame_depth_, resolve_color_};
    glDeleteRenderbuffers(3, rbs);
    frame_fbo_ = resolve_fbo_ = frame_color_ = frame_depth_ = resolve_color_ = 0;
}

void GlDevice::present() {
    if (frame_fbo_ == 0) {
        glfwSwapBuffers(window_);
    }
}

void GlDevice::set_vsync(bool on) {
    glfwSwapInterval(on ? 1 : 0);
}

void GlDevice::finish() {
    glFinish();
}

bool GlDevice::set_offscreen(int w, int h, int samples, std::string& error) {
    GLint max_samples = 0;
    glGetIntegerv(GL_MAX_SAMPLES, &max_samples);
    samples = std::clamp(samples, 0, std::max(0, static_cast<int>(max_samples)));
    glGenFramebuffers(1, &frame_fbo_);
    glGenRenderbuffers(1, &frame_color_);
    glGenRenderbuffers(1, &frame_depth_);
    glBindRenderbuffer(GL_RENDERBUFFER, frame_color_);
    glRenderbufferStorageMultisample(GL_RENDERBUFFER, samples, GL_RGBA8, w, h);
    glBindRenderbuffer(GL_RENDERBUFFER, frame_depth_);
    glRenderbufferStorageMultisample(GL_RENDERBUFFER, samples, GL_DEPTH24_STENCIL8, w, h);
    glBindFramebuffer(GL_FRAMEBUFFER, frame_fbo_);
    glFramebufferRenderbuffer(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_RENDERBUFFER, frame_color_);
    glFramebufferRenderbuffer(GL_FRAMEBUFFER, GL_DEPTH_STENCIL_ATTACHMENT, GL_RENDERBUFFER, frame_depth_);
    const bool frame_ok = glCheckFramebufferStatus(GL_FRAMEBUFFER) == GL_FRAMEBUFFER_COMPLETE;
    glGenFramebuffers(1, &resolve_fbo_);
    glGenRenderbuffers(1, &resolve_color_);
    glBindRenderbuffer(GL_RENDERBUFFER, resolve_color_);
    glRenderbufferStorage(GL_RENDERBUFFER, GL_RGBA8, w, h);
    glBindFramebuffer(GL_FRAMEBUFFER, resolve_fbo_);
    glFramebufferRenderbuffer(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_RENDERBUFFER, resolve_color_);
    const bool resolve_ok = glCheckFramebufferStatus(GL_FRAMEBUFFER) == GL_FRAMEBUFFER_COMPLETE;
    glBindRenderbuffer(GL_RENDERBUFFER, 0);
    glBindFramebuffer(GL_FRAMEBUFFER, frame_fbo_);
    if (!frame_ok || !resolve_ok) {
        error = "cannot make an off-screen framebuffer";
        return false;
    }
    frame_w_ = w;
    frame_h_ = h;
    return true;
}

void GlDevice::read_pixels(int w, int h, std::vector<std::uint8_t>& rgb) {
    rgb.resize(static_cast<std::size_t>(w) * static_cast<std::size_t>(h) * 3);
    glPixelStorei(GL_PACK_ALIGNMENT, 1);
    if (frame_fbo_ == 0) {
        glBindFramebuffer(GL_READ_FRAMEBUFFER, 0);
        glReadBuffer(GL_BACK);
        glReadPixels(0, 0, w, h, GL_RGB, GL_UNSIGNED_BYTE, rgb.data());
        glBindFramebuffer(GL_FRAMEBUFFER, target_fbo_);
        return;
    }
    // Off screen: resolve the multisampled frame, then read that.
    glBindFramebuffer(GL_READ_FRAMEBUFFER, frame_fbo_);
    glBindFramebuffer(GL_DRAW_FRAMEBUFFER, resolve_fbo_);
    glBlitFramebuffer(0, 0, frame_w_, frame_h_, 0, 0, frame_w_, frame_h_, GL_COLOR_BUFFER_BIT, GL_NEAREST);
    glBindFramebuffer(GL_READ_FRAMEBUFFER, resolve_fbo_);
    glReadBuffer(GL_COLOR_ATTACHMENT0);
    glReadPixels(0, 0, w, h, GL_RGB, GL_UNSIGNED_BYTE, rgb.data());
    glBindFramebuffer(GL_FRAMEBUFFER, target_fbo_);
}

TextureId GlDevice::create_texture(int w, int h, Sampling sampling, const std::uint8_t* rgba) {
    GlTexture t;
    t.w = w;
    t.h = h;
    glGenTextures(1, &t.tex);
    glBindTexture(GL_TEXTURE_2D, t.tex);
    glPixelStorei(GL_UNPACK_ALIGNMENT, 4);
    glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, w, h, 0, GL_RGBA, GL_UNSIGNED_BYTE, rgba);
    const bool mipmapped = sampling != Sampling::Linear;
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, mipmapped ? GL_LINEAR_MIPMAP_LINEAR : GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
    if (sampling == Sampling::Anisotropic && max_aniso_ > 1.0f) {
        glTexParameterf(GL_TEXTURE_2D, kMaxAnisotropy, std::min(max_aniso_, 16.0f));
    }
    if (mipmapped) {
        glGenerateMipmap(GL_TEXTURE_2D);
    }
    const TextureId id = next_id_++;
    textures_[id] = t;
    return id;
}

TextureId GlDevice::create_render_texture(int w, int h, Sampling sampling) {
    const TextureId id = create_texture(w, h, sampling, nullptr);
    GlTexture& t = textures_[id];
    glGenFramebuffers(1, &t.fbo);
    glBindFramebuffer(GL_FRAMEBUFFER, t.fbo);
    glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, t.tex, 0);
    glBindFramebuffer(GL_FRAMEBUFFER, target_fbo_);
    return id;
}

void GlDevice::update_texture(TextureId texture_id, int x, int y, int w, int h, const std::uint8_t* rgba) {
    glBindTexture(GL_TEXTURE_2D, texture(texture_id));
    glPixelStorei(GL_UNPACK_ALIGNMENT, 1);
    glTexSubImage2D(GL_TEXTURE_2D, 0, x, y, w, h, GL_RGBA, GL_UNSIGNED_BYTE, rgba);
}

void GlDevice::destroy_texture(TextureId texture_id) {
    const auto it = textures_.find(texture_id);
    if (it == textures_.end()) {
        return;
    }
    glDeleteTextures(1, &it->second.tex);
    if (it->second.fbo != 0) {
        if (target_fbo_ == it->second.fbo) {
            target_fbo_ = frame_fbo_;
        }
        glDeleteFramebuffers(1, &it->second.fbo);
    }
    textures_.erase(it);
}

void GlDevice::generate_mipmaps(TextureId texture_id) {
    glBindTexture(GL_TEXTURE_2D, texture(texture_id));
    glGenerateMipmap(GL_TEXTURE_2D);
}

void GlDevice::copy_texture(TextureId from, TextureId to, int w, int h) {
    glBindFramebuffer(GL_READ_FRAMEBUFFER, framebuffer(from));
    glBindFramebuffer(GL_DRAW_FRAMEBUFFER, framebuffer(to));
    glBlitFramebuffer(0, 0, w, h, 0, 0, w, h, GL_COLOR_BUFFER_BIT, GL_NEAREST);
    glBindFramebuffer(GL_FRAMEBUFFER, target_fbo_);
}

void GlDevice::set_target(TextureId target, int w, int h) {
    target_fbo_ = target == kFrameTarget ? frame_fbo_ : framebuffer(target);
    target_w_ = w;
    target_h_ = h;
    glBindFramebuffer(GL_FRAMEBUFFER, target_fbo_);
    glViewport(0, 0, w, h);
}

void GlDevice::clear(float r, float g, float b, float a) {
    glClearColor(r, g, b, a);
    glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);
}

void GlDevice::draw_ops(const OpsPass& pass) {
    if (pass.vertex_count == 0) {
        return;
    }
    set_state(false, false, Blend::Premultiplied);
    glUseProgram(ops_program_);
    glUniform2f(loc(ops_program_, "u_layer"), pass.layer_w, pass.layer_h);
    glUniform1f(loc(ops_program_, "u_res"), pass.res);
    glUniform1i(loc(ops_program_, "u_atlas"), 0);
    glActiveTexture(GL_TEXTURE0);
    glBindTexture(GL_TEXTURE_2D, texture(pass.atlas));
    glBindVertexArray(ops_vao_);
    glBindBuffer(GL_ARRAY_BUFFER, ops_vbo_);
    glBufferData(GL_ARRAY_BUFFER, static_cast<GLsizeiptr>(pass.vertex_count * kOpVertexFloats * sizeof(float)),
                 pass.vertices, GL_STREAM_DRAW);
    glDrawArrays(GL_TRIANGLES, 0, static_cast<GLsizei>(pass.vertex_count));
    glBindVertexArray(0);
}

void GlDevice::draw_picture(const PicturePass& pass) {
    set_state(false, false, Blend::StraightColour);
    const GLuint p = picture_program_;
    glUseProgram(p);
    glUniform2f(loc(p, "u_layer"), pass.layer_w, pass.layer_h);
    glUniform4f(loc(p, "u_rect"), pass.rect[0], pass.rect[1], pass.rect[2], pass.rect[3]);
    glUniform1i(loc(p, "u_tex"), 0);
    glUniform1i(loc(p, "u_solid"), pass.solid ? 1 : 0);
    glUniform4f(loc(p, "u_fill"), pass.fill[0], pass.fill[1], pass.fill[2], pass.fill[3]);
    glActiveTexture(GL_TEXTURE0);
    glBindTexture(GL_TEXTURE_2D, texture(pass.texture));
    glBindVertexArray(quad_vao_);
    glDrawArrays(GL_TRIANGLE_STRIP, 0, 4);
    glBindVertexArray(0);
}

void GlDevice::draw_shape(const ShapePass& pass) {
    set_state(false, false, Blend::Premultiplied);
    const GLuint p = shape_program_;
    glUseProgram(p);
    glUniform2f(loc(p, "u_layer"), pass.layer_w, pass.layer_h);
    glUniform2f(loc(p, "u_res"), pass.res[0], pass.res[1]);
    glUniform3f(loc(p, "u_map"), pass.map[0], pass.map[1], pass.map[2]);
    glUniform1i(loc(p, "u_bitmap"), 0);
    glUniform4fv(loc(p, "u_rect"), 1, pass.rect);
    glUniform1i(loc(p, "u_kind"), pass.kind);
    glUniform4fv(loc(p, "u_color"), 1, pass.color);
    glUniform4fv(loc(p, "u_color2"), 1, pass.color2);
    glUniform4fv(loc(p, "u_geo0"), 1, pass.geo0);
    glUniform4fv(loc(p, "u_geo1"), 1, pass.geo1);
    glUniform4fv(loc(p, "u_geo2"), 1, pass.geo2);
    glUniform1f(loc(p, "u_scale"), pass.scale);
    glUniform4fv(loc(p, "u_pose0"), 1, pass.pose0);
    glUniform4fv(loc(p, "u_pose1"), 1, pass.pose1);
    glUniform4fv(loc(p, "u_pose2"), 1, pass.pose2);
    glUniform4fv(loc(p, "u_clip"), 1, pass.clip);
    const int n = std::clamp(pass.point_count, 0, 64);
    glUniform1i(loc(p, "u_npts"), n);
    if (n > 0) {
        glUniform2fv(loc(p, "u_pts"), n, pass.points);
    }
    glActiveTexture(GL_TEXTURE0);
    glBindTexture(GL_TEXTURE_2D, texture(pass.bitmap));
    glBindVertexArray(quad_vao_);
    glDrawArrays(GL_TRIANGLE_STRIP, 0, 4);
    glBindVertexArray(0);
}

void GlDevice::compose(const ComposePass& pass) {
    set_state(false, false, Blend::None);
    const GLuint p = compose_program_;
    glUseProgram(p);
    glUniform2f(loc(p, "u_size"), static_cast<float>(target_w_), static_cast<float>(target_h_));
    glUniform3f(loc(p, "u_clear"), pass.clear[0], pass.clear[1], pass.clear[2]);
    glUniform1i(loc(p, "u_effect"), pass.backdrop);
    const char* names[3] = {"u_c0", "u_c1", "u_c2"};
    for (int i = 0; i < 3; ++i) {
        glUniform3fv(loc(p, names[i]), 1, pass.colors[i]);
    }
    glUniform1f(loc(p, "u_bg_t"), pass.bg_t);
    glUniform1f(loc(p, "u_cloud_t"), pass.cloud_t);
    glUniform1f(loc(p, "u_crawl_horizon"), pass.crawl_horizon);
    glUniform1f(loc(p, "u_scale"), pass.scale);
    glUniform1f(loc(p, "u_intensity"), pass.intensity);
    glUniform1f(loc(p, "u_fx_t"), pass.fx_t);
    glUniform1f(loc(p, "u_ripple_t"), pass.ripple_t);
    glUniform1f(loc(p, "u_shine_t"), pass.shine_t);
    glUniform1f(loc(p, "u_glitch_t"), pass.glitch_t);
    glUniform1i(loc(p, "u_fx"), pass.effects);
    glUniform1f(loc(p, "u_fx_intensity"), pass.fx_intensity);
    glUniform1fv(loc(p, "u_p"), static_cast<GLsizei>(pass.params.size()), pass.params.data());
    glUniform1i(loc(p, "u_content"), 0);
    // The content texture's smallest mip level.
    glUniform1f(loc(p, "u_top_level"), std::floor(std::log2(static_cast<float>(std::max(target_w_, target_h_)))));
    glUniform1f(loc(p, "u_res"), pass.res);
    glUniform1i(loc(p, "u_under_mode"), pass.under != 0 ? 1 : 0);
    glUniform1i(loc(p, "u_under"), 1);
    if (pass.under != 0) {
        glActiveTexture(GL_TEXTURE1);
        glBindTexture(GL_TEXTURE_2D, texture(pass.under));
    }
    glActiveTexture(GL_TEXTURE0);
    glBindTexture(GL_TEXTURE_2D, texture(pass.content));
    glBindVertexArray(empty_vao_);
    glDrawArrays(GL_TRIANGLES, 0, 3);
    glBindVertexArray(0);
}

void GlDevice::draw_sky(const SkyPass& pass) {
    set_state(false, false, Blend::None);
    glUseProgram(sky_program_);
    glUniform3fv(loc(sky_program_, "u_right"), 1, pass.right);
    glUniform3fv(loc(sky_program_, "u_up"), 1, pass.up);
    glUniform3fv(loc(sky_program_, "u_forward"), 1, pass.forward);
    glUniform2fv(loc(sky_program_, "u_tan"), 1, pass.tan_half);
    glBindVertexArray(empty_vao_);
    glDrawArrays(GL_TRIANGLES, 0, 3);
    glBindVertexArray(0);
}

void GlDevice::draw_layer_quad(const LayerQuadPass& pass) {
    set_state(true, true, Blend::Straight);
    const GLuint qp = quad_program_;
    glUseProgram(qp);
    glUniform1i(loc(qp, "u_tex"), 0);
    glUniform1i(loc(qp, "u_from"), 1);
    glUniform1i(loc(qp, "u_chrome"), 2);
    glUniformMatrix4fv(loc(qp, "u_mvp"), 1, GL_FALSE, pass.mvp);
    glUniform1f(loc(qp, "u_opacity"), pass.opacity);
    glUniform1i(loc(qp, "u_trans"), pass.transition);
    glUniform1f(loc(qp, "u_p"), pass.progress);
    glUniform1f(loc(qp, "u_seed"), pass.seed);
    glUniform2fv(loc(qp, "u_px"), 1, pass.picture_px);
    if (pass.from != 0) {
        glActiveTexture(GL_TEXTURE1);
        glBindTexture(GL_TEXTURE_2D, texture(pass.from));
    }
    glActiveTexture(GL_TEXTURE2);
    glBindTexture(GL_TEXTURE_2D, texture(pass.chrome));
    glActiveTexture(GL_TEXTURE0);
    glBindTexture(GL_TEXTURE_2D, texture(pass.picture));
    glBindVertexArray(quad_vao_);
    glDrawArrays(GL_TRIANGLE_STRIP, 0, 4);
    glBindVertexArray(0);
}

void GlDevice::blit(TextureId texture_id, int x, int y, int w, int h) {
    set_state(false, false, Blend::Premultiplied);
    glViewport(x, y, w, h);
    glUseProgram(blit_program_);
    glUniform1i(loc(blit_program_, "u_tex"), 0);
    glUniform2i(loc(blit_program_, "u_origin"), x, y);
    glActiveTexture(GL_TEXTURE0);
    glBindTexture(GL_TEXTURE_2D, texture(texture_id));
    glBindVertexArray(empty_vao_);
    glDrawArrays(GL_TRIANGLES, 0, 3);
    glBindVertexArray(0);
    glViewport(0, 0, target_w_, target_h_);
}

GLuint GlDevice::texture(TextureId id) const {
    const auto it = textures_.find(id);
    return it == textures_.end() ? 0 : it->second.tex;
}

GLuint GlDevice::framebuffer(TextureId id) const {
    const auto it = textures_.find(id);
    return it == textures_.end() ? 0 : it->second.fbo;
}

void GlDevice::set_state(bool depth, bool cull, Blend blend) {
    if (depth) {
        glEnable(GL_DEPTH_TEST);
        glDepthFunc(GL_LEQUAL);
    } else {
        glDisable(GL_DEPTH_TEST);
    }
    if (cull) {
        glEnable(GL_CULL_FACE);
        glCullFace(GL_BACK);
        glFrontFace(GL_CCW);
    } else {
        glDisable(GL_CULL_FACE);
    }
    switch (blend) {
        case Blend::None:
            glDisable(GL_BLEND);
            break;
        case Blend::Premultiplied:
            glEnable(GL_BLEND);
            glBlendFunc(GL_ONE, GL_ONE_MINUS_SRC_ALPHA);
            break;
        case Blend::Straight:
            glEnable(GL_BLEND);
            glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
            break;
        case Blend::StraightColour:
            glEnable(GL_BLEND);
            glBlendFuncSeparate(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA, GL_ONE, GL_ONE_MINUS_SRC_ALPHA);
            break;
    }
}

}  // namespace

void gl_window_hints() {
    glfwWindowHint(GLFW_CLIENT_API, GLFW_OPENGL_API);
    glfwWindowHint(GLFW_CONTEXT_VERSION_MAJOR, 3);
    glfwWindowHint(GLFW_CONTEXT_VERSION_MINOR, 3);
    glfwWindowHint(GLFW_OPENGL_PROFILE, GLFW_OPENGL_CORE_PROFILE);
    glfwWindowHint(GLFW_OPENGL_FORWARD_COMPAT, GLFW_TRUE);
    glfwWindowHint(GLFW_SAMPLES, 4);
}

std::unique_ptr<GpuDevice> make_gl_device(GLFWwindow* window) {
    glfwMakeContextCurrent(window);
    return std::make_unique<GlDevice>(window);
}

}  // namespace mdsv
