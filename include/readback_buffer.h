#pragma once

#include "allocation.h"
#include "result.h"

#include <stddef.h>
#include <vulkan/vulkan.h>

/** @brief A readback buffer. */
typedef struct CuReadbackBuffer_T {
    /** @brief A pointer to the readback data. */
    void* _pData;

    /** @brief The buffer handle. */
    VkBuffer _buffer;

    /** @brief The buffer's device address. */
    VkDeviceAddress _address;

    /** @brief The buffer's allocation. */
    CuAllocation _allocation;
} CuReadbackBuffer;

#ifdef __cplusplus
extern "C" {
#endif

/**
 * @brief Creates the readback buffer.
 * @param[out] pReadbackBuffer A pointer to the readback buffer.
 * @param z The size of the buffer in bytes.
 * @param mode The allocation mode.
 */
CU_NODISCARD_RESULT
CuResult cu_readback_buffer_create(
    CuReadbackBuffer* pReadbackBuffer,
    size_t z,
    CuAllocationMode mode);

/**
 * @brief Destroys the readback buffer.
 * @param[in out] pReadbackBuffer A pointer to the readback buffer.
 * @param mode The allocation mode.
 */
void cu_readback_buffer_destroy(CuReadbackBuffer* pReadbackBuffer, CuAllocationMode mode);

#ifdef __cplusplus
}
#endif
