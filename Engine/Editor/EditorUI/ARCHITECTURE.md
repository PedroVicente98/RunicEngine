# Runic::EditorUI — module contract

Group: Editor · Headless: **never shipped** · Target: `Runic::EditorUI` (`runic_editorui`) · Packages: EDT-1

Source: RunicDocs › Architecture › Standalone runtime and editor (Engine) › The editor (Shell and styling; Windows,
docking and multi-viewport); Tools (Engine) (One look); Decisions log (Editor UI, 8 December 2026; Window library,
10 December 2026); Repositories, build targets and processes (Engine modules: Runic::EditorUI); Modules, work packages
and the implementation contract (EDT-1). Status: **EDT-1 implemented** (Phase A, slice 9). The folder map is
[README.md](README.md); the package is [RunicEngine#214](https://github.com/PedroVicente98/RunicEngine/issues/214).

## Purpose

The RunicEditor's shell: Dear ImGui's docking branch under a thin layer that every editor panel goes through. A panel
declares its ID, title, icon, menu entry and default dock, and draws its contents. The shell lays it out in the dock
space, lists it in the Window menu, saves where it is docked, and applies the theme around it, so no panel styles
itself (RunicDocs › Decisions log › Editor UI). It owns the editor's render device and screens. Panels dragged out of
the main window become OS windows of their own (multi-viewport, on by default where the window system allows it).

## Public API

Namespace `Runic::EditorUI`. No ImGui, SDL, yyjson or Vulkan type appears in a public header.

| Header | Holds |
| --- | --- |
| `EditorTheme.hpp` | `ThemeColor` (32 color tokens) and `ThemeColorKey`; `Theme` (the colors; window, frame, tab, popup, scrollbar and grab rounding; window and frame padding, item spacing, indent, scrollbar size; window, frame, popup and tab borders; the text font, its size and the icons' size; the base style); `DarkTheme` and `LightTheme` (ImGui's two styles as tokens); `ParseTheme`, `LoadTheme`; the theme file's keys |
| `EditorTheme.hpp` (18 December 2026) | `StoneTheme` (the default: Bearded Theme Monokai Stone's colors, VS Code's shapes, 15-pixel text), `kThemeBaseStone` (a theme file's `"base": "stone"`), `kStoneFontSizePx`; `ThemeAccents` and `MonokaiAccents` (green, yellow, red, blue, orange, purple) |
| `EditorIcons.hpp` | The icon font's codepoints the Engine's panels use (`kIconBox`, `kIconMonitor`...), its private-use range, `IconText` (an icon as UTF-8) |
| `EditorPanel.hpp` | `DockSlot` (Center, Left, Right, Bottom), `PanelSpec` (ID `namespace:name`, title, icon, menu entry, open at start, slot), `Panel` (`Spec`, `Draw`, `ReleaseDeviceResources`), `PanelRegistry` (`Add`, `Emplace`, `Count`, `Find`, `At`, `IsOpen`, `SetOpen`, `WindowName`) |
| `DockLayouts.hpp` | `LayoutStore` (`Save`, `Load`, `Names`, `Folder`: named layouts, one `.ini` file each), `kDefaultLayoutName` ("scene"), `UserEditorFolder` (the user's configuration folder, outside every project) |
| `EditorUILayer.hpp` | `EditorUILayerSpec` (the window layer, the application's name, the theme, the layout folder, multi-viewport, the custom title bar, the device's validation); `EditorFrameStats` (panels drawn, viewports, panels' own windows, draw commands); `EditorUILayer` (`Panels`, `Layouts`, `CurrentTheme`, `SetTheme`, `Device`, `MainScreen`, `ShowTexture`, `ForgetTexture`, `SaveLayout`, `LoadLayout`, `FloatPanel`, `AddMenuItem`, `LastFrame`, `MultiViewportActive`, `CustomTitleBarActive`, and the layer's hooks) |
| `EditorUILayer.hpp` (18 December 2026) | `EditorUILayer::SetDocumentTitle` (the project's name in the middle of the title bar and in the OS window's title); `EditorUILayer::ShowFileDialog`, `FileDialogChosen`, `FileDialogOpener` (the system's file dialog; the answer runs on the main thread at the next frame); `kTitleBarHeightPx`, `kTitleBarButtonWidthPx`. The title bar is fixed and flat: the Runic mark (a green R, also the window's icon), the menus, the title, the window buttons (close red when hovered) |
| `EditorWidgets.hpp` (18 December 2026) | `SelectableText`, `SelectableValue`, `SelectableTextBlock` (information text selected and copied with the mouse and Ctrl+C, "Copy all" on a right click), `CopyToClipboard`, `KeepNextWindowInside` |
| `EditorExtensions.hpp` | `EditorExtension` (name, add), `RegisterEditorExtension`, `EditorExtensions`, `AddEditorExtensions`, the `RUNIC_EDITOR_EXTENSION` macro: code linked into the RunicEditor (a game's Editor module, in the game's build tree) adds its panels when the shell is made. Added for GAME-1 (owner, 17 December 2026); GMOD-1's loaded game modules replace it |

- **The theme file** is JSON: `base` ("dark" or "light", the style it starts from), `name`, `colors` (token key →
  `#RRGGBB` or `#RRGGBBAA`), `rounding`, `spacing` (pairs as `[x, y]`), `borders`, `fonts` (`text`: a TTF or OTF
  file, `size`, `icon_size`). A file changes only the tokens it lists. Anything it cannot read fails with
  `<key>: <what is wrong>`: not JSON, an unknown key, a color that is not hex, a size below zero.
- **Every panel takes the theme**: the shell writes the theme into ImGui's style before each frame's panels, in one
  place (`Detail::ApplyTheme`); a theme set while running reaches every panel from the next frame. The dock space's
  background is the `window_background` token, a panel's the `panel_background` token.
- **The icon font** is Lucide 1.94.0 (ISC), compiled into the program as bytes (`lucide::font`) and merged into the
  text font, so a title or a menu entry writes an icon as a character (`IconText`).
- **The text fonts** (owner, 18 December 2026): Inter 4.1 Regular for text and SemiBold for headings, JetBrains Mono
  2.304 for logs and columns of numbers, all OFL 1.1, compiled in as bytes (`inter::font`, `jetbrains_mono::font`).
  The theme's `textFont` file, when given, replaces Inter Regular. Each font gets Lucide's icons merged in, and the
  icons' private-use range is excluded from the text fonts (Inter has glyphs there that would hide the icons).
  `PushHeadingFont`, `PushMonospaceFont` and `PopFont` switch fonts; `SelectableTextBlock` is in the monospace font.
- **The tool strip** (`SetToolbar`, 18 December 2026): a bar under the title bar, `kToolbarHeightPx` high, where the
  program draws its tools each frame (the RunicEditor's Play, Pause and Step); the dock space starts below it.
  `ToolbarButton` is a flat square icon button, lit in the accent color while active; `StateLabel` is a colored dot
  (green running, yellow paused, red stopped) and a text.
- **Layout › Reset to the built-in layout** docks every panel in its built-in place again, floating ones included;
  only "Save as default" writes it.
- **A panel's window** is named `<icon> <title>###<id>`: ImGui finds it by its ID whatever its title shows, so a
  saved layout keeps its place across renames.
- **Layouts** are ImGui's own `.ini` text for its dock nodes and windows, stored by name in the user's folder
  (`$XDG_CONFIG_HOME/RunicEditor/layouts`, `%APPDATA%\RunicEditor\layouts`,
  `~/Library/Application Support/RunicEditor/layouts`), never in a project's git. The shell opens with "scene" when
  the user saved it (also saved when the shell detaches), otherwise with each panel docked in its slot. Names are
  lowercase letters, digits, `_` and `-`.
- **The frame**: the title bar (the application's name and the File, Window and Layout menus; with the custom title
  bar, the minimize, maximize and close buttons at its right), the dock space over the rest of the main window, then
  every open panel. A panel closed with its tab's button stays closed until the Window menu opens it.
- **Multi-viewport**: on when the spec asks and ImGui's SDL3 backend says the window system can place windows (X11,
  Windows, macOS; not native Wayland, not SDL's offscreen driver, which is why the RunicEditor asks SDL for X11 first,
  RunicDocs › Windows, docking and multi-viewport). Each OS window ImGui opens for a panel becomes a `Window` through
  `Window::Adopt` and gets a screen of its own (the device's `WindowCreate`, Godot's sub-window, numbered from
  `kMainWindowId + 1`); every screen is drawn and presented each frame.
- **The custom title bar**: with a borderless window, the shell sets the window's hit test (`Window::SetHitTest`):
  the title bar's empty stretch drags the window, its edges resize it. Where the window system refuses the hit test,
  or the spec turns it off, the system's title bar stays and the buttons are not drawn.
- **Viewports as render targets**: a panel draws a scene into a render target with the shell's device and shows it
  with `ImGui::Image(ShowTexture(texture))`; the texture stays the panel's, released with `ForgetTexture`.
- **Input**: ImGui's SDL3 backend reads SDL's own events through the window's native hook
  (`Window::SetNativeEventHook`), before the window turns them into AppEvents; an AppEvent ImGui wants (the mouse over
  a panel, the keyboard in a field) is handled and goes no further down the stack.
- **Without a window** (the tests): no device and no drawing; the frames still run, on a 1280 by 720 display.

## Owns

- ImGui's context for the editor, its style (from the theme) and its font atlas (the text font and the icons).
- The editor's render device, the main window's screen and one screen per panel window; ImGui's renderer on the
  device (`Source/Backend/ImGuiDeviceRenderer`: DevOverlay's, with every viewport of a frame uploaded together into one
  vertex and one index buffer, and panels' textures beside ImGui's own; since the Renderer's REN-6 step 3 on Godot's
  device API: ImGui's vertex format, an index array per command freed at the next upload, a pipeline per framebuffer
  format, a command whose panel texture was freed skipped); its shader (`editor_ui.glsl`).
- The panels added to its registry, the layout store, the menu items a program adds.

## Does not own

- The window and its events (Window), what a panel draws (the panel's module), the scenes a viewport panel renders
  (the Renderer's SceneRenderer, the panel's).
- The project, its modules and the local world (ProjectManager, EDT-2), the Outliner and Inspector docks (EDT-2).

## Allowed dependencies

Any Engine module (the row's `ALLOWS_ANY_MODULE`); EDT-1 links Runic::Application, Runic::Window and Runic::Renderer
(public: the layer, the spec's window layer, the device). Third parties, private: Dear ImGui (`imgui`), ImGui's SDL3
backend (`imgui_sdl3`, compiled from the pinned ImGui against the pinned SDL3), SDL3 (`sdl3`, the viewports' windows),
yyjson (`yyjson`, the theme file), the Lucide font (`lucide`) and the Inter and JetBrains Mono fonts (`inter`,
`jetbrains_mono`, 18 December 2026). EDT-1 added `imgui_sdl3` and `lucide` to `cmake/Dependencies.cmake` (pinned,
SHA-256 checked) and the five IDs to the catalog row's `THIRD_PARTY`; the owner's font choice added the other two.

## Forbidden dependencies

Every public header naming a library type. The module is never shipped: no headless or shipping target reaches it.

## Threading and tick model

The main thread only, like every layer (SDL requires it for windows). ImGui's context is the shell's own
(`ImGui::SetCurrentContext` around each use, the native hook included), so the development overlay's context never
shares state with it.

## Data ownership

The shell owns the device: it is made in `OnAttach` and freed in `OnDetach`, after every panel's
`ReleaseDeviceResources`, after the panels' windows close and before the window layer below closes the main window.
The spec's window layer belongs to the program and outlives the shell.

## Integration points

- Window (EDT-1's interface change, made in Window in the same slice and recorded in its contract):
  `NativeWindowHandle`, `NativeEvent`, `NativeEventHook`, `Window::Adopt`, `SetNativeEventHook`, `NativeHandle`,
  `Minimize`, `ToggleMaximized`, `IsMaximized`.
- Renderer: `RenderDevice` (screens, the draw), `TextureId` for `ShowTexture`. The editor's two screens drawn from one
  uploaded buffer found a gap in the render graph's barriers, fixed in the Renderer in the same slice (its contract,
  REN-1: every reader of a write carries the write's memory dependency; Godot 4.8's graph has the same gap, and the
  fix stays in the Renderer's 4.8 port, REN-6). `MainScreen()` is `kMainWindowId`, the screen `RenderDevice::Create`
  makes for the main window.
- The RunicEditor (`Engine/Programs/RunicEditor`): pushes the window layer, the shell above it, and its panels.

## Work packages

| ID | Package | Done when | Status |
| --- | --- | --- | --- |
| EDT-1 | The RunicEditor shell: an ImGui Application on the entry point with the Runic::EditorUI layer (theme tokens from a JSON file, an icon font, the panel API), the docking branch with multi-viewport on by default, the dock-space API with named layouts saved per user, viewports as render targets, and the title bar per OS in Runic::Window with the system bar as the fallback | The editor opens, docks panels and saves the layout; a panel dragged out becomes its own window on X11, Windows and macOS; every panel takes the theme | **Implemented** (Phase A, slice 9): `RunicEditorUITests` (18 tests: `EditorTheme.*`, `PanelRegistry.*`, `LayoutStore.*`, `EditorShell.*` without a window, a linked extension included; `EditorOnScreen.*` on SDL's offscreen window with the validation layer); RunicEditor's CTests `programs.runic_editor` (offscreen: three panels docked and drawn, the viewport's scene rendered, validation clean) and `programs.runic_editor_viewports` (X11: a panel moved past the main window's edge gets an OS window and a swapchain of its own, validation clean). Checked on Linux (X11 through XWayland); Windows and macOS are not yet run |

## Future extensions

- Switching layouts while the editor runs (the Layout menu loads one for windows not yet open; a full switch rebuilds
  the dock nodes), a layout per workflow (scene, animation, AI, data) offered by the tools that add them.
- A theme's text font changed while running (today it is read when the shell attaches).
- High-DPI: fonts and sizes at the window's content scale.
- One ImGui renderer for DevOverlay and EditorUI (today each module has its own copy).
- The title bar's look per OS (macOS's buttons on the left), checked on Windows and macOS with the multi-viewport.
