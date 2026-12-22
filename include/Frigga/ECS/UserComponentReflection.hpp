#pragma once

#include "Frigga/ECS/Components/EntityRef.hpp"
#include "Frigga/ECS/Components/UserDataComponent.hpp"
#include "Frigga/ECS/UserComponentRegistry.hpp"
#include "Frigga/Module/FriComponentInspector.hpp"

#include <Freyr/Freyr.hpp>

#include <Freya/Math/Math.hpp>

#include <concepts>
#include <cstdint>
#include <meta>
#include <string>
#include <string_view>
#include <type_traits>
#include <vector>

namespace FRIGGA_NAMESPACE
{
    namespace user_comp_detail
    {
        template <typename T>
        concept IsBool = std::same_as<std::remove_cvref_t<T>, bool>;

        template <typename T>
        concept IsInteger = std::integral<std::remove_cvref_t<T>> && !IsBool<T>;

        template <typename T>
        concept IsFloat = std::floating_point<std::remove_cvref_t<T>>;

        template <typename T>
        concept IsString = std::same_as<std::remove_cvref_t<T>, std::string>;

        template <typename T>
        concept IsVec2 = std::same_as<std::remove_cvref_t<T>, fra::Vec2>;

        template <typename T>
        concept IsVec3 = std::same_as<std::remove_cvref_t<T>, fra::Vec3>;

        template <typename T>
        concept IsVec4 = std::same_as<std::remove_cvref_t<T>, fra::Vec4>;

        template <typename T>
        concept IsEntityRef = std::same_as<std::remove_cvref_t<T>, EntityRef>;

        template <typename T>
        concept IsSupportedField =
            IsBool<T> || IsInteger<T> || IsFloat<T> || IsString<T> || IsVec2<T> || IsVec3<T> ||
            IsVec4<T> || IsEntityRef<T>;

        template <typename T>
            requires IsSupportedField<T>
        PropertyKind KindOf()
        {
            using U = std::remove_cvref_t<T>;
            if constexpr(IsBool<U>)
            {
                return PropertyKind::Bool;
            }
            else if constexpr(IsEntityRef<U>)
            {
                return PropertyKind::Entity;
            }
            else if constexpr(IsInteger<U>)
            {
                return PropertyKind::Int64;
            }
            else if constexpr(IsFloat<U>)
            {
                return PropertyKind::Float;
            }
            else if constexpr(IsString<U>)
            {
                return PropertyKind::String;
            }
            else if constexpr(IsVec2<U>)
            {
                return PropertyKind::Vec2;
            }
            else if constexpr(IsVec3<U>)
            {
                return PropertyKind::Vec3;
            }
            else
            {
                return PropertyKind::Vec4;
            }
        }

        template <typename T>
            requires IsSupportedField<T>
        PropertyValue ToValue(const T &field)
        {
            using U = std::remove_cvref_t<T>;
            PropertyValue value {};
            value.kind = KindOf<U>();
            if constexpr(IsBool<U>)
            {
                value.boolValue = field;
            }
            else if constexpr(IsEntityRef<U>)
            {
                value.intValue =
                    field.id == fr::NullEntity ? -1 : static_cast<std::int64_t>(field.id);
            }
            else if constexpr(IsInteger<U>)
            {
                value.intValue = static_cast<std::int64_t>(field);
            }
            else if constexpr(IsFloat<U>)
            {
                value.floatValue = static_cast<float>(field);
            }
            else if constexpr(IsString<U>)
            {
                value.stringValue = field;
            }
            else if constexpr(IsVec2<U>)
            {
                value.vec2Value = field;
            }
            else if constexpr(IsVec3<U>)
            {
                value.vec3Value = field;
            }
            else if constexpr(IsVec4<U>)
            {
                value.vec4Value = field;
            }
            return value;
        }

