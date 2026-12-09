#include "arena_allocator.h"

#include "allocation.h"
#include "g_context.h"
#include "physical_device.h"
#include "result.h"
#include "util.h"
#include "vk.h"

#include <stddef.h>
#include <stdint.h>
#include <vulkan/vulkan.h>

/**
 * @brief Allocates the arena slot.
 * @param[in out] pArena A pointer to the arena. Must not be null.
 * @param i The index of the arena slot and memory type. Must be less than `VK_MAX_MEMORY_TYPES`.
 * @note The slot's memory is mapped if its memory type is host visible.
 */
CU_NODISCARD_RESULT
static CuResult allocate_slot(CuArena* const pArena, const size_t i)
{
    CuArenaSlot* const pSlot = &pArena->_slots[i];

    cu_try(allocate_memory(&pSlot->_memory, pArena->_size, i));
    if (ones_overlap(gContext._memoryInfo.mHost, 1u << i)) {
        cu_try_vk(
            vkMapMemory(gContext._device, pSlot->_memory, 0, pArena->_size, 0, &pSlot->_pData));
    }
    pSlot->_used = 0;

    return CU_SUCCESS;
}

/**
 * @brief Allocates data from the arena slot into the allocation.
 * @param[out] pAllocation A pointer to the allocation. Must not be null.
 * @param[out] ppData A pointer to the mapped data. Ignored if null or if the slot isn't mapped.
 * @param[in out] pArena A pointer to the arena. Must not be null.
 * @param i The index of the arena slot and memory type. Must be less than `VK_MAX_MEMORY_TYPES`.
 * @param o The offset of the allocation.
 * @param z The allocation's size in bytes.
 * @note This will allocate the slot if it hasn't been already.
 */
CU_NODISCARD_RESULT
static CuResult allocate_to_slot(
    CuAllocation* const pAllocation,
    void** const ppData,
    CuArena* const pArena,
    const uint64_t i,
    const uint32_t o,
    const uint64_t z)
{
    CuArenaSlot* const pSlot = &pArena->_slots[i];

    if (pSlot->_memory == VK_NULL_HANDLE) {
        cu_try(allocate_slot(pArena, i));
    }

    pAllocation->_memory = pSlot->_memory;
    pAllocation->_offset = o;

    if (ppData != nullptr && pSlot->_pData != nullptr) {
        *ppData = (uint8_t*)pSlot->_pData + o;
    }

    pSlot->_used = o + z;

    return CU_SUCCESS;
}

CuResult cu_arena_create(CuArena* const pArena, const size_t size)
{
    for (size_t i = 0; i < VK_MAX_MEMORY_TYPES; i++) {
        pArena->_slots[i]._memory = VK_NULL_HANDLE;
    }
    pArena->_size = size;

    return CU_SUCCESS;
}

void cu_arena_destroy(CuArena* const pArena)
{
    for (size_t i = 0; i < VK_MAX_MEMORY_TYPES; i++) {
        vkFreeMemory(gContext._device, pArena->_slots[i]._memory, nullptr);
    }
}

CU_NODISCARD_RESULT
CuResult arena_allocate(
    CuAllocation* const pAllocation,
    void** const ppData,
    CuAllocator* const pAllocator,
    const VkMemoryRequirements* const pRequirements,
    uint32_t mMemoryTypes)
{
    CuArena* const pArena = (CuArena*)pAllocator;

    if (pRequirements->size > pArena->_size) {
        return cu_error(CU_ERROR_ARENA_TOO_SMALL);
    }

    // Find the first suitable slot that has room.
    mMemoryTypes &= pRequirements->memoryTypeBits;
    while (mMemoryTypes != 0) {
        const uint32_t i = __builtin_ctz(mMemoryTypes);
        mMemoryTypes &= ~(1U << i);

        // Skip the slot if it lacks the room.
        CuArenaSlot* pSlot = &pArena->_slots[i];
        const uint64_t o = align_up(pSlot->_used, pRequirements->alignment);
        if (o + pRequirements->size > pArena->_size) {
            continue;
        }

        // Allocate to the slot.
        return allocate_to_slot(
            pAllocation,
            ppData,
            (CuArena*)pAllocator,
            i,
            pRequirements->size,
            pRequirements->alignment);
    }

    return cu_error(CU_ERROR_ARENA_FULL);
}

void arena_free(CuAllocation* const _pAllocation, CuAllocator* const _pAllocator)
{
    (void)_pAllocation;
    (void)_pAllocator;
}

const CuAllocatorFns CU_ARENA_ALLOCATOR_FNS = {
    ._fAllocate = &arena_allocate,
    ._fFree = &arena_free,
};
