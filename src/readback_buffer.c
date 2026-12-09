#include "readback_buffer.h"

#include "allocation.h"
#include "g_context.h"
#include "result.h"
#include "util.h"
#include "vk.h"

#include <stddef.h>
#include <vulkan/vulkan.h>

CuResult cu_readback_buffer_create(
    CuReadbackBuffer* const pReadbackBuffer,
    const size_t z,
    const CuAllocationMode mode)
{
    CuResult result = CU_SUCCESS;

    const uint32_t mMemoryTypes = (gContext._memoryInfo.mReadback != 0)
                                      ? gContext._memoryInfo.mReadback
                                      : gContext._memoryInfo.mDynamic;
    cu_try_catch(create_buffer(
        &pReadbackBuffer->_buffer,
        &pReadbackBuffer->_allocation,
        &pReadbackBuffer->_pData,
        z,
        VK_BUFFER_USAGE_STORAGE_BUFFER_BIT | VK_BUFFER_USAGE_SHADER_DEVICE_ADDRESS_BIT,
        mode,
        mMemoryTypes));
    pReadbackBuffer->_address = get_buffer_device_address(pReadbackBuffer->_buffer);

    return CU_SUCCESS;

FAIL:
    cu_readback_buffer_destroy(pReadbackBuffer, mode);
    return result;
}

void cu_readback_buffer_destroy(
    CuReadbackBuffer* const pReadbackBuffer,
    const CuAllocationMode mode)
{
    vkDestroyBuffer(gContext._device, pReadbackBuffer->_buffer, nullptr);
    cu_mode_free(&pReadbackBuffer->_allocation, mode);
}