        template <typename T>
            requires IsSupportedField<T>
        void FromValue(T &field, const PropertyValue &value)
        {
            using U = std::remove_cvref_t<T>;
            if constexpr(IsBool<U>)
            {
                if(value.kind == PropertyKind::Bool)
                {
                    field = value.boolValue;
                }
            }
            else if constexpr(IsEntityRef<U>)
            {
                if(value.kind == PropertyKind::Entity)
                {
                    field.id = value.intValue < 0 ? fr::NullEntity
                                                  : static_cast<fr::Entity>(value.intValue);
                }
            }
            else if constexpr(IsInteger<U>)
            {
                if(value.kind == PropertyKind::Int64)
                {
                    field = static_cast<U>(value.intValue);
                }
                else if(value.kind == PropertyKind::Float)
                {
                    field = static_cast<U>(value.floatValue);
                }
            }
            else if constexpr(IsFloat<U>)
            {
                if(value.kind == PropertyKind::Float)
                {
                    field = static_cast<U>(value.floatValue);
                }
                else if(value.kind == PropertyKind::Int64)
                {
                    field = static_cast<U>(value.intValue);
                }
            }
            else if constexpr(IsString<U>)
            {
                if(value.kind == PropertyKind::String)
                {
                    field = value.stringValue;
                }
            }
            else if constexpr(IsVec2<U>)
            {
                if(value.kind == PropertyKind::Vec2)
                {
                    field = value.vec2Value;
                }
            }
            else if constexpr(IsVec3<U>)
            {
                if(value.kind == PropertyKind::Vec3)
                {
                    field = value.vec3Value;
                }
            }
            else if constexpr(IsVec4<U>)
            {
                if(value.kind == PropertyKind::Vec4)
                {
                    field = value.vec4Value;
                }
            }
        }

        template <typename T, typename Fn>
        constexpr void ForEachMember(T &obj, Fn &&fn)
        {
            template for(constexpr auto member : std::define_static_array(
                             std::meta::nonstatic_data_members_of(
                                 ^^T, std::meta::access_context::current())))
            {
                fn(std::meta::identifier_of(member), obj.[:member:]);
            }
        }
    } // namespace user_comp_detail

    template <typename T>
        requires fr::IsComponent<T>
    UserComponentInstance ToUserComponentInstance(const T &object, std::string_view typeId)
    {
        UserComponentInstance instance;
        instance.typeId = std::string(typeId);
        T mutableCopy   = object;
        user_comp_detail::ForEachMember(mutableCopy, [&](std::string_view name, auto &field) {
            using FieldT = std::remove_cvref_t<decltype(field)>;
            if constexpr(user_comp_detail::IsSupportedField<FieldT>)
            {
                instance.properties.push_back(
                    NamedProperty {.name  = std::string(name),
                                   .value = user_comp_detail::ToValue(field)});
            }
        });
        return instance;
    }

    template <typename T>
        requires fr::IsComponent<T>
    bool FromUserComponentInstance(const UserComponentInstance &instance, T &out)
    {
        bool any = false;
        user_comp_detail::ForEachMember(out, [&](std::string_view name, auto &field) {
            using FieldT = std::remove_cvref_t<decltype(field)>;
            if constexpr(user_comp_detail::IsSupportedField<FieldT>)
            {
                if(const auto *property = FindProperty(instance, name))
                {
                    user_comp_detail::FromValue(field, property->value);
                    any = true;
                }
            }
        });
        return any;
    }

    /// Host-shared types (physics camera/controller) stay in Freyr when the plugin unloads.
    enum class UserComponentDetachPolicy : std::uint8_t
    {
        Unregister = 0,
        Keep,
    };

