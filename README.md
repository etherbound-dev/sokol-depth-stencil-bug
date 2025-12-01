# sokol-gfx Depth-Stencil State Poisoning Bug

## Summary

Rendering to a small render target **with depth-stencil attachment**, then rendering to a larger render target **without depth-stencil attachment**, causes the second render to be clipped to the dimensions of the first RT.

## Environment

- **OS**: Linux (Fedora 43, kernel 6.17.8)
- **GPU**: AMD Radeon 860M Graphics (RDNA 3.5, gfx1152)
- **Driver**: Mesa 25.2.7 (radeonsi, LLVM 21.1.5)
- **OpenGL**: 4.6 (Compatibility Profile)
- **sokol commit**: 3103277b7dc5c339a6f475816014e7963c9a5474 (2025-11-28)

## Steps to Reproduce

```bash
git clone https://github.com/etherbound-dev/sokol-depth-stencil-bug
cd sokol-depth-stencil-bug
make && ./repro      # Bug: ~1% coverage (200x200 clipped)
make fixed           # Fix: 100% coverage (full gradient)
```

All headers (sokol + stb) are included in the repo.

## Expected Behavior

The large RT (1280x720 or window size) should be filled with a red-to-green horizontal gradient.

`result.png` should show ~100% pixel coverage.

## Actual Behavior

The gradient is clipped to 200x200 pixels in the bottom-left corner.

`result.png` shows only ~1% pixel coverage.

## Key Observations

1. GL state queries show **correct** viewport/scissor after `sg_begin_pass` on the large RT:
   ```
   [GL after large RT begin_pass] VIEWPORT=0,0 1280x720 SCISSOR=0,0 1280x720
   ```

2. Despite correct GL state, rendering is clipped to 200x200.

3. The bug only occurs when the first RT has a depth-stencil attachment.

4. Removing the depth-stencil attachment from the first RT fixes the issue.

## Minimal Code

```c
// STEP 1: Render to 200x200 RT WITH depth-stencil
sg_begin_pass(&(sg_pass){
    .attachments = {
        .colors[0] = small_color_att_view,
        .depth_stencil = small_depth_att_view,  // <-- This causes the bug
    },
    // ...
});
sg_apply_pipeline(pip_with_depth);
sg_draw(0, 6, 1);
sg_end_pass();

// STEP 2: Render to 1280x720 RT WITHOUT depth-stencil
sg_begin_pass(&(sg_pass){
    .attachments = {
        .colors[0] = large_color_att_view,
        // NO depth-stencil
    },
    // ...
});
sg_apply_pipeline(pip_no_depth);
sg_draw(0, 6, 1);  // <-- This draw is clipped to 200x200!
sg_end_pass();
```

## Root Cause

The GL backend uses a **single shared FBO** (`_sg.gl.fb`) for all offscreen passes. In `_sg_gl_begin_pass()`:

```c
glBindFramebuffer(GL_FRAMEBUFFER, _sg.gl.fb);
// attaches color views...
if (atts->ds_view) {
    // attaches depth-stencil...
}
// BUT: never detaches old attachments when not present!
```

When rendering to a pass WITH depth-stencil, the 200x200 depth-stencil is attached to the FBO. On the subsequent pass WITHOUT depth-stencil, **the old attachment is never detached** - it remains bound.

OpenGL FBOs are constrained by their smallest attachment. Even though `glViewport`/`glScissor` are set correctly, the FBO still has the 200x200 depth-stencil attached, causing the clipping.

## Proposed Fix

In `_sg_gl_begin_pass()`, explicitly detach unused attachments:

```c
// After attaching color views, detach unused slots:
for (int i = atts->num_color_views; i < SG_MAX_COLOR_ATTACHMENTS; i++) {
    glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0 + i, GL_TEXTURE_2D, 0, 0);
}

// After the ds_view block, add else to detach:
if (atts->ds_view) {
    // ... existing attachment code ...
} else {
    glFramebufferTexture2D(GL_FRAMEBUFFER, GL_DEPTH_STENCIL_ATTACHMENT, GL_TEXTURE_2D, 0, 0);
}
```

The fixed header is included as `sokol_gfx_fixed.h` - run `make fixed` to verify.
