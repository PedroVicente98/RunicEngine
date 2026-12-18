#pragma once

#include <cstdint>
#include <functional>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <vector>

#include "AppEvent.hpp"
#include "Result.hpp"

// Runic::Window (WIN-1): an OS window on SDL3 and the input that arrives through it, turned into
// AppEvents. No SDL type appears here: the Vulkan instance and surface cross as opaque handles, and
// gamepads as the device IDs of the gamepad events. One thread, the main thread, creates windows
// and polls events (SDL requires it).

namespace Runic::Window {

inline constexpr std::uint32_t kDefaultWidth = 1280;
inline constexpr std::uint32_t kDefaultHeight = 720;

// Which video driver SDL tries first on Linux. Clients keep SDL's default (native Wayland first);
// the editor asks for X11 first, so on XWayland ImGui's SDL3 backend can create its viewports
// (RunicDocs › Standalone runtime and editor › Windows, docking and multi-viewport). Ignored on
// other systems.
enum class VideoDriverPreference : std::uint8_t { SystemDefault, X11First };

struct WindowSpec {
    std::string title;
    std::uint32_t width = kDefaultWidth;   // in screen coordinates
    std::uint32_t height = kDefaultHeight; // in screen coordinates
    bool resizable = true;
    bool borderless = false; // the editor draws its own title bar (with a hit test)
    bool vulkan = true;      // the window can get a Vulkan surface (the Renderer, REN-1)
    VideoDriverPreference driver = VideoDriverPreference::SystemDefault;
};

struct PixelSize {
    std::uint32_t width = 0;
    std::uint32_t height = 0;
};

// Where a focused text field is, in window coordinates, and the caret's offset inside it, so the
// input method opens its candidate list beside it.
struct TextInputArea {
    std::int32_t x = 0;
    std::int32_t y = 0;
    std::int32_t width = 0;
    std::int32_t height = 0;
    std::int32_t caret = 0;
};

enum class CursorShape : std::uint8_t { Arrow, IBeam, Hand, Crosshair, ResizeHorizontal, ResizeVertical, ResizeAll, NotAllowed };

// What a point of a borderless window is to the OS: the editor's title bar drags the window, its
// edges resize it.
enum class HitTestResult : std::uint8_t {
    Normal,
    Draggable,
    ResizeTopLeft,
    ResizeTop,
    ResizeTopRight,
    ResizeRight,
    ResizeBottomRight,
    ResizeBottom,
    ResizeBottomLeft,
    ResizeLeft,
};
// Called by the window system on the main thread, with the point in window coordinates.
using HitTest = std::function<HitTestResult(float x, float y)>;

// A window's icon: RGBA8 pixels, rows from the top, width × height × 4 bytes.
struct IconImage {
    std::uint32_t width = 0;
    std::uint32_t height = 0;
    std::span<const std::uint8_t> rgba;
};

// The system's file dialogs (the portal or zenity on Linux): what to pick, the filters and where to start.
enum class FileDialogKind : std::uint8_t { OpenFile, OpenFolder, SaveFile };
struct FileDialogFilter {
    std::string name;     // "Runic projects"
    std::string patterns; // extensions without the dot, separated by ';': "runicproject" or "png;jpg"
};
struct FileDialogSpec {
    FileDialogKind kind = FileDialogKind::OpenFile;
    std::vector<FileDialogFilter> filters; // files only
    std::string startIn;                   // a folder or a file; empty: the system's choice
};
// The path chosen, or none when the user cancelled or the dialog could not open (then `error` says why). Called
// once, on any thread: the system's dialog may answer from its own.
struct FileDialogResult {
    std::optional<std::string> path;
    std::string error;
};
using FileDialogCallback = std::function<void(FileDialogResult result)>;

// Receives the AppEvents a poll produces (the window layer forwards them to the host).
class EventSink {
  public:
    virtual ~EventSink() = default;
    virtual void Post(const Application::AppEvent &event) = 0;
};

// The window system's own window (SDL_Window *) and event (const SDL_Event *), as opaque values: for the
// RunicEditor's ImGui platform backend (EDT-1), which needs SDL's own and creates the windows of its viewports.
using NativeWindowHandle = void *;
using NativeEvent = const void *;
// Sees every event a poll takes, before the window turns its own into AppEvents.
using NativeEventHook = std::function<void(NativeEvent event)>;

// A Vulkan instance (VkInstance) and surface (VkSurfaceKHR), as opaque values.
using VulkanInstanceHandle = void *;
using VulkanSurfaceHandle = std::uint64_t;

class Window {
  public:
    // Starts SDL's video and gamepad subsystems for the first window, and opens the window.
    static Core::Result<std::unique_ptr<Window>> Create(const WindowSpec &spec);
    // A window another library opened on the window system (an ImGui viewport's, EDT-1), seen through this API so a
    // renderer can present to it. The result never closes it; it must not outlive it. Its events are not polled.
    static std::unique_ptr<Window> Adopt(NativeWindowHandle native);
    ~Window(); // closes the window; the last window shuts SDL down
    Window(const Window &) = delete;
    Window &operator=(const Window &) = delete;

