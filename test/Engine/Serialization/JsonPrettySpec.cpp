#include <Frigga/Serialization/JsonPretty.hpp>

#include <gtest/gtest.h>

TEST(JsonPretty, FormatsNestedObjectsWithTwoSpaceIndent)
{
    const std::string pretty =
        fg::PrettifyJson(R"({"version":8,"entities":[{"name":"Ground"}]})");
    EXPECT_EQ(pretty,
              "{\n"
              "  \"version\": 8,\n"
              "  \"entities\": [\n"
              "    {\n"
              "      \"name\": \"Ground\"\n"
              "    }\n"
              "  ]\n"
              "}");
}

TEST(JsonPretty, CollapsesEmptyObjectsAndArrays)
{
    EXPECT_EQ(fg::PrettifyJson(R"({"a":{},"b":[]})"),
              "{\n  \"a\": {},\n  \"b\": []\n}");
}

TEST(JsonPretty, PreservesBracesInsideStrings)
{
    const std::string pretty = fg::PrettifyJson(R"({"text":"a{b},c:d\"e"})");
    EXPECT_EQ(pretty, "{\n  \"text\": \"a{b},c:d\\\"e\"\n}");
}

TEST(JsonPretty, ReturnsInvalidJsonUnchanged)
{
    constexpr std::string_view broken = R"({"a":1)";
    EXPECT_EQ(fg::PrettifyJson(broken), broken);
}

TEST(JsonPretty, IsIdempotent)
{
    const std::string once =
        fg::PrettifyJson(R"({"a":[1,2,{"b":true}]})");
    EXPECT_EQ(fg::PrettifyJson(once), once);
}

TEST(JsonPretty, WritesScalarArrayOnOneLine)
{
    EXPECT_EQ(fg::PrettifyJson(R"({"position":[1.0,2.0,3.0],"tags":["a",true,null]})"),
              "{\n"
              "  \"position\": [1.0, 2.0, 3.0],\n"
              "  \"tags\": [\"a\", true, null]\n"
              "}");
}

TEST(JsonPretty, ScalarArrayIgnoresBracketsAndCommasInStrings)
{
    EXPECT_EQ(fg::PrettifyJson(R"({"v":["a]b","{c}","d,e","f\"]g"]})"),
              "{\n  \"v\": [\"a]b\", \"{c}\", \"d,e\", \"f\\\"]g\"]\n}");
    // A '[' inside a string must not open an array for the lookahead.
    EXPECT_EQ(fg::PrettifyJson(R"({"s":"[x]","n":[1]})"),
              "{\n  \"s\": \"[x]\",\n  \"n\": [1]\n}");
}

TEST(JsonPretty, ArrayOfObjectsStaysMultiLine)
{
    EXPECT_EQ(fg::PrettifyJson(R"({"items":[{"a":1},{"b":2}]})"),
              "{\n"
              "  \"items\": [\n"
              "    {\n"
              "      \"a\": 1\n"
              "    },\n"
              "    {\n"
              "      \"b\": 2\n"
              "    }\n"
              "  ]\n"
              "}");
}

TEST(JsonPretty, MixedArrayWithObjectStaysMultiLine)
{
    EXPECT_EQ(fg::PrettifyJson(R"({"m":[1,{"a":2}]})"),
              "{\n"
              "  \"m\": [\n"
              "    1,\n"
              "    {\n"
              "      \"a\": 2\n"
              "    }\n"
              "  ]\n"
              "}");
}

TEST(JsonPretty, NestedArraysStayMultiLineAroundInlineLeaves)
{
    EXPECT_EQ(fg::PrettifyJson(R"({"grid":[[1,2],[3,4]]})"),
              "{\n"
              "  \"grid\": [\n"
              "    [1, 2],\n"
              "    [3, 4]\n"
              "  ]\n"
              "}");
}

TEST(JsonPretty, EmptyArrayStaysCollapsed)
{
    EXPECT_EQ(fg::PrettifyJson(R"({"a":[],"b":[[]]})"),
              "{\n  \"a\": [],\n  \"b\": [\n    []\n  ]\n}");
}

TEST(JsonPretty, ScalarArrayAfterObjectMemberIsInlineAndDepthIsRestored)
{
    EXPECT_EQ(fg::PrettifyJson(R"({"a":[1,2],"b":{"c":[3]},"d":[4]})"),
              "{\n"
              "  \"a\": [1, 2],\n"
              "  \"b\": {\n"
              "    \"c\": [3]\n"
              "  },\n"
              "  \"d\": [4]\n"
              "}");
}

TEST(JsonPretty, InvalidUnterminatedArrayIsReturnedUnchanged)
{
    constexpr std::string_view broken = R"({"a":[1,2)";
    EXPECT_EQ(fg::PrettifyJson(broken), broken);
}
