// WIN-1: SDL3 events become AppEvents (the private translation, fed SDL events directly).

#include "Events/EventTranslation.hpp"

#include <gtest/gtest.h>

#include <string>
#include <vector>

using namespace Runic::Application;
using Runic::Window::EventSink;
using Runic::Window::Detail::TranslateEvent;

namespace {

constexpr SDL_WindowID kOwnWindow = 7;
constexpr SDL_WindowID kOtherWindow = 8;

class CollectingSink final : public EventSink {
  public:
    std::vector<AppEvent> events;
    void Post(const AppEvent &event) override { events.push_back(event); }
};

SDL_Event KeyDown(SDL_Keycode key, SDL_Scancode scancode, SDL_Keymod mod, SDL_WindowID window = kOwnWindow) {
    SDL_Event event{};
    event.type = SDL_EVENT_KEY_DOWN;
    event.key.windowID = window;
    event.key.key = key;
    event.key.scancode = scancode;
    event.key.mod = mod;
    event.key.down = true;
    return event;
}

} // namespace

TEST(EventTranslation, AKeyCarriesItsScancodeKeycodeAndModifiers) {
    // AZERTY: the key in W's US position types z.
    CollectingSink sink;
    ASSERT_TRUE(TranslateEvent(KeyDown(SDLK_Z, SDL_SCANCODE_W, SDL_KMOD_LSHIFT | SDL_KMOD_RCTRL), kOwnWindow, sink));
    ASSERT_EQ(sink.events.size(), 1u);
    const KeyEvent *key = sink.events[0].As<KeyEvent>();
    ASSERT_NE(key, nullptr);
    EXPECT_EQ(key->scancode, static_cast<std::uint32_t>(SDL_SCANCODE_W));
    EXPECT_EQ(key->key, static_cast<std::uint32_t>(SDLK_Z));
    EXPECT_EQ(key->modifiers, kModifierShift | kModifierControl);
    EXPECT_TRUE(key->pressed);
    EXPECT_FALSE(key->repeat);
}

TEST(EventTranslation, AnotherWindowsEventsAreIgnored) {
    CollectingSink sink;
    EXPECT_FALSE(TranslateEvent(KeyDown(SDLK_A, SDL_SCANCODE_A, SDL_KMOD_NONE, kOtherWindow), kOwnWindow, sink));
    SDL_Event resize{};
    resize.type = SDL_EVENT_WINDOW_PIXEL_SIZE_CHANGED;
    resize.window.windowID = kOtherWindow;
    EXPECT_FALSE(TranslateEvent(resize, kOwnWindow, sink));
    EXPECT_TRUE(sink.events.empty());
}

TEST(EventTranslation, CompositionAndCommittedTextArriveAsSeparateEvents) {
    // Typing 你好 through a pinyin input method: the composition changes, then the choice is committed.
    CollectingSink sink;
    SDL_Event editing{};
    editing.type = SDL_EVENT_TEXT_EDITING;
    editing.edit.windowID = kOwnWindow;
    editing.edit.text = "ni hao";
    editing.edit.start = 6;
    editing.edit.length = 0;
    SDL_Event committed{};
    committed.type = SDL_EVENT_TEXT_INPUT;
    committed.text.windowID = kOwnWindow;
    committed.text.text = "\xE4\xBD\xA0\xE5\xA5\xBD";
    SDL_Event ended{};
    ended.type = SDL_EVENT_TEXT_EDITING;
    ended.edit.windowID = kOwnWindow;
    ended.edit.text = "";
    ASSERT_TRUE(TranslateEvent(editing, kOwnWindow, sink));
    ASSERT_TRUE(TranslateEvent(committed, kOwnWindow, sink));
    ASSERT_TRUE(TranslateEvent(ended, kOwnWindow, sink));

    ASSERT_EQ(sink.events.size(), 3u);
    const TextEditingEvent *composing = sink.events[0].As<TextEditingEvent>();
    ASSERT_NE(composing, nullptr);
    EXPECT_EQ(composing->text.View(), "ni hao");
    EXPECT_EQ(composing->cursor, 6);
    const TextInputEvent *text = sink.events[1].As<TextInputEvent>();
    ASSERT_NE(text, nullptr);
    EXPECT_EQ(text->text.View(), "\xE4\xBD\xA0\xE5\xA5\xBD");
    const TextEditingEvent *finished = sink.events[2].As<TextEditingEvent>();
    ASSERT_NE(finished, nullptr);
    EXPECT_TRUE(finished->text.View().empty());
}

