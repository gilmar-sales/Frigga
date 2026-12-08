#include <Editor/Project/DecimalParse.hpp>

#include <gtest/gtest.h>

#include <climits>
#include <string>

TEST(DecimalParse, ParsesPlainAndNegativeIntegers)
{
    int value = 0;
    EXPECT_TRUE(fg::parse::ParseDecimalInt("42", value));
    EXPECT_EQ(value, 42);
    EXPECT_TRUE(fg::parse::ParseDecimalInt("-7", value));
    EXPECT_EQ(value, -7);
}

TEST(DecimalParse, SkipsLeadingBlanksLikeStoi)
{
    int value = 0;
    EXPECT_TRUE(fg::parse::ParseDecimalInt("  \t12", value));
    EXPECT_EQ(value, 12);
}

TEST(DecimalParse, RejectsMalformedInputAndLeavesOutputUntouched)
{
    int value = 99;
    EXPECT_FALSE(fg::parse::ParseDecimalInt("", value));
    EXPECT_FALSE(fg::parse::ParseDecimalInt("-", value));
    EXPECT_FALSE(fg::parse::ParseDecimalInt("12abc", value));
    EXPECT_FALSE(fg::parse::ParseDecimalInt("abc", value));
    EXPECT_EQ(value, 99);
}

TEST(DecimalParse, RejectsOutOfRangeValues)
{
    int value = 0;
    EXPECT_FALSE(fg::parse::ParseDecimalInt("99999999999999999999", value));
    EXPECT_TRUE(fg::parse::ParseDecimalInt(std::to_string(INT_MAX), value));
    EXPECT_EQ(value, INT_MAX);
}
