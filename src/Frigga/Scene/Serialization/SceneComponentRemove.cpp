#include <Frigga/Scene/SceneSerializer.hpp>
#include "SceneSerializerIncludes.hpp"
#include "SceneSerializerInternal.hpp"
#include "ComponentCodec.hpp"

namespace FRIGGA_NAMESPACE
{
    using namespace SceneSerializationDetail;

    bool SceneSerializer::RemoveComponent(Scene &scene, fr::Entity entity, std::string_view kind)
    {
        const auto registry = scene.mEcsRegistry;

        // Codec-backed kinds first; the user kind prefix never matches a codec key.
        if(RemoveCodecKind(CodecComponents {}, kind, *registry, entity))
        {
            scene.FlushEcs();
            return true;
        }

        std::string_view userTypeId {};
        if(TryParseUserKind(kind, userTypeId))
        {
            if(!scene.mUserComponents)
            {
                return false;
            }
            const auto ops = scene.mUserComponents->Find(userTypeId);
            if(!ops)
            {
                return false;
            }
            if(ops->has && ops->has(*registry, entity) && ops->remove)
            {
                ops->remove(*registry, entity);
            }
            scene.FlushEcs();
            return true;
        }

        const auto removeIfPresent = [&]<typename Component>() {
            if(registry->HasComponent<Component>(entity))
            {
                registry->RemoveComponent<Component>(entity);
            }
            scene.FlushEcs();
            return true;
        };

        if(kind == "mesh")
        {
            return removeIfPresent.operator()<MeshComponent>();
        }
        if(kind == "material")
        {
            return removeIfPresent.operator()<MaterialComponent>();
        }
        if(kind == "rigidBody")
        {
            return removeIfPresent.operator()<RigidBodyComponent>();
        }
        if(kind == "animator")
        {
            return removeIfPresent.operator()<AnimatorComponent>();
        }
        if(kind == "billboard")
        {
            return removeIfPresent.operator()<BillboardComponent>();
        }
        if(kind == "particles")
        {
            return removeIfPresent.operator()<ParticleEmitterComponent>();
        }
        if(kind == "billboardText")
        {
            return removeIfPresent.operator()<BillboardTextComponent>();
        }
        return false;
    }

} // namespace FRIGGA_NAMESPACE
