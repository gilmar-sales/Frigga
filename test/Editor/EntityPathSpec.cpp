#include "EmptyApp.hpp"

#include <Editor/Selection/EntityPath.hpp>

#include <gtest/gtest.h>

class EntityPathSpec: public ::testing::Test
{
  protected:
    void SetUp() override
    {
        mApp      = skr::ApplicationBuilder()
                        .WithExtension<fr::FreyrExtension>([](fr::FreyrExtension &freyr) {
                       freyr.WithComponent<fg::NameComponent>();
                   })
                        .Build<EmptyApp>();
        mRegistry = mApp->GetRootServiceProvider()->GetService<fr::Registry>();
    }

    void TearDown() override
    {
        mRegistry.reset();
        mApp.reset();
    }

    fr::Entity Spawn(const char *name, fr::Entity parent = fr::NullEntity)
    {
        const auto entity = mRegistry->CreateEntity(fg::NameComponent{.name = name});
        mRegistry->ExecuteTasks();
        if(parent != fr::NullEntity)
        {
            EXPECT_TRUE(mRegistry->SetParent(entity, parent));
        }
        return entity;
    }

    skr::Arc<EmptyApp> mApp;
    skr::Arc<fr::Registry> mRegistry;
};

TEST_F(EntityPathSpec, TellsChildrenWithTheSameNameApartByTheirParents)
{
    const auto left  = Spawn("Left");
    const auto right = Spawn("Right");
    Spawn("Body", left);
    const auto body = Spawn("Body", right);

    const auto path = PathOf(*mRegistry, body);
    EXPECT_EQ(path, (EntityPath{"Body", "Right"}));
    EXPECT_EQ(FindByPath(*mRegistry, path), body);
}

TEST_F(EntityPathSpec, FindsNothingWhenMissingOrAmbiguous)
{
    Spawn("Fox");
    Spawn("Fox");
    EXPECT_EQ(FindByPath(*mRegistry, {"Fox"}), fr::NullEntity);
    EXPECT_EQ(FindByPath(*mRegistry, {"Cat"}), fr::NullEntity);
    EXPECT_EQ(FindByPath(*mRegistry, {}), fr::NullEntity);
}
