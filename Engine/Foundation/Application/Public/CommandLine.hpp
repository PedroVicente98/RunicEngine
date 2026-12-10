#pragma once

#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace Runic::Application {

// The frame limit flag: the Engine's loop stops after that many frames.
inline constexpr std::string_view kQuitAfterFlag = "--quit-after";

// The process's command line as UTF-8 on every platform: argv[0] first and every argument
// unchanged, so a layer may read flags the host does not know.
class CommandLine {
  public:
    CommandLine() = default;
    explicit CommandLine(std::vector<std::string> arguments);
    // From main()'s arguments; on Windows from the wide command line, since argv is in the ANSI
    // code page there.
    static CommandLine FromMain(int argc, char **argv);

    const std::vector<std::string> &Arguments() const noexcept;
    // Whether a flag such as "--headless" appears after argv[0].
    bool Has(std::string_view flag) const noexcept;
    // The value of "--flag value" or "--flag=value"; empty when the flag is absent or has no value.
    std::optional<std::string_view> ValueOf(std::string_view flag) const noexcept;
    // kQuitAfterFlag's N; empty when the flag is absent or not followed by a number.
    std::optional<std::uint64_t> QuitAfterFrames() const noexcept;

  private:
    std::vector<std::string> m_Arguments;
};

} // namespace Runic::Application
