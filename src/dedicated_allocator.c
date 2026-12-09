#include "dedicated_allocator.h"

#include "allocation.h"
#include "g_context.h"
#include "result.h"
#include "vk.h"

#include <stdint.h>
#include <vulkan/vulkan.h>

CU_NODISCARD_RESULT
CuResult dedicated_allocator_allocate(
    CuAllocation* const pAllocation,
    void** const ppData,
    CuAllocator* const _pAllocator,
    const VkMemoryRequirements* const pRequirements,
    const uint32_t mMemoryTypes)
{
    (void)_pAllocator;

    CuResult result = CU_SUCCESS;

    const uint32_t mMatching = mMemoryTypes & pRequirements->memoryTypeBits;
    if (mMatching == 0) {
        return cu_error(CU_ERROR_NO_MATCHING_MEMORY_TYPE);
    }

    const uint32_t iMemoryType = __builtin_ctz(mMatching);

    VkDeviceMemory memory = VK_NULL_HANDLE;
    cu_try_catch(allocate_memory(&memory, pRequirements->size, iMemoryType));

    if (ppData != nullptr) {
        cu_try_catch_vk(vkMapMemory(gContext._device, memory, 0, pRequirements->size, 0, ppData));
    }

    pAllocation->_memory = memory;
    pAllocation->_offset = 0;

    return CU_SUCCESS;

FAIL:
    vkFreeMemory(gContext._device, memory, nullptr);
    return result;
}

void dedicated_allocator_free(CuAllocation* const pAllocation, CuAllocator* const _pAllocator)
{
    (void)_pAllocator;

    vkFreeMemory(gContext._device, pAllocation->_memory, nullptr);
}

const CuAllocatorFns CU_DEDICATED_ALLOCATOR_FNS = {
    ._fAllocate = &dedicated_allocator_allocate,
    ._fFree = &dedicated_allocator_free,
};
