# EditorUI/Source/Shell

`EditorUILayer.cpp`: the shell layer: ImGui's context, the render device and its screens, ImGui's SDL3 backend fed
through the window's native hook, multi-viewport (each panel window adopted and given a screen), the title bar and its
hit test, the dock space and the default layout, the panels, the upload and the draw of every screen.
`PanelRegistry.cpp`: the panels by ID and their ImGui window names; `IconText`. `DockLayouts.cpp`: layouts saved by
name in the user's folder. Filled by EDT-1.
