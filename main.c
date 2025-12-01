/**
 * Minimal Reproduction: Depth-Stencil State Poisoning Bug
 *
 * This example demonstrates a bug where rendering to a small RT with
 * depth-stencil causes subsequent renders to larger RTs to be clipped.
 *
 * Expected: Full-screen gradient covers entire window
 * Bug: Gradient is clipped to 200x200 (size of first RT)
 *
 * Build: make
 * Run: ./repro
 */

#define SOKOL_IMPL
#if defined(__APPLE__)
    #define SOKOL_METAL
#elif defined(__linux__)
    #define SOKOL_GLCORE
#endif

#include "sokol_app.h"
#ifdef USE_FIXED_HEADER
#include "sokol_gfx_fixed.h"
#else
#include "sokol_gfx.h"
#endif
#include "sokol_glue.h"
#include "sokol_log.h"

#define STB_IMAGE_WRITE_IMPLEMENTATION
#include "stb_image_write.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

// GL headers for state queries
#if defined(__linux__)
#include <GL/gl.h>
#elif defined(__APPLE__)
#include <OpenGL/gl3.h>
#endif

// ============================================================================
// Shader source (embedded)
// ============================================================================

static const char* vs_source =
    "#version 410\n"
    "in vec2 position;\n"
    "out vec2 frag_pos;\n"
    "void main() {\n"
    "    gl_Position = vec4(position, 0.0, 1.0);\n"
    "    frag_pos = position;\n"
    "}\n";

static const char* fs_source =
    "#version 410\n"
    "in vec2 frag_pos;\n"
    "out vec4 frag_color;\n"
    "void main() {\n"
    "    float t = (frag_pos.x + 1.0) * 0.5;\n"
    "    frag_color = vec4(1.0 - t, t, 0.0, 1.0);\n"
    "}\n";

// ============================================================================
// Resources
// ============================================================================

// Small RT with depth-stencil (simulates viewport)
static sg_image small_color_img;
static sg_image small_depth_img;
static sg_view small_color_att_view;
static sg_view small_depth_att_view;

// Large RT for test (simulates accumulator)
static sg_image large_color_img;
static sg_view large_color_att_view;

// Gradient quad pipeline
static sg_shader gradient_shd;
static sg_pipeline gradient_pip_with_depth;
static sg_pipeline gradient_pip_no_depth;
static sg_buffer quad_vbuf;

// Config
#define SMALL_RT_SIZE 200
static int large_rt_width = 0;
static int large_rt_height = 0;

// ============================================================================
// Setup
// ============================================================================

static void create_small_rt_with_depth(void) {
    small_color_img = sg_make_image(&(sg_image_desc){
        .type = SG_IMAGETYPE_2D,
        .usage.color_attachment = true,
        .width = SMALL_RT_SIZE,
        .height = SMALL_RT_SIZE,
        .pixel_format = SG_PIXELFORMAT_RGBA8,
        .sample_count = 1,
        .label = "small-color-img",
    });
    small_color_att_view = sg_make_view(&(sg_view_desc){
        .color_attachment.image = small_color_img,
        .label = "small-color-att-view",
    });

    small_depth_img = sg_make_image(&(sg_image_desc){
        .type = SG_IMAGETYPE_2D,
        .usage.depth_stencil_attachment = true,
        .width = SMALL_RT_SIZE,
        .height = SMALL_RT_SIZE,
        .pixel_format = SG_PIXELFORMAT_DEPTH_STENCIL,
        .sample_count = 1,
        .label = "small-depth-img",
    });
    small_depth_att_view = sg_make_view(&(sg_view_desc){
        .depth_stencil_attachment.image = small_depth_img,
        .label = "small-depth-att-view",
    });

    printf("[SETUP] Created small RT: %dx%d with depth-stencil\n",
           SMALL_RT_SIZE, SMALL_RT_SIZE);
}

static void create_large_rt(int width, int height) {
    large_rt_width = width;
    large_rt_height = height;

    large_color_img = sg_make_image(&(sg_image_desc){
        .type = SG_IMAGETYPE_2D,
        .usage.color_attachment = true,
        .width = width,
        .height = height,
        .pixel_format = SG_PIXELFORMAT_RGBA8,
        .sample_count = 1,
        .label = "large-color-img",
    });
    large_color_att_view = sg_make_view(&(sg_view_desc){
        .color_attachment.image = large_color_img,
        .label = "large-color-att-view",
    });

    printf("[SETUP] Created large RT: %dx%d (no depth)\n", width, height);
}

