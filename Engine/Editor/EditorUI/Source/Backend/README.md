# EditorUI/Source/Backend

`ImGuiDeviceRenderer.hpp/.cpp`: ImGui's renderer on the RenderDevice: DevOverlay's (after imgui_impl_vulkan), with
every viewport of a frame uploaded together into one vertex and one index buffer and recorded into its own screen's
list, and the panels' textures (`ShowTexture`) beside ImGui's own. Filled by EDT-1.
