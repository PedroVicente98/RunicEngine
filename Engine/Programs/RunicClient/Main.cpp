// RunicClient: the Engine's own game-agnostic client (RunicDocs › Repositories, build targets and
// processes › Processes). Engine slices show their client results here; it is never shipped.
//
// Slice 0 (Build without Godot): the client stands on the Engine's entry point with an empty layer
// stack and a frame loop paced like a display; it opens no window. WIN-1 (slice 1) puts the window
// layer at the bottom of its stack, and the renderer slices draw into it.
//
//   RunicClient --quit-after 60
//       runs 60 frames and exits with code 0 (the CTest programs.runic_client)

#include "Application.hpp"
#include "EntryPoint.hpp"
#include "Log.hpp"

#include <cstdint>
#include <memory>
#include <utility>

namespace {

using Runic::Application::Application;
using Runic::Application::ApplicationSpec;
using Runic::Application::CommandLine;
using Runic::Application::LoopPolicy;

constexpr const char *kProgramName = "RunicClient";
// Until a window paces the loop with its swap chain, frames run at a display's usual rate.
constexpr std::uint32_t kFramesPerSecond = 60;

} // namespace

std::unique_ptr<Application> Runic::Application::CreateApplication(const CommandLine &command) {
    ApplicationSpec spec{kProgramName, LoopPolicy::Fixed(kFramesPerSecond),
                         command.QuitAfterFrames().value_or(ApplicationSpec::kRunUntilStopped)};
    auto application = std::make_unique<Application>(std::move(spec));
    RUNIC_LOG_INFO("RUNIC: {} started (no window until slice 1)", kProgramName);
    return application;
}

RUNIC_ENTRY_POINT()
