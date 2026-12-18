// Window (Window.hpp) on SDL3: SDL's lifetime, the window, polling, text input, cursors, the hit
// test, gamepads and the Vulkan surface.

#include "Window.hpp"

#include "../Events/EventTranslation.hpp"

#include "Assert.hpp"
#include "Log.hpp"

#include <SDL3/SDL.h>
#include <SDL3/SDL_vulkan.h>

#include <array>
#include <cstdint>
#include <memory>
#include <string>
#include <type_traits>
#include <unordered_map>
#include <utility>
#include <vector>

namespace Runic::Window {

namespace {

constexpr SDL_InitFlags kSubsystems = SDL_INIT_VIDEO | SDL_INIT_GAMEPAD;
// SDL's video driver list when the editor asks for X11 first (Wayland is the fallback).
constexpr const char *kX11FirstDrivers = "x11,wayland";
// The input method draws its candidate list; the UI draws the composition inline from
// TextEditingEvents.
constexpr const char *kImeDrawsCandidatesOnly = "composition";
constexpr float kMaxRumbleIntensity = 1.0f;
constexpr float kRumbleScale = 65535.0f;
constexpr std::size_t kRgbaBytes = 4; // an icon's pixel
constexpr bool kPickOne = false;      // a dialog picks one file or folder
constexpr std::size_t kCursorShapeCount = static_cast<std::size_t>(CursorShape::NotAllowed) + 1;

// SDL is started by the first window and shut down with the last (main thread only).
int g_OpenWindows = 0;

SDL_SystemCursor ToSystemCursor(CursorShape shape) {
    switch (shape) {
    case CursorShape::IBeam:
        return SDL_SYSTEM_CURSOR_TEXT;
    case CursorShape::Hand:
        return SDL_SYSTEM_CURSOR_POINTER;
    case CursorShape::Crosshair:
        return SDL_SYSTEM_CURSOR_CROSSHAIR;
    case CursorShape::ResizeHorizontal:
        return SDL_SYSTEM_CURSOR_EW_RESIZE;
    case CursorShape::ResizeVertical:
        return SDL_SYSTEM_CURSOR_NS_RESIZE;
    case CursorShape::ResizeAll:
        return SDL_SYSTEM_CURSOR_MOVE;
    case CursorShape::NotAllowed:
        return SDL_SYSTEM_CURSOR_NOT_ALLOWED;
    case CursorShape::Arrow:
    default:
        return SDL_SYSTEM_CURSOR_DEFAULT;
    }
}

SDL_HitTestResult ToSdlHitTest(HitTestResult result) {
    switch (result) {
    case HitTestResult::Draggable:
        return SDL_HITTEST_DRAGGABLE;
    case HitTestResult::ResizeTopLeft:
        return SDL_HITTEST_RESIZE_TOPLEFT;
    case HitTestResult::ResizeTop:
        return SDL_HITTEST_RESIZE_TOP;
    case HitTestResult::ResizeTopRight:
        return SDL_HITTEST_RESIZE_TOPRIGHT;
    case HitTestResult::ResizeRight:
        return SDL_HITTEST_RESIZE_RIGHT;
    case HitTestResult::ResizeBottomRight:
        return SDL_HITTEST_RESIZE_BOTTOMRIGHT;
    case HitTestResult::ResizeBottom:
        return SDL_HITTEST_RESIZE_BOTTOM;
    case HitTestResult::ResizeBottomLeft:
        return SDL_HITTEST_RESIZE_BOTTOMLEFT;
    case HitTestResult::ResizeLeft:
        return SDL_HITTEST_RESIZE_LEFT;
    case HitTestResult::Normal:
    default:
        return SDL_HITTEST_NORMAL;
    }
}

SDL_Rect ToRect(const TextInputArea &area) { return SDL_Rect{area.x, area.y, area.width, area.height}; }

// VkSurfaceKHR is a pointer on 64-bit systems and a 64-bit integer on 32-bit ones.
template <class Surface> VulkanSurfaceHandle ToSurfaceHandle(Surface surface) {
    if constexpr (std::is_pointer_v<Surface>) {
        return static_cast<VulkanSurfaceHandle>(reinterpret_cast<std::uintptr_t>(surface));
    } else {
        return static_cast<VulkanSurfaceHandle>(surface);
    }
}

Uint16 ToRumble(float intensity) {
    const float clamped = intensity < 0.0f ? 0.0f : (intensity > kMaxRumbleIntensity ? kMaxRumbleIntensity : intensity);
    return static_cast<Uint16>(clamped * kRumbleScale);
}

} // namespace

struct Window::Impl {
    SDL_Window *window = nullptr;
    SDL_WindowID id = 0;
    bool adopted = false; // another library's window: never closed here
    HitTest hitTest;
    NativeEventHook nativeHook;
    std::array<SDL_Cursor *, kCursorShapeCount> cursors{};
    std::unordered_map<SDL_JoystickID, SDL_Gamepad *> gamepads;

