#pragma once

#include <stddef.h>
#include <stdint.h>
#include <vulkan/vulkan.h>

/** @brief Memory information for a physical device. */
typedef struct CuPhysicalDeviceMemoryInfo_T {
    /** @brief A bitmask of the device local memory types. */
    uint32_t mDevice;

    /** @brief A bitmask fo the host visible memory types. */
    uint32_t mHost;

    /** @brief A bitmask of the host visible and host coherent memory types. */
    uint32_t mDynamic;

    /** @brief A bitmask of the host visible, host coherent, and host cached memory types.. */
    uint32_t mReadback;
} CuPhysicalDeviceMemoryInfo;

/** @brief The number of memory types supported by Cutl. */
constexpr size_t CU_N_MEMORY_TYPES = sizeof(CuPhysicalDeviceMemoryInfo) / sizeof(uint32_t);

/**
 * @brief A function for grading a physical device.
 * @param physicalDevice The physical device handle.
 * @param pFeatures A pointer to the physucal device's features chain (1.0, 1.1, etc.).
 * @param pProperties A pointer to the physical device's propery chain (1.0, 1.1, etc.).
 * @return A score for the physical device. Higher score means more preferrable, 0 means unusable.
 */
typedef uint32_t (*CuPhysicalDeviceGradeFn)(
    VkPhysicalDevice physicalDevice,
    const VkPhysicalDeviceFeatures2* pFeatures,
    const VkPhysicalDeviceProperties2* pProperties);
