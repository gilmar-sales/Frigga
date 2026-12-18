#include <Frigga/Module/FriModule.hpp>

// Same Freyr type id in both libraries, different stride and string offset.
struct ReloadInventory
{
#if RELOAD_VERSION == 2
    std::int64_t capacity = 42;
#endif
    std::string feedback;
};

FRI_MODULE(module)
{
    module.Component<ReloadInventory>();
}