    // Takes every pending event from the window system and posts the AppEvents they become, in
    // order: input, text, the window's own resize, focus and close (a QuitRequestEvent), gamepads.
    // Connected gamepads are opened here. Never blocks.
    void PollEvents(EventSink &sink);
    // Every event PollEvents takes goes to hook first, other windows' included; an empty function removes it.
    void SetNativeEventHook(NativeEventHook hook);
    NativeWindowHandle NativeHandle() const;

    PixelSize DrawableSize() const;      // pixels, what a swapchain uses
    const char *VideoDriverName() const; // "wayland", "x11", "offscreen"...
    void SetTitle(const std::string &title);

    // Text input (RunicDocs › UI, input and animation › Text input): while on, typed characters
    // arrive as TextInputEvents and an input method's composition as TextEditingEvents, which the
    // UI draws inline; the input method's candidate list opens beside the area.
    void StartTextInput(const TextInputArea &area);
    void SetTextInputArea(const TextInputArea &area);
    void StopTextInput();
    bool IsTextInputActive() const;

    void SetCursor(CursorShape shape);
    void SetCursorVisible(bool visible);
    // While on, the cursor is hidden and held in the window and mouse moves keep arriving (a first-person camera).
    bool SetMouseCaptured(bool captured);
    bool IsMouseCaptured() const;
    // The icon the window system shows for this window (the task bar, the switcher); false when it cannot.
    bool SetIcon(const IconImage &icon);
    // Opens the system's file dialog over this window and returns at once; the callback gets the answer later.
    void ShowFileDialog(const FileDialogSpec &spec, FileDialogCallback callback);

    // A borderless window's hit test (the editor's title bar); an empty function removes it.
    Core::Result<void> SetHitTest(HitTest hitTest);
    // The buttons of a title bar the application draws (EDT-1); closing is a QuitRequestEvent the application posts.
    void Minimize();
    void ToggleMaximized();
    bool IsMaximized() const;

    // Rumbles a gamepad, intensities from 0 to 1; false when the device does not rumble.
    bool RumbleGamepad(std::uint32_t device, float lowFrequency, float highFrequency, std::uint32_t milliseconds);

    // The Vulkan instance extensions a surface on this window needs (valid while SDL runs).
    static std::span<const char *const> RequiredVulkanInstanceExtensions();
    // A surface for this window (spec.vulkan must be on); the Renderer destroys it with the
    // instance's vkDestroySurfaceKHR before the window closes.
    Core::Result<VulkanSurfaceHandle> CreateVulkanSurface(VulkanInstanceHandle instance) const;

    struct Impl;

  private:
    explicit Window(std::unique_ptr<Impl> impl);
    std::unique_ptr<Impl> m_Impl;
};

} // namespace Runic::Window
