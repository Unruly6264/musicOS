/* present_sdl2.c - WebGL2 browser presenter for the musicOS WASM build.
 *
 * Implements musicos_platform/present.h directly over WebGL2 so the canvas
 * backing store always matches the element's physical device-pixel size
 * (rect * devicePixelRatio) and downscaling/upscaling the 1x 480x800 LVGL
 * framebuffer uses a linear-light adaptive Lanczos-2 shader with anti-ringing
 * instead of the browser compositor's blurry bilinear CSS stretch.
 */
#include "musicos_platform/present.h"
#include "../common/mp_log_internal.h"

#include <GLES3/gl3.h>
#include <emscripten.h>
#include <emscripten/html5.h>

#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

double present_t_upload, present_t_draw, present_t_swap;
double present_t_swz, present_t_tex;

static EMSCRIPTEN_WEBGL_CONTEXT_HANDLE g_ctx;
static GLuint g_prog;
static GLuint g_vao;
static GLuint g_tex;
static GLint g_u_tex = -1;
static GLint g_u_src_size = -1;
static GLint g_u_dst_size = -1;

static int g_w = 480, g_h = 800;
static int g_phys_w = 480, g_phys_h = 800;
static int g_rotate;
static int g_bgra_mode = PRESENT_BGRA_SHADER;
static int g_tex_dirty;
static int g_mip_valid;

static double now_ms(void) {
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return ts.tv_sec * 1000.0 + ts.tv_nsec / 1e6;
}

EM_JS(void, web_canvas_watch_resize, (void), {
  var c = Module.canvas || document.querySelector('#canvas');
  if (!c || c.__musicosResizeWatched) return;
  c.__musicosResizeWatched = true;
  Module.__musicosCanvasDirty = 1;
  var mark = function () { Module.__musicosCanvasDirty = 1; };
  if (typeof ResizeObserver !== 'undefined') {
    try {
      var ro = new ResizeObserver(mark);
      ro.observe(c);
    } catch (e) {}
  }
  window.addEventListener('resize', mark);
});

EM_JS(int, web_canvas_sync_size, (int *out_w, int *out_h, int def_w, int def_h, int force), {
  var c = Module.canvas || document.querySelector('#canvas');
  if (!c) {
    HEAP32[out_w >> 2] = def_w;
    HEAP32[out_h >> 2] = def_h;
    return 0;
  }
  var dpr = window.devicePixelRatio || 1;
  if (!force && !Module.__musicosCanvasDirty && Module.__musicosLastDpr === dpr) {
    HEAP32[out_w >> 2] = c.width || def_w;
    HEAP32[out_h >> 2] = c.height || def_h;
    return 0;
  }
  Module.__musicosCanvasDirty = 0;
  Module.__musicosLastDpr = dpr;
  var r = c.getBoundingClientRect();
  var pw = Math.round(r.width * dpr);
  var ph = Math.round(r.height * dpr);
  if (pw < 1 || ph < 1) {
    pw = def_w;
    ph = def_h;
  }
  var changed = (c.width !== pw || c.height !== ph) ? 1 : 0;
  if (changed) {
    c.width = pw;
    c.height = ph;
  }
  HEAP32[out_w >> 2] = pw;
  HEAP32[out_h >> 2] = ph;
  return changed;
});

static const char *const VS_SRC =
    "#version 300 es\n"
    "out vec2 v_uv;\n"
    "void main() {\n"
    "  vec2 pos = vec2((gl_VertexID == 1) ? 3.0 : -1.0,\n"
    "                  (gl_VertexID == 2) ? 3.0 : -1.0);\n"
    "  v_uv = vec2(pos.x * 0.5 + 0.5, 0.5 - pos.y * 0.5);\n"
    "  gl_Position = vec4(pos, 0.0, 1.0);\n"
    "}\n";