static void create_gradient_resources(void) {
    static const float quad_verts[] = {
        -1.0f, -1.0f,
         1.0f, -1.0f,
        -1.0f,  1.0f,
         1.0f, -1.0f,
         1.0f,  1.0f,
        -1.0f,  1.0f,
    };

    quad_vbuf = sg_make_buffer(&(sg_buffer_desc){
        .data = SG_RANGE(quad_verts),
        .label = "quad-vbuf",
    });

    gradient_shd = sg_make_shader(&(sg_shader_desc){
        .vertex_func.source = vs_source,
        .fragment_func.source = fs_source,
        .attrs[0].glsl_name = "position",
        .label = "gradient-shader",
    });

    gradient_pip_with_depth = sg_make_pipeline(&(sg_pipeline_desc){
        .shader = gradient_shd,
        .layout.attrs[0].format = SG_VERTEXFORMAT_FLOAT2,
        .colors[0].pixel_format = SG_PIXELFORMAT_RGBA8,
        .depth = {
            .pixel_format = SG_PIXELFORMAT_DEPTH_STENCIL,
            .compare = SG_COMPAREFUNC_ALWAYS,
            .write_enabled = false,
        },
        .label = "gradient-pip-with-depth",
    });

    gradient_pip_no_depth = sg_make_pipeline(&(sg_pipeline_desc){
        .shader = gradient_shd,
        .layout.attrs[0].format = SG_VERTEXFORMAT_FLOAT2,
        .colors[0].pixel_format = SG_PIXELFORMAT_RGBA8,
        .depth.pixel_format = SG_PIXELFORMAT_NONE,
        .label = "gradient-pip-no-depth",
    });

    printf("[SETUP] Created gradient shader and pipelines\n");
}

// ============================================================================
// Test Logic
// ============================================================================

static void query_gl_state(const char* label) {
#if defined(__linux__)
    GLint vp[4], sc[4];
    GLboolean scissor_test;
    glGetIntegerv(GL_VIEWPORT, vp);
    glGetIntegerv(GL_SCISSOR_BOX, sc);
    glGetBooleanv(GL_SCISSOR_TEST, &scissor_test);
    printf("[GL %s] VIEWPORT=%d,%d %dx%d SCISSOR=%d,%d %dx%d SCISSOR_TEST=%d\n",
           label, vp[0], vp[1], vp[2], vp[3], sc[0], sc[1], sc[2], sc[3], scissor_test);
#else
    (void)label;
#endif
}

static void save_large_rt_to_png(const char* filename) {
#if defined(__linux__)
    sg_gl_image_info info = sg_gl_query_image_info(large_color_img);
    if (info.tex[0] == 0) {
        printf("[ERROR] Failed to get GL texture ID\n");
        return;
    }

    int w = large_rt_width;
    int h = large_rt_height;
    unsigned char* pixels = (unsigned char*)malloc((size_t)(w * h * 4));
    unsigned char* flipped = (unsigned char*)malloc((size_t)(w * h * 4));

    glBindTexture(GL_TEXTURE_2D, info.tex[0]);
    glGetTexImage(GL_TEXTURE_2D, 0, GL_RGBA, GL_UNSIGNED_BYTE, pixels);

    for (int y = 0; y < h; y++) {
        memcpy(flipped + y * w * 4, pixels + (h - 1 - y) * w * 4, (size_t)(w * 4));
    }

    stbi_write_png(filename, w, h, 4, flipped, w * 4);

    int drawn = 0;
    for (int i = 0; i < w * h; i++) {
        if (flipped[i * 4 + 0] > 0 || flipped[i * 4 + 1] > 0) {
            drawn++;
        }
    }
    float coverage = (float)drawn / (float)(w * h) * 100.0f;
    printf("[RESULT] %s: %d/%d pixels drawn (%.1f%% coverage)\n",
           filename, drawn, w * h, coverage);

    if (coverage < 50.0f) {
        printf("\n*** BUG REPRODUCED ***\n");
        printf("Expected: ~100%% coverage (full gradient)\n");
        printf("Actual: %.1f%% coverage (clipped to %dx%d)\n\n",
               coverage, SMALL_RT_SIZE, SMALL_RT_SIZE);
    } else {
        printf("[OK] Full coverage - no bug\n");
    }

    free(pixels);
    free(flipped);
#else
    (void)filename;
    printf("[INFO] PNG saving only implemented for Linux/GL\n");
#endif
}