    static SDL_HitTestResult SDLCALL OnHitTest(SDL_Window *, const SDL_Point *point, void *data) {
        const auto *self = static_cast<const Impl *>(data);
        if (!self->hitTest) {
            return SDL_HITTEST_NORMAL;
        }
        return ToSdlHitTest(self->hitTest(static_cast<float>(point->x), static_cast<float>(point->y)));
    }
};

Core::Result<std::unique_ptr<Window>> Window::Create(const WindowSpec &spec) {
    if (g_OpenWindows == 0) {
        if (spec.driver == VideoDriverPreference::X11First) {
            SDL_SetHint(SDL_HINT_VIDEO_DRIVER, kX11FirstDrivers);
        }
        SDL_SetHint(SDL_HINT_IME_IMPLEMENTED_UI, kImeDrawsCandidatesOnly);
        if (!SDL_Init(kSubsystems)) {
            return Core::Fail(std::string("SDL could not start its video and gamepad subsystems: ") + SDL_GetError());
        }
    }
    SDL_WindowFlags flags = SDL_WINDOW_HIGH_PIXEL_DENSITY;
    if (spec.resizable) {
        flags |= SDL_WINDOW_RESIZABLE;
    }
    if (spec.borderless) {
        flags |= SDL_WINDOW_BORDERLESS;
    }
    if (spec.vulkan) {
        flags |= SDL_WINDOW_VULKAN;
    }
    SDL_Window *window =
        SDL_CreateWindow(spec.title.c_str(), static_cast<int>(spec.width), static_cast<int>(spec.height), flags);
    if (window == nullptr) {
        std::string error = std::string("SDL could not open the window: ") + SDL_GetError();
        if (g_OpenWindows == 0) {
            SDL_QuitSubSystem(kSubsystems);
            SDL_Quit();
        }
        return Core::Fail(std::move(error));
    }
    ++g_OpenWindows;
    auto impl = std::make_unique<Impl>();
    impl->window = window;
    impl->id = SDL_GetWindowID(window);
    return std::unique_ptr<Window>(new Window(std::move(impl)));
}

std::unique_ptr<Window> Window::Adopt(NativeWindowHandle native) {
    auto impl = std::make_unique<Impl>();
    impl->window = static_cast<SDL_Window *>(native);
    impl->id = SDL_GetWindowID(impl->window);
    impl->adopted = true;
    return std::unique_ptr<Window>(new Window(std::move(impl)));
}

void Window::SetNativeEventHook(NativeEventHook hook) { m_Impl->nativeHook = std::move(hook); }

NativeWindowHandle Window::NativeHandle() const { return m_Impl->window; }

Window::Window(std::unique_ptr<Impl> impl) : m_Impl(std::move(impl)) {}

Window::~Window() {
    if (m_Impl->adopted) {
        return; // its owner closes it
    }
    for (auto &[id, gamepad] : m_Impl->gamepads) {
        SDL_CloseGamepad(gamepad);
    }
    for (SDL_Cursor *cursor : m_Impl->cursors) {
        if (cursor != nullptr) {
            SDL_DestroyCursor(cursor);
        }
    }
    SDL_DestroyWindow(m_Impl->window);
    --g_OpenWindows;
    if (g_OpenWindows == 0) {
        SDL_QuitSubSystem(kSubsystems);
        SDL_Quit();
    }
}

void Window::PollEvents(EventSink &sink) {
    SDL_Event event;
    while (SDL_PollEvent(&event)) {
        if (m_Impl->nativeHook) {
            m_Impl->nativeHook(&event);
        }
        if (event.type == SDL_EVENT_GAMEPAD_ADDED) {
            SDL_Gamepad *gamepad = SDL_OpenGamepad(event.gdevice.which);
            if (gamepad == nullptr) {
                RUNIC_LOG_WARNING("a gamepad connected but could not be opened: {}", SDL_GetError());
                continue;
            }
            m_Impl->gamepads[event.gdevice.which] = gamepad;
            Application::GamepadDeviceEvent device;
            device.device = event.gdevice.which;
            device.connected = true;
            device.kind = Detail::TranslateGamepadKind(SDL_GetGamepadType(gamepad));
            sink.Post(Application::AppEvent{device});
        } else if (event.type == SDL_EVENT_GAMEPAD_REMOVED) {
            if (auto found = m_Impl->gamepads.find(event.gdevice.which); found != m_Impl->gamepads.end()) {
                SDL_CloseGamepad(found->second);
                m_Impl->gamepads.erase(found);
            }
            Application::GamepadDeviceEvent device;
            device.device = event.gdevice.which;
            device.connected = false;
            sink.Post(Application::AppEvent{device});
        } else {
            Detail::TranslateEvent(event, m_Impl->id, sink);
        }
    }
}

PixelSize Window::DrawableSize() const {
    int width = 0;
    int height = 0;
    SDL_GetWindowSizeInPixels(m_Impl->window, &width, &height);
    return PixelSize{static_cast<std::uint32_t>(width), static_cast<std::uint32_t>(height)};
}

const char *Window::VideoDriverName() const { return SDL_GetCurrentVideoDriver(); }

void Window::SetTitle(const std::string &title) { SDL_SetWindowTitle(m_Impl->window, title.c_str()); }

void Window::StartTextInput(const TextInputArea &area) {
    SetTextInputArea(area);
    SDL_StartTextInput(m_Impl->window);
}

void Window::SetTextInputArea(const TextInputArea &area) {
    const SDL_Rect rect = ToRect(area);
    SDL_SetTextInputArea(m_Impl->window, &rect, area.caret);
}

void Window::StopTextInput() { SDL_StopTextInput(m_Impl->window); }
bool Window::IsTextInputActive() const { return SDL_TextInputActive(m_Impl->window); }

void Window::SetCursor(CursorShape shape) {
    SDL_Cursor *&cursor = m_Impl->cursors[static_cast<std::size_t>(shape)];
    if (cursor == nullptr) {
        cursor = SDL_CreateSystemCursor(ToSystemCursor(shape));
    }
    if (cursor != nullptr) {
        SDL_SetCursor(cursor);
    }
}

void Window::SetCursorVisible(bool visible) {
    if (visible) {
        SDL_ShowCursor();
    } else {
        SDL_HideCursor();
    }
}

Core::Result<void> Window::SetHitTest(HitTest hitTest) {
    m_Impl->hitTest = std::move(hitTest);
    const bool set = m_Impl->hitTest ? SDL_SetWindowHitTest(m_Impl->window, &Impl::OnHitTest, m_Impl.get())
                                     : SDL_SetWindowHitTest(m_Impl->window, nullptr, nullptr);
    if (!set) {
        return Core::Fail(std::string("the window system refused the hit test: ") + SDL_GetError());
    }
    return {};
}

void Window::Minimize() { SDL_MinimizeWindow(m_Impl->window); }

void Window::ToggleMaximized() {
    if (IsMaximized()) {
        SDL_RestoreWindow(m_Impl->window);
    } else {
        SDL_MaximizeWindow(m_Impl->window);
    }
}

bool Window::IsMaximized() const { return (SDL_GetWindowFlags(m_Impl->window) & SDL_WINDOW_MAXIMIZED) != 0; }

bool Window::SetMouseCaptured(bool captured) { return SDL_SetWindowRelativeMouseMode(m_Impl->window, captured); }

bool Window::IsMouseCaptured() const { return SDL_GetWindowRelativeMouseMode(m_Impl->window); }

bool Window::SetIcon(const IconImage &icon) {
    if (icon.width == 0 || icon.height == 0 || icon.rgba.size() < std::size_t{icon.width} * icon.height * kRgbaBytes) {
        return false;
    }
    // SDL reads the pixels while it sets the icon and keeps its own copy.
    SDL_Surface *surface =
        SDL_CreateSurfaceFrom(static_cast<int>(icon.width), static_cast<int>(icon.height), SDL_PIXELFORMAT_RGBA32,
                              const_cast<std::uint8_t *>(icon.rgba.data()), static_cast<int>(icon.width * kRgbaBytes));
    if (surface == nullptr) {
        return false;
    }
    const bool set = SDL_SetWindowIcon(m_Impl->window, surface);
    SDL_DestroySurface(surface);
    return set;
}

namespace {

// What SDL's dialog keeps until it answers: the callback and the filters' text.
struct PendingDialog {
    FileDialogCallback callback;
    std::vector<std::string> names;
    std::vector<std::string> patterns;
    std::vector<SDL_DialogFileFilter> filters;
};

void DialogAnswered(void *user, const char *const *files, int /*filter*/) {
    std::unique_ptr<PendingDialog> pending(static_cast<PendingDialog *>(user));
    FileDialogResult result;
    if (files == nullptr) {
        result.error = SDL_GetError();
    } else if (files[0] != nullptr) {
        result.path = std::string(files[0]);
    }
    pending->callback(std::move(result));
}

} // namespace

void Window::ShowFileDialog(const FileDialogSpec &spec, FileDialogCallback callback) {
    auto pending = std::make_unique<PendingDialog>();
    pending->callback = std::move(callback);
    pending->names.reserve(spec.filters.size());
    pending->patterns.reserve(spec.filters.size());
    for (const FileDialogFilter &filter : spec.filters) {
        pending->names.push_back(filter.name);
        pending->patterns.push_back(filter.patterns);
    }
    for (std::size_t i = 0; i < spec.filters.size(); ++i) {
        pending->filters.push_back({pending->names[i].c_str(), pending->patterns[i].c_str()});
    }
    const char *startIn = spec.startIn.empty() ? nullptr : spec.startIn.c_str();
    const int filterCount = static_cast<int>(pending->filters.size());
    const SDL_DialogFileFilter *filters = pending->filters.empty() ? nullptr : pending->filters.data();
    PendingDialog *user = pending.release(); // DialogAnswered takes it back
    switch (spec.kind) {
    case FileDialogKind::OpenFolder:
        SDL_ShowOpenFolderDialog(DialogAnswered, user, m_Impl->window, startIn, kPickOne);
        break;
    case FileDialogKind::SaveFile:
        SDL_ShowSaveFileDialog(DialogAnswered, user, m_Impl->window, filters, filterCount, startIn);
        break;
    case FileDialogKind::OpenFile:
        SDL_ShowOpenFileDialog(DialogAnswered, user, m_Impl->window, filters, filterCount, startIn, kPickOne);
        break;
    }
}

bool Window::RumbleGamepad(std::uint32_t device, float lowFrequency, float highFrequency, std::uint32_t milliseconds) {
    const auto found = m_Impl->gamepads.find(device);
    if (found == m_Impl->gamepads.end()) {
        return false;
    }
    return SDL_RumbleGamepad(found->second, ToRumble(lowFrequency), ToRumble(highFrequency), milliseconds);
}

std::span<const char *const> Window::RequiredVulkanInstanceExtensions() {
    Uint32 count = 0;
    const char *const *names = SDL_Vulkan_GetInstanceExtensions(&count);
    if (names == nullptr) {
        return {};
    }
    return {names, count};
}

Core::Result<VulkanSurfaceHandle> Window::CreateVulkanSurface(VulkanInstanceHandle instance) const {
    VkSurfaceKHR surface{};
    if (!SDL_Vulkan_CreateSurface(m_Impl->window, static_cast<VkInstance>(instance), nullptr, &surface)) {
        return Core::Fail(std::string("SDL could not create a Vulkan surface: ") + SDL_GetError());
    }
    return ToSurfaceHandle(surface);
}

} // namespace Runic::Window