static const char *const FS_SRC =
    "#version 300 es\n"
    "precision highp float;\n"
    "uniform sampler2D u_tex;\n"
    "uniform vec2 u_src_size;\n"
    "uniform vec2 u_dst_size;\n"
    "in vec2 v_uv;\n"
    "out vec4 o_color;\n"
    "\n"
    "vec3 to_linear(vec3 c) { return c * c; }\n"
    "vec3 to_srgb(vec3 c)   { return sqrt(max(c, vec3(0.0))); }\n"
    "\n"
    "float lanczos2(float x) {\n"
    "  float ax = abs(x);\n"
    "  if (ax < 1e-5) return 1.0;\n"
    "  if (ax >= 2.0) return 0.0;\n"
    "  float px = 3.14159265 * ax;\n"
    "  return (sin(px) / px) * (sin(px * 0.5) / (px * 0.5));\n"
    "}\n"
    "\n"
    "vec3 fetch_rgb(ivec2 p, ivec2 max_p) {\n"
    "  ivec2 c = clamp(p, ivec2(0), max_p);\n"
    "  return texelFetch(u_tex, c, 0).bgr;\n"
    "}\n"
    "\n"
    "void main() {\n"
    "  ivec2 max_p = ivec2(u_src_size) - ivec2(1);\n"
    "  vec2 scale = u_dst_size / u_src_size;\n"
    "  float s = min(scale.x, scale.y);\n"
    "\n"
    "  vec2 nearest_int = floor(scale + 0.5);\n"
    "  if (s >= 0.99 && all(lessThan(abs(scale - nearest_int), vec2(0.015)))) {\n"
    "    ivec2 p = ivec2(floor(v_uv * u_src_size));\n"
    "    o_color = vec4(fetch_rgb(p, max_p), 1.0);\n"
    "    return;\n"
    "  }\n"
    "\n"
    "  if (s < 0.45) {\n"
    "    o_color = vec4(texture(u_tex, v_uv).bgr, 1.0);\n"
    "    return;\n"
    "  }\n"
    "\n"
    "  vec2 k = min(scale, vec2(1.0));\n"
    "  vec2 pos = v_uv * u_src_size - 0.5;\n"
    "  ivec2 base = ivec2(floor(pos));\n"
    "  vec2 frac = pos - vec2(base);\n"
    "  int r_lo = (s < 1.0) ? -2 : -1;\n"
    "\n"
    "  vec3 sum = vec3(0.0);\n"
    "  float wsum = 0.0;\n"
    "  vec3 lo = vec3(1e9);\n"
    "  vec3 hi = vec3(-1e9);\n"
    "  for (int dy = -2; dy <= 2; dy++) {\n"
    "    if (dy < r_lo) continue;\n"
    "    float wy = lanczos2((float(dy) - frac.y) * k.y);\n"
    "    if (wy == 0.0) continue;\n"
    "    for (int dx = -2; dx <= 2; dx++) {\n"
    "      if (dx < r_lo) continue;\n"
    "      float wx = lanczos2((float(dx) - frac.x) * k.x);\n"
    "      float w = wx * wy;\n"
    "      if (w == 0.0) continue;\n"
    "      vec3 c = to_linear(fetch_rgb(base + ivec2(dx, dy), max_p));\n"
    "      sum += c * w;\n"
    "      wsum += w;\n"
    "      if (wx > 0.0 && wy > 0.0) {\n"
    "        lo = min(lo, c);\n"
    "        hi = max(hi, c);\n"
    "      }\n"
    "    }\n"
    "  }\n"
    "  vec3 res = (wsum > 1e-5) ? (sum / wsum) : to_linear(fetch_rgb(base, max_p));\n"
    "  if (lo.r <= hi.r) res = clamp(res, lo, hi);\n"
    "  o_color = vec4(to_srgb(res), 1.0);\n"
    "}\n";

static GLuint compile_shader(GLenum type, const char *src) {
    GLuint sh = glCreateShader(type);
    if (!sh) return 0;
    glShaderSource(sh, 1, &src, NULL);
    glCompileShader(sh);
    GLint ok = 0;
    glGetShaderiv(sh, GL_COMPILE_STATUS, &ok);
    if (!ok) {
        char log[512];
        glGetShaderInfoLog(sh, sizeof(log), NULL, log);
        mp__log("present", "shader compile failed: %s\n", log);
        glDeleteShader(sh);
        return 0;
    }
    return sh;
}

