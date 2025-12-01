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
git clone https://github.com/user/sokol-depth-stencil-bug
cd sokol-depth-stencil-bug
make
./repro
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

## Analysis

Looking at `_sg_attachments_dim()` in sokol_gfx.h:

```c
_SOKOL_PRIVATE _sg_dimi_t _sg_attachments_dim(const _sg_attachments_ptrs_t* atts_ptrs) {
    if (atts_ptrs->ds_view) {
        return _sg_image_view_dim(atts_ptrs->ds_view);  // Prioritizes depth-stencil!
    } else {
        return _sg_image_view_dim(atts_ptrs->color_views[0]);
    }
}
```

The pass dimensions are taken from the depth-stencil attachment if present. However, this doesn't explain why subsequent passes (without depth-stencil) are affected.

The GL state is correctly set in `_sg_gl_begin_pass()`:
```c
glViewport(0, 0, _sg.cur_pass.dim.width, _sg.cur_pass.dim.height);
glScissor(0, 0, _sg.cur_pass.dim.width, _sg.cur_pass.dim.height);
```

Yet the clipping persists. This suggests either:
1. A sokol state cache inconsistency
2. A driver bug where FBO attachment changes don't fully propagate
3. Some GL state not being properly reset between passes

## Workaround

Don't mix render targets with and without depth-stencil attachments in the same frame. Either:
- Always include depth-stencil (even if unused)
- Never include depth-stencil
