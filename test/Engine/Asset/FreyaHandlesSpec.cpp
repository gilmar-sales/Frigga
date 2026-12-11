#include <Frigga/Asset/FreyaHandles.hpp>

#include <gtest/gtest.h>

#include <optional>

// Freya 0.67 handles carry a generation. A catalog id must resolve to the exact handle it was
// interned from, and must never resolve to a different generation of the same slot.

TEST(FreyaHandles, InternedMeshIdResolvesToSameHandle)
{
    const fra::MeshHandle handle{3, 2};
    const auto id = fg::FromHandle(handle);
    ASSERT_NE(id, 0u);
    EXPECT_EQ(fg::AsMeshHandle(id), handle);
}

TEST(FreyaHandles, SameHandleReusesItsId)
{
    const fra::TextureHandle handle{7, 1};
    EXPECT_EQ(fg::FromHandle(handle), fg::FromHandle(handle));
}

TEST(FreyaHandles, StaleGenerationGetsADifferentId)
{
    const fra::MaterialHandle first{5, 1};
    const fra::MaterialHandle reused{5, 2};
    const auto firstId = fg::FromHandle(first);
    const auto reusedId = fg::FromHandle(reused);
    EXPECT_NE(firstId, reusedId);
    EXPECT_EQ(fg::AsMaterialHandle(firstId), first);
    EXPECT_NE(fg::AsMaterialHandle(firstId), reused);
}

TEST(FreyaHandles, NullHandleIsIdZero)
{
    EXPECT_EQ(fg::FromHandle(fra::MeshHandle{}), 0u);
    EXPECT_FALSE(fg::AsMeshHandle(0u).IsValid());
}

TEST(FreyaHandles, UnknownIdResolvesToNull)
{
    EXPECT_FALSE(fg::AsTextureHandle(0xFFFFFFFFu).IsValid());
}

TEST(FreyaHandles, TextureSlotRoundTripsAndTreatsUnknownAsEmpty)
{
    const fra::TextureHandle handle{11, 4};
    const auto slot = fg::FromTextureSlot(handle);
    ASSERT_TRUE(slot.has_value());
    EXPECT_EQ(fg::AsTextureSlot(slot), handle);
    EXPECT_FALSE(fg::AsTextureSlot(std::nullopt).has_value());
    EXPECT_FALSE(fg::AsTextureSlot(0xFFFFFFFFu).has_value());
}