static int build_program(void) {
    GLuint vs = compile_shader(GL_VERTEX_SHADER, VS_SRC);
    GLuint fs = compile_shader(GL_FRAGMENT_SHADER, FS_SRC);
    if (!vs || !fs) {
        if (vs) glDeleteShader(vs);
        if (fs) glDeleteShader(fs);
        return -1;
    }
    GLuint prog = glCreateProgram();
    glAttachShader(prog, vs);
    glAttachShader(prog, fs);
    glLinkProgram(prog);
    glDeleteShader(vs);
    glDeleteShader(fs);
    GLint ok = 0;
    glGetProgramiv(prog, GL_LINK_STATUS, &ok);
    if (!ok) {
        char log[512];
        glGetProgramInfoLog(prog, sizeof(log), NULL, log);
        mp__log("present", "program link failed: %s\n", log);
        glDeleteProgram(prog);
        return -1;
    }
    g_prog = prog;
    g_u_tex = glGetUniformLocation(prog, "u_tex");
    g_u_src_size = glGetUniformLocation(prog, "u_src_size");
    g_u_dst_size = glGetUniformLocation(prog, "u_dst_size");
    return 0;
}

static void sync_canvas_size(int force) {
    int pw = g_phys_w, ph = g_phys_h;
    int changed = web_canvas_sync_size(&pw, &ph, g_w, g_h, force);
    if (pw > 0 && ph > 0) {
        g_phys_w = pw;
        g_phys_h = ph;
    }
    if (changed || force) {
        mp__log("present", "webgl2 canvas %dx%d <- ui %dx%d (scale %.3f)\n",
                g_phys_w, g_phys_h, g_w, g_h,
                g_w > 0 ? (double)g_phys_w / (double)g_w : 1.0);
    }
}

static void draw_quad(void) {
    if (!g_ctx || !g_prog || !g_tex) return;
    emscripten_webgl_make_context_current(g_ctx);

    glBindTexture(GL_TEXTURE_2D, g_tex);
    int need_mip = (g_phys_w * 20 < g_w * 9) || (g_phys_h * 20 < g_h * 9);
    if (need_mip && (g_tex_dirty || !g_mip_valid)) {
        glGenerateMipmap(GL_TEXTURE_2D);
        g_mip_valid = 1;
        g_tex_dirty = 0;
    }

    glViewport(0, 0, g_phys_w, g_phys_h);
    glUseProgram(g_prog);
    glActiveTexture(GL_TEXTURE0);
    glBindTexture(GL_TEXTURE_2D, g_tex);
    glUniform1i(g_u_tex, 0);
    glUniform2f(g_u_src_size, (float)g_w, (float)g_h);
    glUniform2f(g_u_dst_size, (float)g_phys_w, (float)g_phys_h);
    glBindVertexArray(g_vao);
    glDrawArrays(GL_TRIANGLES, 0, 3);
    glBindVertexArray(0);
}

static EM_BOOL on_window_resize(int event_type, const EmscriptenUiEvent *ev,
                                void *user_data) {
    (void)event_type;
    (void)ev;
    (void)user_data;
    if (!g_ctx) return EM_FALSE;
    sync_canvas_size(1);
    draw_quad();
    return EM_FALSE;
}

int present_window_size(int *w, int *h) {
    if (!g_ctx) return -1;
    if (w) *w = g_phys_w;
    if (h) *h = g_phys_h;
    return 0;
}

void present_window_to_ui(int wx, int wy, int *ux, int *uy) {
    int ww = g_phys_w > 0 ? g_phys_w : g_w;
    int wh = g_phys_h > 0 ? g_phys_h : g_h;
    int x = wx * g_w / ww;
    int y = wy * g_h / wh;
    if (x < 0) x = 0;
    if (x >= g_w) x = g_w - 1;
    if (y < 0) y = 0;
    if (y >= g_h) y = g_h - 1;
    if (ux) *ux = x;
    if (uy) *uy = y;
}

