# DevOverlay/Source/Overlay

The overlay layer and its ImGui backends (DEV-1), namespace `Runic::DevOverlay::Detail`:

| File | Holds |
| --- | --- |
| `DevOverlayLayer.cpp` | The layer: ImGui's context, the frame (the page with the debug layer toggles, the view mode and the render info, then every layer's OnDevUI), the keys, Record. |
| `ImGuiInput.hpp/.cpp` | AppEvents into ImGui's input queue, keys by USB HID usage; whether ImGui wants the event. |
| `ImGuiRenderer.hpp/.cpp` | ImGui's renderer on the RenderDevice: the texture requests, the vertex and index buffers, a pipeline per screen format, a scissor per command. |

Filled by DEV-1.