TEST(EventTranslation, LongCommittedTextIsSplitBetweenCharacters) {
    std::string text;
    for (int i = 0; i < 40; ++i) {
        text += "\xE5\xA5\xBD"; // 好, 3 bytes
    }
    SDL_Event committed{};
    committed.type = SDL_EVENT_TEXT_INPUT;
    committed.text.windowID = kOwnWindow;
    committed.text.text = text.c_str();
    CollectingSink sink;
    ASSERT_TRUE(TranslateEvent(committed, kOwnWindow, sink));
    std::string joined;
    for (const AppEvent &event : sink.events) {
        const TextInputEvent *piece = event.As<TextInputEvent>();
        ASSERT_NE(piece, nullptr);
        EXPECT_EQ(piece->text.size % 3, 0u);
        joined += piece->text.View();
    }
    EXPECT_EQ(sink.events.size(), 2u);
    EXPECT_EQ(joined, text);
}

TEST(EventTranslation, TheWindowsResizeFocusAndCloseBecomeAppEvents) {
    CollectingSink sink;
    SDL_Event resize{};
    resize.type = SDL_EVENT_WINDOW_PIXEL_SIZE_CHANGED;
    resize.window.windowID = kOwnWindow;
    resize.window.data1 = 1920;
    resize.window.data2 = 1080;
    SDL_Event focus{};
    focus.type = SDL_EVENT_WINDOW_FOCUS_LOST;
    focus.window.windowID = kOwnWindow;
    SDL_Event close{};
    close.type = SDL_EVENT_WINDOW_CLOSE_REQUESTED;
    close.window.windowID = kOwnWindow;
    for (const SDL_Event &event : {resize, focus, close}) {
        ASSERT_TRUE(TranslateEvent(event, kOwnWindow, sink));
    }
    ASSERT_EQ(sink.events.size(), 3u);
    const WindowResizeEvent *size = sink.events[0].As<WindowResizeEvent>();
    ASSERT_NE(size, nullptr);
    EXPECT_EQ(size->width, 1920u);
    EXPECT_EQ(size->height, 1080u);
    ASSERT_NE(sink.events[1].As<WindowFocusEvent>(), nullptr);
    EXPECT_FALSE(sink.events[1].As<WindowFocusEvent>()->focused);
    EXPECT_TRUE(sink.events[2].Is<QuitRequestEvent>());
}

TEST(EventTranslation, MouseAndGamepadInput) {
    CollectingSink sink;
    SDL_Event button{};
    button.type = SDL_EVENT_MOUSE_BUTTON_DOWN;
    button.button.windowID = kOwnWindow;
    button.button.button = SDL_BUTTON_RIGHT;
    button.button.down = true;
    button.button.x = 10.0f;
    button.button.y = 20.0f;
    SDL_Event wheel{};
    wheel.type = SDL_EVENT_MOUSE_WHEEL;
    wheel.wheel.windowID = kOwnWindow;
    wheel.wheel.y = 1.0f;
    wheel.wheel.direction = SDL_MOUSEWHEEL_FLIPPED;
    SDL_Event pad{};
    pad.type = SDL_EVENT_GAMEPAD_BUTTON_DOWN;
    pad.gbutton.which = 3;
    pad.gbutton.button = SDL_GAMEPAD_BUTTON_SOUTH;
    pad.gbutton.down = true;
    SDL_Event axis{};
    axis.type = SDL_EVENT_GAMEPAD_AXIS_MOTION;
    axis.gaxis.which = 3;
    axis.gaxis.axis = SDL_GAMEPAD_AXIS_LEFTX;
    axis.gaxis.value = -32768;
    for (const SDL_Event &event : {button, wheel, pad, axis}) {
        ASSERT_TRUE(TranslateEvent(event, kOwnWindow, sink));
    }
    ASSERT_EQ(sink.events.size(), 4u);
    EXPECT_EQ(sink.events[0].As<MouseButtonEvent>()->button, MouseButton::Right);
    EXPECT_FLOAT_EQ(sink.events[1].As<MouseWheelEvent>()->deltaY, -1.0f);
    EXPECT_EQ(sink.events[2].As<GamepadButtonEvent>()->device, 3u);
    EXPECT_TRUE(sink.events[2].As<GamepadButtonEvent>()->pressed);
    EXPECT_FLOAT_EQ(sink.events[3].As<GamepadAxisEvent>()->value, -1.0f);
}

TEST(EventTranslation, GamepadTypesBecomeKinds) {
    using Runic::Window::Detail::TranslateGamepadKind;
    EXPECT_EQ(TranslateGamepadKind(SDL_GAMEPAD_TYPE_PS5), GamepadKind::PlayStation);
    EXPECT_EQ(TranslateGamepadKind(SDL_GAMEPAD_TYPE_XBOXONE), GamepadKind::Xbox);
    EXPECT_EQ(TranslateGamepadKind(SDL_GAMEPAD_TYPE_NINTENDO_SWITCH_PRO), GamepadKind::NintendoSwitch);
    EXPECT_EQ(TranslateGamepadKind(SDL_GAMEPAD_TYPE_UNKNOWN), GamepadKind::Unknown);
}
