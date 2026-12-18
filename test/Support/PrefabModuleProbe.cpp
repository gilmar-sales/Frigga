#include <Frigga/Scene/Prefab.hpp>

extern "C" __attribute__((visibility("default"))) int fri_probe_prefab_api()
{
    volatile auto load        = &fg::Prefab::Load;
    volatile auto instantiate = &fg::Prefab::Instantiate;
    return (load != nullptr && instantiate != nullptr) ? 1 : 0;
}