int present_init(int w, int h) {
    if (g_ctx) return 0;

    if (w > 0) g_w = w;
    if (h > 0) g_h = h;

    EmscriptenWebGLContextAttributes attr;
    emscripten_webgl_init_context_attributes(&attr);
    attr.majorVersion = 2;
    attr.minorVersion = 0;
    attr.alpha = 0;
    attr.depth = 0;
    attr.stencil = 0;
    attr.antialias = 0;
    attr.preserveDrawingBuffer = 1;
    attr.powerPreference = EM_WEBGL_POWER_PREFERENCE_DEFAULT;

    g_ctx = emscripten_webgl_create_context("#canvas", &attr);
    if (g_ctx <= 0) {
        g_ctx = 0;
        mp__log("present", "WebGL2 context creation failed\n");
        return -1;
    }
    emscripten_webgl_make_context_current(g_ctx);

    if (build_program() != 0) {
        present_close();
        return -1;
    }

    glGenVertexArrays(1, &g_vao);
    glGenTextures(1, &g_tex);
    glBindTexture(GL_TEXTURE_2D, g_tex);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR_MIPMAP_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);

    uint8_t *zero = (uint8_t *)calloc((size_t)g_w * (size_t)g_h, 4);
    glPixelStorei(GL_UNPACK_ALIGNMENT, 4);
    glPixelStorei(GL_UNPACK_ROW_LENGTH, 0);
    glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, g_w, g_h, 0, GL_RGBA,
                 GL_UNSIGNED_BYTE, zero);
    free(zero);
    glGenerateMipmap(GL_TEXTURE_2D);
    g_tex_dirty = 0;
    g_mip_valid = 1;

    glDisable(GL_DEPTH_TEST);
    glDisable(GL_BLEND);

    web_canvas_watch_resize();
    sync_canvas_size(1);
    emscripten_set_resize_callback(EMSCRIPTEN_EVENT_TARGET_WINDOW, NULL, 0,
                                   on_window_resize);
    draw_quad();
    return 0;
}

void present_frame(const void *pixels) {
    if (!g_tex || !pixels) return;
    present_upload_rect_bgra_pitch(pixels, g_w * 4, 0, 0, g_w, g_h);
    present_commit();
}

void present_upload_rect(const void *pixels, int x, int y, int w, int h) {
    present_upload_rect_pitch(pixels, w * 4, x, y, w, h);
}

void present_upload_rect_pitch(const void *pixels, int pitch, int x, int y,
                               int w, int h) {
    present_upload_rect_bgra_pitch(pixels, pitch, x, y, w, h);
}

void present_upload_rect_bgra(const void *pixels, int x, int y, int w, int h) {
    present_upload_rect_bgra_pitch(pixels, w * 4, x, y, w, h);
}

void present_upload_rect_bgra_pitch(const void *pixels, int pitch, int x, int y,
                                    int w, int h) {
    if (!g_ctx || !g_tex || !pixels || w <= 0 || h <= 0) return;
    if (x < 0 || y < 0 || x + w > g_w || y + h > g_h) return;
    double t0 = now_ms();
    emscripten_webgl_make_context_current(g_ctx);
    glBindTexture(GL_TEXTURE_2D, g_tex);
    glPixelStorei(GL_UNPACK_ALIGNMENT, 4);
    glPixelStorei(GL_UNPACK_ROW_LENGTH, pitch > 0 ? pitch / 4 : 0);
    glTexSubImage2D(GL_TEXTURE_2D, 0, x, y, w, h, GL_RGBA, GL_UNSIGNED_BYTE,
                    pixels);
    glPixelStorei(GL_UNPACK_ROW_LENGTH, 0);
    g_tex_dirty = 1;
    g_mip_valid = 0;
    present_t_upload += now_ms() - t0;
    present_t_swz = present_t_tex = 0;
}

void present_commit(void) {
    if (!g_ctx || !g_tex) return;
    double t0 = now_ms();
    sync_canvas_size(0);
    draw_quad();
    present_t_swap = now_ms() - t0;
    present_t_draw = present_t_swap;
}

void present_swap(void) {
    present_commit();
}

