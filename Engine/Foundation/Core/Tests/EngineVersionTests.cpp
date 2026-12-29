// Public/EngineVersion.hpp: the build writes the engine's version and its commit (REN-6, decision D81).

#include "EngineVersion.hpp"

#include <gtest/gtest.h>

#include <algorithm>
#include <cctype>
#include <string>

namespace Runic::Core {
namespace {

TEST(EngineVersion, TheNumberIsTheProjectVersion) {
    const std::string number(EngineVersionNumber());
    ASSERT_FALSE(number.empty());
    // Major.minor.patch, digits and two dots.
    EXPECT_EQ(std::count(number.begin(), number.end(), '.'), 2);
    EXPECT_TRUE(std::all_of(number.begin(), number.end(),
                            [](char c) { return c == '.' || std::isdigit(static_cast<unsigned char>(c)) != 0; }));
}

TEST(EngineVersion, TheHashIsACommitOrNothing) {
    const std::string hash(EngineVersionHash());
    if (hash.empty()) {
        GTEST_SKIP() << "built outside a git checkout";
    }
    EXPECT_EQ(hash.size(), 40u);
    EXPECT_TRUE(std::all_of(hash.begin(), hash.end(),
                            [](char c) { return std::isxdigit(static_cast<unsigned char>(c)) != 0; }));
}

} // namespace
} // namespace Runic::Core
