#include "gl/gl_device.hpp"

#include "gl/shaders.hpp"
#include "shader_blocks.hpp"

#define GL_GLEXT_PROTOTYPES 1
#include <GL/glcorearb.h>
#include <GLFW/glfw3.h>

#include <algorithm>
#include <cmath>
#include <map>
#include <string_view>

namespace mdsv {

namespace {

constexpr GLenum kMaxAnisotropy = 0x84FE;     // GL_TEXTURE_MAX_ANISOTROPY(_EXT)
constexpr GLenum kMaxMaxAnisotropy = 0x84FF;  // GL_MAX_TEXTURE_MAX_ANISOTROPY(_EXT)


// One shader stage from its SPIR-V binary.
GLuint load_stage(GLenum type, const SpirvBinary& binary, PFNGLSPECIALIZESHADERPROC specialize,
                  std::string& error) {
    const GLuint s = glCreateShader(type);
    glShaderBinary(1, &s, GL_SHADER_BINARY_FORMAT_SPIR_V, binary.data, static_cast<GLsizei>(binary.size));
    specialize(s, "main", 0, nullptr, nullptr);
    GLint ok = 0;
    glGetShaderiv(s, GL_COMPILE_STATUS, &ok);
    if (ok == 0) {
        char log[4096] = "";
        glGetShaderInfoLog(s, sizeof log, nullptr, log);
        error = std::string("shader error (") + binary.name + "): " + log;
        glDeleteShader(s);
        return 0;
    }
    return s;
}

GLuint link(const SpirvBinary& vs, const SpirvBinary& fs, PFNGLSPECIALIZESHADERPROC specialize,
            std::string& error) {
    const GLuint v = load_stage(GL_VERTEX_SHADER, vs, specialize, error);
    const GLuint f = v != 0 ? load_stage(GL_FRAGMENT_SHADER, fs, specialize, error) : 0;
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
        char log[4096] = "";
        glGetProgramInfoLog(p, sizeof log, nullptr, log);
        error = std::string("shader link error (") + vs.name + ", " + fs.name + "): " + log;
        glDeleteProgram(p);
        return 0;
    }
    return p;
}

// SPIR-V shaders need OpenGL 4.6 or GL_ARB_gl_spirv.
bool has_spirv() {
    GLint major = 0;
    GLint minor = 0;
    glGetIntegerv(GL_MAJOR_VERSION, &major);
    glGetIntegerv(GL_MINOR_VERSION, &minor);
    if (major > 4 || (major == 4 && minor >= 6)) {
        return true;
    }
    GLint count = 0;
    glGetIntegerv(GL_NUM_EXTENSIONS, &count);
    for (GLint i = 0; i < count; ++i) {
        const auto* name = reinterpret_cast<const char*>(glGetStringi(GL_EXTENSIONS, static_cast<GLuint>(i)));
        if (name != nullptr && std::string_view(name) == "GL_ARB_gl_spirv") {
            return true;
        }
    }
    return false;
}

void copy4(const float from[4], float to[4]) {
    std::copy_n(from, 4, to);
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
    void copy_texture_rect(TextureId from, TextureId to, int x, int y, int w, int h) override;
    void read_texture(TextureId texture, std::vector<std::uint8_t>& rgba, int& w, int& h) override;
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
    // Uploads a uniform block and binds it at `binding`.
    void upload(unsigned binding, const void* data, std::size_t size);
    // Binds a texture to the shaders' texture binding blocks::kFirstTexture + `slot`.
    void bind_texture(unsigned slot, TextureId id);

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
    GLuint ubo_[2] = {0, 0};  // the pass block and the rect block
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
    auto specialize = reinterpret_cast<PFNGLSPECIALIZESHADERPROC>(glfwGetProcAddress("glSpecializeShader"));
    if (specialize == nullptr) {
        specialize = reinterpret_cast<PFNGLSPECIALIZESHADERPROC>(glfwGetProcAddress("glSpecializeShaderARB"));
    }
    if (!has_spirv() || specialize == nullptr) {
        error = "the OpenGL driver cannot load SPIR-V shaders (needs OpenGL 4.6 or GL_ARB_gl_spirv)";
        return false;
    }
    ops_program_ = link(kOpsVert, kOpsFrag, specialize, error);
    compose_program_ = ops_program_ != 0 ? link(kFullscreenVert, kComposeFrag, specialize, error) : 0;
    quad_program_ = compose_program_ != 0 ? link(kQuadVert, kQuadFrag, specialize, error) : 0;
    sky_program_ = quad_program_ != 0 ? link(kFullscreenVert, kSkyFrag, specialize, error) : 0;
    blit_program_ = sky_program_ != 0 ? link(kFullscreenVert, kBlitFrag, specialize, error) : 0;
    picture_program_ = blit_program_ != 0 ? link(kRectVert, kPictureFrag, specialize, error) : 0;
    shape_program_ = picture_program_ != 0 ? link(kRectVert, kShapeFrag, specialize, error) : 0;
    if (shape_program_ == 0) {
        return false;
    }
    glGenBuffers(2, ubo_);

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
    const GLuint buffers[] = {quad_vbo_, ops_vbo_, ubo_[0], ubo_[1]};
    glDeleteBuffers(4, buffers);
    ubo_[0] = ubo_[1] = 0;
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
    const bool half_float = sampling == Sampling::LinearFloat;
    glTexImage2D(GL_TEXTURE_2D, 0, half_float ? GL_RGBA16F : GL_RGBA8, w, h, 0, GL_RGBA,
                 half_float ? GL_FLOAT : GL_UNSIGNED_BYTE, half_float ? nullptr : rgba);
    const bool mipmapped = sampling != Sampling::Linear && !half_float;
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

void GlDevice::copy_texture_rect(TextureId from, TextureId to, int x, int y, int w, int h) {
    glBindFramebuffer(GL_READ_FRAMEBUFFER, framebuffer(from));
    glBindFramebuffer(GL_DRAW_FRAMEBUFFER, framebuffer(to));
    glBlitFramebuffer(x, y, x + w, y + h, x, y, x + w, y + h, GL_COLOR_BUFFER_BIT, GL_NEAREST);
    glBindFramebuffer(GL_FRAMEBUFFER, target_fbo_);
}

void GlDevice::read_texture(TextureId texture_id, std::vector<std::uint8_t>& rgba, int& w, int& h) {
    glBindTexture(GL_TEXTURE_2D, texture(texture_id));
    GLint tw = 0;
    GLint th = 0;
    glGetTexLevelParameteriv(GL_TEXTURE_2D, 0, GL_TEXTURE_WIDTH, &tw);
    glGetTexLevelParameteriv(GL_TEXTURE_2D, 0, GL_TEXTURE_HEIGHT, &th);
    w = tw;
    h = th;
    rgba.resize(static_cast<std::size_t>(std::max(0, tw)) * static_cast<std::size_t>(std::max(0, th)) * 4);
    if (rgba.empty()) {
        return;
    }
    glPixelStorei(GL_PACK_ALIGNMENT, 1);
    glGetTexImage(GL_TEXTURE_2D, 0, GL_RGBA, GL_UNSIGNED_BYTE, rgba.data());
    // OpenGL gives the bottom row first.
    const std::size_t row = static_cast<std::size_t>(tw) * 4;
    for (int y = 0; y < th / 2; ++y) {
        std::swap_ranges(rgba.begin() + static_cast<std::ptrdiff_t>(static_cast<std::size_t>(y) * row),
                         rgba.begin() + static_cast<std::ptrdiff_t>(static_cast<std::size_t>(y + 1) * row),
                         rgba.begin() + static_cast<std::ptrdiff_t>(static_cast<std::size_t>(th - 1 - y) * row));
    }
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
    const blocks::Ops block = {{pass.layer_w, pass.layer_h}, pass.res, 0.0f};
    upload(blocks::kPassBinding, &block, sizeof block);
    bind_texture(0, pass.atlas);
    glBindVertexArray(ops_vao_);
    glBindBuffer(GL_ARRAY_BUFFER, ops_vbo_);
    glBufferData(GL_ARRAY_BUFFER, static_cast<GLsizeiptr>(pass.vertex_count * kOpVertexFloats * sizeof(float)),
                 pass.vertices, GL_STREAM_DRAW);
    glDrawArrays(GL_TRIANGLES, 0, static_cast<GLsizei>(pass.vertex_count));
    glBindVertexArray(0);
}

void GlDevice::draw_picture(const PicturePass& pass) {
    set_state(false, false, Blend::StraightColour);
    glUseProgram(picture_program_);
    blocks::Rect rect = {};
    copy4(pass.rect, rect.rect);
    rect.layer[0] = pass.layer_w;
    rect.layer[1] = pass.layer_h;
    upload(blocks::kRectBinding, &rect, sizeof rect);
    blocks::Picture block = {};
    copy4(pass.fill, block.fill);
    block.solid = pass.solid ? 1 : 0;
    upload(blocks::kPassBinding, &block, sizeof block);
    bind_texture(0, pass.texture);
    glBindVertexArray(quad_vao_);
    glDrawArrays(GL_TRIANGLE_STRIP, 0, 4);
    glBindVertexArray(0);
}

void GlDevice::draw_shape(const ShapePass& pass) {
    set_state(false, false, Blend::Premultiplied);
    glUseProgram(shape_program_);
    blocks::Rect rect = {};
    copy4(pass.rect, rect.rect);
    rect.layer[0] = pass.layer_w;
    rect.layer[1] = pass.layer_h;
    upload(blocks::kRectBinding, &rect, sizeof rect);
    blocks::Shape block = {};
    copy4(pass.color, block.color);
    copy4(pass.color2, block.color2);
    copy4(pass.geo0, block.geo0);
    copy4(pass.geo1, block.geo1);
    copy4(pass.geo2, block.geo2);
    copy4(pass.pose0, block.pose0);
    copy4(pass.pose1, block.pose1);
    copy4(pass.pose2, block.pose2);
    copy4(pass.clip, block.clip);
    std::copy_n(pass.map, 3, block.map);
    block.scale = pass.scale;
    block.res[0] = pass.res[0];
    block.res[1] = pass.res[1];
    block.kind = pass.kind;
    block.npts = std::clamp(pass.point_count, 0, 64);
    for (int i = 0; i < block.npts; ++i) {
        block.pts[i][0] = pass.points[2 * i];
        block.pts[i][1] = pass.points[2 * i + 1];
    }
    upload(blocks::kPassBinding, &block, sizeof block);
    bind_texture(0, pass.bitmap);
    glBindVertexArray(quad_vao_);
    glDrawArrays(GL_TRIANGLE_STRIP, 0, 4);
    glBindVertexArray(0);
}

void GlDevice::compose(const ComposePass& pass) {
    set_state(false, false, Blend::None);
    glUseProgram(compose_program_);
    blocks::Compose block = {};
    std::copy_n(pass.clear, 3, block.clear);
    block.effect = pass.backdrop;
    std::copy_n(pass.colors[0], 3, block.c0);
    std::copy_n(pass.colors[1], 3, block.c1);
    std::copy_n(pass.colors[2], 3, block.c2);
    block.bg_t = pass.bg_t;
    block.cloud_t = pass.cloud_t;
    block.fx_t = pass.fx_t;
    const int full_w = pass.full_w > 0 ? pass.full_w : target_w_;
    const int full_h = pass.full_h > 0 ? pass.full_h : target_h_;
    block.size[0] = static_cast<float>(full_w);
    block.size[1] = static_cast<float>(full_h);
    block.glow_mode = pass.glow_mode;
    block.frag_scale = pass.frag_scale;
    block.ripple_t = pass.ripple_t;
    block.shine_t = pass.shine_t;
    block.glitch_t = pass.glitch_t;
    block.fire_t = pass.fire_t;
    block.flame_drift = pass.flame_drift;
    block.pause_fade = pass.pause_fade;
    block.fireworks_t = pass.fireworks_t;
    block.scale = pass.scale;
    block.intensity = pass.intensity;
    block.fx = pass.effects;
    block.fx_intensity = pass.fx_intensity;
    block.under_mode = pass.under != 0 ? 1 : 0;
    // The content texture's smallest mip level.
    block.top_level = std::floor(std::log2(static_cast<float>(std::max(full_w, full_h))));
    block.res = pass.res;
    block.crawl_horizon = pass.crawl_horizon;
    static_assert(std::tuple_size_v<mds::EffectParams> <= 58);
    for (std::size_t i = 0; i < pass.params.size(); ++i) {
        block.p[i][0] = pass.params[i];
    }
    upload(blocks::kPassBinding, &block, sizeof block);
    if (pass.under != 0) {
        bind_texture(1, pass.under);
    }
    if (pass.glow_mode == 2 && pass.glow != 0) {
        bind_texture(2, pass.glow);
    }
    bind_texture(0, pass.content);
    if (pass.scissor[2] > 0) {
        glEnable(GL_SCISSOR_TEST);
        glScissor(pass.scissor[0], pass.scissor[1], pass.scissor[2], pass.scissor[3]);
    }
    glBindVertexArray(empty_vao_);
    glDrawArrays(GL_TRIANGLES, 0, 3);
    glBindVertexArray(0);
    if (pass.scissor[2] > 0) {
        glDisable(GL_SCISSOR_TEST);
    }
}

void GlDevice::draw_sky(const SkyPass& pass) {
    set_state(false, false, Blend::None);
    glUseProgram(sky_program_);
    blocks::Sky block = {};
    std::copy_n(pass.right, 3, block.right);
    std::copy_n(pass.up, 3, block.up);
    std::copy_n(pass.forward, 3, block.forward);
    std::copy_n(pass.tan_half, 2, block.tan);
    upload(blocks::kPassBinding, &block, sizeof block);
    glBindVertexArray(empty_vao_);
    glDrawArrays(GL_TRIANGLES, 0, 3);
    glBindVertexArray(0);
}

void GlDevice::draw_layer_quad(const LayerQuadPass& pass) {
    set_state(true, true, Blend::Straight);
    glUseProgram(quad_program_);
    blocks::Quad block = {};
    std::copy_n(pass.mvp, 16, block.mvp);
    std::copy_n(pass.picture_px, 2, block.px);
    block.opacity = pass.opacity;
    block.trans = pass.transition;
    block.p = pass.progress;
    block.seed = pass.seed;
    upload(blocks::kPassBinding, &block, sizeof block);
    if (pass.from != 0) {
        bind_texture(1, pass.from);
    }
    bind_texture(2, pass.chrome);
    bind_texture(0, pass.picture);
    glBindVertexArray(quad_vao_);
    glDrawArrays(GL_TRIANGLE_STRIP, 0, 4);
    glBindVertexArray(0);
}

void GlDevice::blit(TextureId texture_id, int x, int y, int w, int h) {
    set_state(false, false, Blend::Premultiplied);
    glViewport(x, y, w, h);
    glUseProgram(blit_program_);
    const blocks::Blit block = {{x, y}, {0, 0}};
    upload(blocks::kPassBinding, &block, sizeof block);
    bind_texture(0, texture_id);
    glBindVertexArray(empty_vao_);
    glDrawArrays(GL_TRIANGLES, 0, 3);
    glBindVertexArray(0);
    glViewport(0, 0, target_w_, target_h_);
}

void GlDevice::upload(unsigned binding, const void* data, std::size_t size) {
    glBindBuffer(GL_UNIFORM_BUFFER, ubo_[binding]);
    glBufferData(GL_UNIFORM_BUFFER, static_cast<GLsizeiptr>(size), data, GL_STREAM_DRAW);
    glBindBufferBase(GL_UNIFORM_BUFFER, binding, ubo_[binding]);
}

void GlDevice::bind_texture(unsigned slot, TextureId id) {
    glActiveTexture(GL_TEXTURE0 + blocks::kFirstTexture + slot);
    glBindTexture(GL_TEXTURE_2D, texture(id));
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