    /**
     * Registers T as a Freyr component and publishes type-erased Editor ops.
     * Must be called from the plugin TU (so ops lambdas stay valid until detach).
     * @param draw optional inspector; nullptr keeps the generic reflection fallback.
     */
    template <typename T>
        requires fr::IsComponent<T>
    void FriRegisterUserComponent(fr::Registry &registry, UserComponentRegistry &catalog,
                                  std::string_view typeId, std::string_view displayName = {},
                                  UserComponentDetachPolicy detach =
                                      UserComponentDetachPolicy::Unregister,
                                  FriDrawComponent<T> draw = nullptr,
                                  std::string_view moduleId = {},
                                  std::string_view moduleName = {},
                                  FriDrawGizmos<T> gizmos = nullptr)
    {
        registry.RegisterComponent<T>();

        RuntimeComponentOps ops;
        ops.typeId      = std::string(typeId);
        ops.displayName = displayName.empty() ? ops.typeId : std::string(displayName);
        ops.moduleId    = std::string(moduleId);
        ops.moduleName  = moduleName.empty() ? ops.moduleId : std::string(moduleName);
        ops.componentId = fr::GetComponentId<T>();

        T sample {};
        user_comp_detail::ForEachMember(sample, [&](std::string_view name, auto &field) {
            using FieldT = std::remove_cvref_t<decltype(field)>;
            if constexpr(user_comp_detail::IsSupportedField<FieldT>)
            {
                ops.fields.push_back(UserComponentFieldDesc {
                    .name = std::string(name),
                    .kind = user_comp_detail::KindOf<FieldT>(),
                });
            }
        });
        ops.defaultInstance = ToUserComponentInstance(sample, ops.typeId);

        const std::string id = ops.typeId;
        ops.addDefault       = [id](fr::Registry &reg, fr::Entity entity) {
            if(reg.HasComponent<T>(entity))
            {
                return;
            }
            T value {};
            // Prefer defaults from T member initializers.
            (void)id;
            reg.AddComponents(entity, value);
        };
        ops.remove = [](fr::Registry &reg, fr::Entity entity) {
            if(reg.HasComponent<T>(entity))
            {
                reg.RemoveComponent<T>(entity);
            }
        };
        ops.has = [](fr::Registry &reg, fr::Entity entity) { return reg.HasComponent<T>(entity); };
        ops.toInstance =
            [id](fr::Registry &reg, fr::Entity entity, UserComponentInstance &out) -> bool {
            bool ok = false;
            reg.TryGetComponents<T>(entity, [&](T &comp) {
                out = ToUserComponentInstance(comp, id);
                ok  = true;
            });
            return ok;
        };
        ops.fromInstance =
            [id](fr::Registry &reg, fr::Entity entity, const UserComponentInstance &in) {
                if(!reg.HasComponent<T>(entity))
                {
                    T value {};
                    FromUserComponentInstance(in, value);
                    reg.AddComponents(entity, value);
                    return;
                }
                reg.TryGetComponents<T>(entity, [&](T &comp) {
                    FromUserComponentInstance(in, comp);
                    (void)id;
                });
            };
        ops.forEachEntity =
            [](fr::Registry &reg, const std::function<void(fr::Entity)> &visit) {
                reg.CreateMutation()->Each(
                    [&](fr::Entity entity, T &) { visit(entity); });
            };
        if(detach == UserComponentDetachPolicy::Keep)
        {
            ops.removeFromAllEntities = [](fr::Registry &) {};
            ops.unregisterFromFreyr   = [](fr::Registry &) { return true; };
        }
        else
        {
            ops.removeFromAllEntities = [](fr::Registry &reg) {
                std::vector<fr::Entity> toStrip;
                reg.CreateMutation()->Each(
                    [&](fr::Entity entity, T &) { toStrip.push_back(entity); });
                for(const auto entity : toStrip)
                {
                    reg.RemoveComponent<T>(entity);
                }
            };
            ops.unregisterFromFreyr = [](fr::Registry &reg) {
                return reg.UnregisterComponent<T>();
            };
        }

        if(gizmos != nullptr)
        {
            ops.drawGizmos = [gizmos](fr::Registry &reg, const FriGizmos &ctx) {
                reg.TryGetComponents<T>(ctx.entity, [&](T &comp) { gizmos(comp, ctx); });
            };
        }

        if(draw != nullptr)
        {
            ops.drawInspector = [draw](fr::Registry &reg, fr::Entity entity,
                                       FriComponentInspector &ui) {
                reg.TryGetComponents<T>(entity, [&](T &comp) { draw(comp, ui); });
            };
        }

        catalog.Register(std::move(ops));
    }

    template <typename T>
        requires fr::IsComponent<T>
    bool FriTryGet(fr::Registry &registry, fr::Entity entity, T &out)
    {
        return registry.TryGetComponents<T>(entity, [&](T &comp) { out = comp; });
    }

    template <typename T>
        requires fr::IsComponent<T>
    void FriSet(fr::Registry &registry, fr::Entity entity, const T &value)
    {
        if(registry.HasComponent<T>(entity))
        {
            registry.TryGetComponents<T>(entity, [&](T &comp) { comp = value; });
            return;
        }
        registry.AddComponents(entity, value);
    }

} // namespace FRIGGA_NAMESPACE
