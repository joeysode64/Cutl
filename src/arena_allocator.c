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
 * @brief Returns whether the arena slot has room for the allocation.
 * @param[in] pArena A pointer to the arena. Must not be null.
 * @param[in] pSlot A pointer to the arena's slot. Must not be null.
 * @param size The allocation's size in bytes.
 * @param align The allocation's alignment in bytes. Must be a power of 2.
 * @note An unallocated slot is always considered to have room.
 */
static bool does_arena_slot_have_room(
    const CuArena* const pArena,
    const CuArenaSlot* const pSlot,
    const uint64_t size,
    const uint64_t align)
{
    return (pSlot->_memory == VK_NULL_HANDLE) ||
           (align_up(pSlot->_used, align) + size <= pArena->_size);
}

/**
 * @brief Finds the arena's slot for the memory type.
 * @param[in] pArena A pointer to the arena. Must not be null.
 * @param iMemoryType The index of the memory type.
 * @return The slot with the memory type, the first unallocated slot if there isn't one, or null if
 * every slot is allocated with a different memory type.
 */
static CuArenaSlot* find_slot(CuArena* const pArena, const uint32_t iMemoryType)
{
    for (size_t i = 0; i < CU_N_MEMORY_TYPES; i++) {
        CuArenaSlot* const pSlot = &pArena->_slots[i];

        // Slots are allocated in order, so no later slot can have the memory type.
        if (pSlot->_memory == VK_NULL_HANDLE || pSlot->_iMemoryType == iMemoryType) {
            return pSlot;
        }
    }

    return nullptr;
}

/**
 * @brief Allocates the arena slot.
 * @param[in] pArena A pointer to the arena. Must not be null.
 * @param[in out] pSlot A pointer to the arena's slot. Must not be null.
 * @param iMemoryType The index of the memory type.
 * @note The slot's memory is mapped if its memory type is in the context's host memory types.
 */
CU_NODISCARD_RESULT
static CuResult
allocate_slot(const CuArena* const pArena, CuArenaSlot* const pSlot, const uint32_t iMemoryType)
{
    cu_try(allocate_memory(&pSlot->_memory, pArena->_size, iMemoryType));
    pSlot->_pData = nullptr;
    pSlot->_used = 0;
    pSlot->_iMemoryType = iMemoryType;

    if (ones_overlap(gContext._memoryInfo.mHost, 1U << iMemoryType)) {
        cu_try_vk(
            vkMapMemory(gContext._device, pSlot->_memory, 0, pArena->_size, 0, &pSlot->_pData));
    }

    return CU_SUCCESS;
}

/**
 * @brief Allocates data from the arena slot into the allocation.
 * @param[out] pAllocation A pointer to the allocation. Must not be null.
 * @param[out] ppData A pointer to the mapped data. Ignored if null or if the slot isn't mapped.
 * @param[in] pArena A pointer to the arena. Must not be null.
 * @param[in out] pSlot A pointer to the arena's slot. Must not be null.
 * @param iMemoryType The index of the memory type.
 * @param size The allocation's size in bytes.
 * @param align The allocation's alignment in bytes. Must be a power of 2.
 * @note This will allocate the slot if it hasn't been already.
 */
CU_NODISCARD_RESULT
static CuResult allocate_to_slot(
    CuAllocation* const pAllocation,
    void** const ppData,
    const CuArena* const pArena,
    CuArenaSlot* const pSlot,
    const uint32_t iMemoryType,
    const uint64_t size,
    const uint64_t align)
{
    if (pSlot->_memory == VK_NULL_HANDLE) {
        cu_try(allocate_slot(pArena, pSlot, iMemoryType));
    }

    const uint64_t offset = align_up(pSlot->_used, align);

    pAllocation->_memory = pSlot->_memory;
    pAllocation->_offset = offset;

    if (ppData != nullptr && pSlot->_pData != nullptr) {
        *ppData = (uint8_t*)pSlot->_pData + offset;
    }

    pSlot->_used = offset + size;

    return CU_SUCCESS;
}

CuResult cu_arena_create(CuArena* const pArena, const size_t size)
{
    for (size_t i = 0; i < CU_N_MEMORY_TYPES; i++) {
        pArena->_slots[i]._memory = VK_NULL_HANDLE;
    }
    pArena->_size = size;

    return CU_SUCCESS;
}

void cu_arena_destroy(CuArena* const pArena)
{
    for (size_t i = 0; i < CU_N_MEMORY_TYPES; i++) {
        vkFreeMemory(gContext._device, pArena->_slots[i]._memory, nullptr);
    }
}

CU_NODISCARD_RESULT
CuResult arena_allocate(
    CuAllocation* const pAllocation,
    void** const ppData,
    CuAllocator* const pAllocator,
    const VkMemoryRequirements* const pRequirements,
    const uint32_t mMemoryTypes)
{
    CuArena* const pArena = (CuArena*)pAllocator;

    if (pRequirements->size > pArena->_size) {
        return cu_error(CU_ERROR_ARENA_TOO_SMALL);
    }

    uint32_t mMatching = mMemoryTypes & pRequirements->memoryTypeBits;
    if (mMatching == 0) {
        return cu_error(CU_ERROR_NO_MATCHING_MEMORY_TYPE);
    }

    // Find the first suitable slot that has room.
    while (mMatching != 0) {
        const uint32_t iMemoryType = __builtin_ctz(mMatching);
        mMatching &= ~(1U << iMemoryType);

        CuArenaSlot* const pSlot = find_slot(pArena, iMemoryType);
        if (pSlot != nullptr &&
            does_arena_slot_have_room(
                pArena, pSlot, pRequirements->size, pRequirements->alignment)) {
            return allocate_to_slot(
                pAllocation,
                ppData,
                pArena,
                pSlot,
                iMemoryType,
                pRequirements->size,
                pRequirements->alignment);
        }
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
