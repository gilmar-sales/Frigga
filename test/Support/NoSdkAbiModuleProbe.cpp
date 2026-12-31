#include <Frigga/Module/frigga_module.h>

// A module built before fri_module_sdk_abi_version existed.
extern "C" FRI_MODULE_API uint32_t fri_module_abi_version(void)
{
    return FRIGGA_MODULE_ABI_VERSION;
}
