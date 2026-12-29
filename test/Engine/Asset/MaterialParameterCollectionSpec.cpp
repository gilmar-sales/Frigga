#include "TempDir.hpp"
#include <Frigga/Asset/MaterialParameterCollection.hpp>

#include <gtest/gtest.h>

TEST(MaterialParameterCollectionSpec, RoundTripsAndKeepsSlots)
{
    const auto root = frigga_test::UniqueTempPath("globals");
    const auto file = fg::MaterialParameterCollection::File(root);
    fg::MaterialParameterCollection globals;
    globals.Add(false);
    globals.Add(true);
    globals.Remove(0);
    globals.parameters[0].name  = "Sky \"tint\"";
    globals.parameters[0].value = {0.1f, 0.2f, 0.3f};
    std::string error;
    ASSERT_TRUE(globals.Save(file, error)) << error;

    fg::MaterialParameterCollection loaded;
    ASSERT_TRUE(loaded.Load(file, error)) << error;
    ASSERT_EQ(loaded.parameters.size(), 1u);
    EXPECT_EQ(loaded.parameters[0].name, globals.parameters[0].name);
    EXPECT_EQ(loaded.parameters[0].slot, 1);
    EXPECT_EQ(loaded.parameters[0].value, globals.parameters[0].value);
    EXPECT_EQ(loaded.Add(false), 1);
    EXPECT_EQ(loaded.parameters[1].slot, 0);

    loaded.parameters[1].name = loaded.parameters[0].name;
    EXPECT_FALSE(loaded.Save(file, error));
    std::filesystem::remove_all(root);
}