static void run_test(void) {
    static int frame_count = 0;
    frame_count++;
    if (frame_count > 3) return;

    printf("\n========== FRAME %d ==========\n", frame_count);

    // STEP 1: Render to small RT WITH depth-stencil
    printf("[STEP 1] Rendering to small RT (%dx%d) WITH depth-stencil\n",
           SMALL_RT_SIZE, SMALL_RT_SIZE);

    sg_begin_pass(&(sg_pass){
        .attachments = {
            .colors[0] = small_color_att_view,
            .depth_stencil = small_depth_att_view,
        },
        .action = {
            .colors[0] = {
                .load_action = SG_LOADACTION_CLEAR,
                .clear_value = {0.2f, 0.2f, 0.3f, 1.0f},
            },
            .depth = { .load_action = SG_LOADACTION_CLEAR, .clear_value = 1.0f },
            .stencil = { .load_action = SG_LOADACTION_CLEAR, .clear_value = 0 },
        },
    });

    query_gl_state("after small RT begin_pass");

    sg_apply_pipeline(gradient_pip_with_depth);
    sg_apply_bindings(&(sg_bindings){.vertex_buffers[0] = quad_vbuf});
    sg_draw(0, 6, 1);
    sg_end_pass();

    query_gl_state("after small RT end_pass");

    // STEP 2: Render to large RT WITHOUT depth-stencil
    printf("[STEP 2] Rendering to large RT (%dx%d) WITHOUT depth-stencil\n",
           large_rt_width, large_rt_height);

    sg_begin_pass(&(sg_pass){
        .attachments = { .colors[0] = large_color_att_view },
        .action = {
            .colors[0] = {
                .load_action = SG_LOADACTION_CLEAR,
                .clear_value = {0.0f, 0.0f, 0.0f, 1.0f},
            },
        },
    });

    query_gl_state("after large RT begin_pass");

    sg_apply_pipeline(gradient_pip_no_depth);
    sg_apply_bindings(&(sg_bindings){.vertex_buffers[0] = quad_vbuf});

    query_gl_state("after apply_pipeline");

    sg_draw(0, 6, 1);
    sg_end_pass();

    query_gl_state("after large RT end_pass");

    save_large_rt_to_png("result.png");
}

// ============================================================================
// Sokol Callbacks
// ============================================================================

static void init(void) {
    sg_setup(&(sg_desc){
        .environment = sglue_environment(),
        .logger.func = slog_func,
    });

    int w = sapp_width();
    int h = sapp_height();

    create_small_rt_with_depth();
    create_large_rt(w, h);
    create_gradient_resources();

    printf("[INIT] Window size: %dx%d\n", w, h);
}

static void frame(void) {
    run_test();

    sg_begin_pass(&(sg_pass){
        .action.colors[0] = { .load_action = SG_LOADACTION_CLEAR, .clear_value = {0.1f, 0.1f, 0.15f, 1.0f} },
        .swapchain = sglue_swapchain(),
    });
    sg_end_pass();
    sg_commit();
}

static void cleanup(void) {
    sg_destroy_buffer(quad_vbuf);
    sg_destroy_pipeline(gradient_pip_with_depth);
    sg_destroy_pipeline(gradient_pip_no_depth);
    sg_destroy_shader(gradient_shd);
    sg_destroy_view(large_color_att_view);
    sg_destroy_image(large_color_img);
    sg_destroy_view(small_depth_att_view);
    sg_destroy_view(small_color_att_view);
    sg_destroy_image(small_depth_img);
    sg_destroy_image(small_color_img);
    sg_shutdown();
}

sapp_desc sokol_main(int argc, char* argv[]) {
    (void)argc; (void)argv;
    return (sapp_desc){
        .init_cb = init,
        .frame_cb = frame,
        .cleanup_cb = cleanup,
        .width = 1280,
        .height = 720,
        .window_title = "sokol depth-stencil bug repro",
        .icon.sokol_default = true,
        .logger.func = slog_func,
    };
}
