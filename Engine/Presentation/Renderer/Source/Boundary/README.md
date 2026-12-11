# Renderer › Source/Boundary

Everything that enters or leaves the Renderer (RunicDocs › Godot-derived code › The boundary of every derived
module). Only the files here (and `Public/`) include other modules' headers; the configure-time boundary check fails
the build otherwise. Filled by REN-1.

| File | Holds |
| --- | --- |
| `WindowSurfaces.hpp`, `.cpp` | From Runic::Window: the instance extensions a surface needs, the window's surface for a screen, its drawable size. |