void present_close(void) {
    emscripten_set_resize_callback(EMSCRIPTEN_EVENT_TARGET_WINDOW, NULL, 0, NULL);
    if (g_ctx) {
        emscripten_webgl_make_context_current(g_ctx);
        if (g_tex) { glDeleteTextures(1, &g_tex); g_tex = 0; }
        if (g_vao) { glDeleteVertexArrays(1, &g_vao); g_vao = 0; }
        if (g_prog) { glDeleteProgram(g_prog); g_prog = 0; }
        emscripten_webgl_destroy_context(g_ctx);
        g_ctx = 0;
    }
}

/* No EGL GPU scenes in the browser build: GPU scenes are linked as stubs. */
int present_gpu_available(void) { return 0; }
int present_gpu_begin(void) { return -1; }
int present_gpu_readback_bgra(void *dst, int w, int h) {
    (void)dst;
    (void)w;
    (void)h;
    return -1;
}
void present_gpu_end(void) { }
unsigned present_gpu_frames(void) { return 0; }
unsigned present_context_gen(void) { return 0; }

void present_suspend(void) {}
int present_reinit(void) { return 0; }
int present_resume(void) { return 0; }
int present_panel_off(void) { return 0; }
int present_panel_on(void) { return 0; }

void present_set_rotate(int r) { g_rotate = r; }
int present_get_rotate(void) { return g_rotate; }

void present_set_bgra_mode(int mode) { g_bgra_mode = mode; }
int present_get_bgra_mode(void) { return g_bgra_mode; }

const char *present_bgra_mode_name(int mode) {
    switch (mode) {
    case PRESENT_BGRA_CPU: return "cpu";
    case PRESENT_BGRA_DIRECT: return "direct";
    case PRESENT_BGRA_SHADER: return "shader";
    case PRESENT_BGRA_AUTO:
    default: return "auto";
    }
}

void present_reset_texture(void) {
    if (!g_ctx || !g_tex) return;
    emscripten_webgl_make_context_current(g_ctx);
    uint8_t *zero = (uint8_t *)calloc((size_t)g_w * (size_t)g_h, 4);
    if (!zero) return;
    glBindTexture(GL_TEXTURE_2D, g_tex);
    glPixelStorei(GL_UNPACK_ALIGNMENT, 4);
    glPixelStorei(GL_UNPACK_ROW_LENGTH, 0);
    glTexSubImage2D(GL_TEXTURE_2D, 0, 0, 0, g_w, g_h, GL_RGBA, GL_UNSIGNED_BYTE,
                    zero);
    free(zero);
    g_tex_dirty = 1;
    g_mip_valid = 0;
    present_t_swz = present_t_tex = 0;
}

int present_readback_rgba(void *out, int w, int h) {
    if (!g_ctx || !g_tex || !out || w <= 0 || h <= 0) return -1;
    emscripten_webgl_make_context_current(g_ctx);

    GLuint fbo = 0, rtex = 0;
    glGenTextures(1, &rtex);
    glBindTexture(GL_TEXTURE_2D, rtex);
    glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, w, h, 0, GL_RGBA,
                 GL_UNSIGNED_BYTE, NULL);
    glGenFramebuffers(1, &fbo);
    glBindFramebuffer(GL_FRAMEBUFFER, fbo);
    glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D,
                           rtex, 0);

    int rc = -1;
    if (glCheckFramebufferStatus(GL_FRAMEBUFFER) == GL_FRAMEBUFFER_COMPLETE) {
        glViewport(0, 0, w, h);
        glUseProgram(g_prog);
        glActiveTexture(GL_TEXTURE0);
        glBindTexture(GL_TEXTURE_2D, g_tex);
        glUniform1i(g_u_tex, 0);
        glUniform2f(g_u_src_size, (float)g_w, (float)g_h);
        glUniform2f(g_u_dst_size, (float)w, (float)h);
        glBindVertexArray(g_vao);
        glDrawArrays(GL_TRIANGLES, 0, 3);
        glBindVertexArray(0);
        glReadPixels(0, 0, w, h, GL_RGBA, GL_UNSIGNED_BYTE, out);
        rc = 0;
    }

    glBindFramebuffer(GL_FRAMEBUFFER, 0);
    glDeleteFramebuffers(1, &fbo);
    glDeleteTextures(1, &rtex);
    glViewport(0, 0, g_phys_w, g_phys_h);
    return rc;
}
