// SCENE-1: a component's value as text, written canonically and read back exactly.

#include "SceneValue.hpp"

#include <gtest/gtest.h>

#include <cstdint>
#include <limits>

using namespace Runic::Scene;

TEST(SceneValue, WritesAndReadsTheFlecsValueSyntax) {
    SceneValue value = SceneValue::Object();
    value.Add("position",
              SceneValue::List({SceneValue::Number(1204.5), SceneValue::Integer(12), SceneValue::Number(-380.25)}));
    value.Add("name", SceneValue::Text("gate \"north\"\\3"));
    value.Add("open", SceneValue::Bool(true));
    value.Add("inner", SceneValue::Object().Add("empty", SceneValue::List()));
    const std::string text = WriteValue(value);
    EXPECT_EQ(text, "{position: [1204.5, 12, -380.25], name: \"gate \\\"north\\\"\\\\3\", open: true, "
                    "inner: {empty: []}}");

    auto read = ParseValue(text);
    ASSERT_TRUE(read) << read.GetError().message;
    EXPECT_EQ(WriteValue(read.Value()), text);
    EXPECT_EQ(read.Value().TextField("name").Value(), "gate \"north\"\\3");
    EXPECT_EQ(read.Value().Field("position")->Items()[1].AsNumber().Value(), 12.0);
    EXPECT_TRUE(read.Value().Field("open")->AsBool().Value());
}

TEST(SceneValue, NumbersKeepTheirExactValue) {
    const float tenth = 0.1f;
    EXPECT_EQ(WriteValue(SceneValue::Float(tenth)), "0.1");
    EXPECT_EQ(static_cast<float>(ParseValue("0.1").Value().AsNumber().Value()), tenth);

    const double third = 1.0 / 3.0;
    const auto readThird = ParseValue(WriteValue(SceneValue::Number(third)));
    EXPECT_EQ(readThird.Value().AsNumber().Value(), third);

    const std::int64_t big = std::numeric_limits<std::int64_t>::max();
    EXPECT_EQ(ParseValue(WriteValue(SceneValue::Integer(big))).Value().AsInteger().Value(), big);
    EXPECT_EQ(WriteValue(SceneValue::Number(-2.0)), "-2");
    EXPECT_EQ(WriteValue(SceneValue::Number(1e-9)), "1e-09");
}

TEST(SceneValue, SaysWhyTextIsNoValueAndWhyAFieldIsWrong) {
    EXPECT_NE(ParseValue("{x: }").GetError().message.find("at 4"), std::string::npos);
    EXPECT_FALSE(ParseValue("{x 1}"));
    EXPECT_FALSE(ParseValue("[1, 2"));
    EXPECT_FALSE(ParseValue("\"open"));
    EXPECT_FALSE(ParseValue("{x: 1} trailing"));

    const SceneValue value = ParseValue("{x: \"a\"}").Value();
    EXPECT_EQ(value.NumberField("x").GetError().message, "x: is text, not a number");
    EXPECT_EQ(value.NumberField("y").GetError().message, "y: missing");
    EXPECT_FALSE(value.Field("x")->AsBool());
}
