// DEV-4's Done when, second half: a shipping build compiles the macros to nothing. This file compiles the header as
// a shipping build does, whatever this build is, and checks that a zone records nothing; the shipping preset also
// builds every test with RUNIC_DEVELOPMENT_BUILD 0.

#undef RUNIC_DEVELOPMENT_BUILD
#define RUNIC_DEVELOPMENT_BUILD 0

#include "CpuTimeline.hpp"

#include <gtest/gtest.h>

using namespace Runic::Core;

namespace {

int g_Evaluated = 0;
[[maybe_unused]] const char *NameThatCounts() { // the macro drops it: never called
    ++g_Evaluated;
    return "Test.Shipping";
}

} // namespace

TEST(CpuTimelineShipping, TheMacroCompilesToNothing) {
    CpuTimeline timeline;
    const CpuTimeline::ThreadScope main(timeline, "main");
    {
        RUNIC_ZONE(NameThatCounts()); // not even its argument is evaluated
        RUNIC_ZONE("Test.Second");    // two in one scope: no names to collide
    }
    timeline.EndFrame();
    EXPECT_EQ(g_Evaluated, 0);
    ASSERT_EQ(timeline.LatestFrame().threads.size(), 1u);
    EXPECT_TRUE(timeline.LatestFrame().threads[0].zones.empty());
}
