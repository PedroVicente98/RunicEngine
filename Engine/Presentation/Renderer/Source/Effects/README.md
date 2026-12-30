# Renderer › Source/Effects

Godot's effects (`servers/rendering/renderer_rd/effects/`), rewritten in Runic types, each with Godot's MIT header and
its line of origin. Filled by REN-6: checkpoint 1, step 6, part 4 brings the tonemapper the scene renderer's frame ends
with; the copy, resolve, screen-space, TAA, FSR2, VRS, debug and luminance effects and the others come with checkpoint
5, the mobile renderer's versions never (the parity table's Mobile row).

| File | Holds |
| --- | --- |
| `ToneMapper.hpp`, `.cpp` | Godot's `ToneMapper` (`effects/tone_mapper.h`, `.cpp`, D132): its push constant, its settings (exposure, white, the tonemapper and its parameters, glow, auto exposure, the adjustments and color correction, FXAA, debanding, the views, sRGB conversion) and `tonemapper()`, which fills the push constant, takes its uniform sets from the uniform set cache and draws one triangle into the destination framebuffer with the pipeline of its variant and the framebuffer's format. Its shader's variants are baked (`../Shaders/BuiltIn/tonemap.glsl`): the four that are not multiview; the multiview ones are disabled, as Godot disables them without XR. |
