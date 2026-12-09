#include "context.h"

#include "debug.h"
#include "enumerator.h"
#include "g_context.h"
#include "info.h"
#include "physical_device.h"
#include "result.h"
#include "util.h"
#include "vk.h"

#define GLFW_INCLUDE_VULKAN
#include <GLFW/glfw3.h>
#include <stddef.h>
#include <stdint.h>
#include <string.h>
#include <vulkan/vulkan.h>

#if CU_DEBUGGING
    #include <stdio.h>
    #include <stdlib.h>

/** @brief The callback for creating a debug messenger. */
static PFN_vkCreateDebugUtilsMessengerEXT fCreateDebugMessenger = nullptr;

/** @brief The callback for destroying a debug messenger. */
static PFN_vkDestroyDebugUtilsMessengerEXT fDestroyDebugMessenger = nullptr;

/** @brief Prints a warning if the context is not terminated at exit. */
static void context_unterminated_warn()
{
    if (cu_context_is_initialized()) {
        dbg_log_warning("The context was not terminated before program exit");
    }
}

/**
 * @brief The debug messenger callback.
 * @param _severity The message's severity. Unused.
 * @param _types A bitmask of the message's types. Unused.
 * @param pCallbackData A pointer to the message's callback data. Never null.
 * @param _pUserData The user data pointer given at the messenger's creation. Unused.
 * @return Always `VK_FALSE`.
 */
static VKAPI_ATTR VkBool32 VKAPI_CALL debug_messenger_callback(
    const VkDebugUtilsMessageSeverityFlagBitsEXT _severity,
    const VkDebugUtilsMessageTypeFlagsEXT _types,
    const VkDebugUtilsMessengerCallbackDataEXT* const pCallbackData,
    void* const _pUserData)
{
    (void)_severity;
    (void)_types;
    (void)_pUserData;

    fprintf(stderr, "%s\n", pCallbackData->pMessage);

    return VK_FALSE;
}

/*
 * @brief Sets the functions for creating and destroying a debug messenger.
 * @return Whether both functions were retrieved successfully.
 */
static bool get_debug_messenger_fns()
{
    fCreateDebugMessenger = (PFN_vkCreateDebugUtilsMessengerEXT)vkGetInstanceProcAddr(
        gContext._instance, "vkCreateDebugUtilsMessengerEXT");
    cu_assert(fCreateDebugMessenger != nullptr, false);
    fDestroyDebugMessenger = (PFN_vkDestroyDebugUtilsMessengerEXT)vkGetInstanceProcAddr(
        gContext._instance, "vkDestroyDebugUtilsMessengerEXT");
    cu_assert(fDestroyDebugMessenger != nullptr, false);

    return true;
}

/** @brief Creates the global context's debug messenger. */
static VkResult context_create_debug_messenger()
{
    cu_assert(get_debug_messenger_fns(), VK_ERROR_EXTENSION_NOT_PRESENT);

    const VkDebugUtilsMessengerCreateInfoEXT createInfo = {
        .sType = VK_STRUCTURE_TYPE_DEBUG_UTILS_MESSENGER_CREATE_INFO_EXT,
        .pNext = nullptr,
        .flags = 0,
        .messageSeverity = VK_DEBUG_UTILS_MESSAGE_SEVERITY_ERROR_BIT_EXT |
                           VK_DEBUG_UTILS_MESSAGE_SEVERITY_WARNING_BIT_EXT,
        .messageType = VK_DEBUG_UTILS_MESSAGE_TYPE_GENERAL_BIT_EXT |
                       VK_DEBUG_UTILS_MESSAGE_TYPE_VALIDATION_BIT_EXT |
                       VK_DEBUG_UTILS_MESSAGE_TYPE_PERFORMANCE_BIT_EXT,
        .pfnUserCallback = &debug_messenger_callback,
        .pUserData = nullptr,
    };
    return fCreateDebugMessenger(
        gContext._instance, &createInfo, nullptr, &gContext._debugMessenger);
}
#endif

/**
 * @brief Returns a list of the string arrays merged.
 * @param pA A pointer to the first string array.
 * @param nA The number of strings in the first string array.
 * @param pB A pointer to the second string array.
 * @param nB The number of strings in the second string array.
 * @warning The returned pointer must be freed if not null.
 * @return A pointer to the merged list, or null on failure.
 */
static const char** make_merged_string_array(
    const char* const* const pA,
    const uint32_t nA,
    const char* const* const pB,
    const uint32_t nB)
{
    const char** const p = malloc(sizeof(char**) * (nA + nB));
    if (p == nullptr)
        return nullptr;

    if (nA > 0)
        memcpy(p, pA, sizeof(char**) * nA);
    if (nB > 0)
        memcpy(p + nA, pB, sizeof(char**) * nB);

    return p;
}

/**
 * @brief Creates the global context's Vulkan instance.
 * @param appName The application's name.
 * @param appVersion The application's version.
 * @param pExtensions A pointer to the user-provided instance extensions.
 * @param nExtensions The number of user-provided instance extensions.
 */
static CuResult context_create_instance(
    const char* const appName,
    const uint32_t appVersion,
    const char* const* const pUserExtensions,
    const uint32_t nUserExtensions)
{
    const char* const* const pExtensions AUTO_FREE = make_merged_string_array(
        INSTANCE_EXTENSIONS, N_INSTANCE_EXTENSIONS, pUserExtensions, nUserExtensions);
    if (pExtensions == nullptr) {
        return cu_error(CU_ERROR_BAD_ALLOC);
    }
    const uint32_t nExtensions = N_INSTANCE_EXTENSIONS + nUserExtensions;

    const VkApplicationInfo appInfo = {
        .sType = VK_STRUCTURE_TYPE_APPLICATION_INFO,
        .pNext = nullptr,
        .pApplicationName = appName,
        .applicationVersion = appVersion,
        .pEngineName = "Cutl",
        .engineVersion = cu_version_vk_version(&CU_VERSION),
        .apiVersion = VK_API_VERSION_1_4,
    };
    const VkInstanceCreateInfo createInfo = {
        .sType = VK_STRUCTURE_TYPE_INSTANCE_CREATE_INFO,
        .pNext = nullptr,
#if ON_APPLE
        .flags = VK_INSTANCE_CREATE_ENUMERATE_PORTABILITY_BIT_KHR,
#else
        .flags = 0,
#endif
        .pApplicationInfo = &appInfo,
#if CU_DEBUGGING
        .enabledLayerCount = 1,
        .ppEnabledLayerNames = (const char*[]){"VK_LAYER_KHRONOS_validation"},
#else
        .enabledLayerCount = 0,
        .ppEnabledLayerNames = nullptr,
#endif
        .enabledExtensionCount = nExtensions,
        .ppEnabledExtensionNames = pExtensions,
    };
    return cu_vk_result(vkCreateInstance(&createInfo, nullptr, &gContext._instance));
}

static uint32_t default_physical_device_grading_fn(
    const VkPhysicalDevice _physicalDevice,
    const VkPhysicalDeviceFeatures2* const _pFeatures,
    const VkPhysicalDeviceProperties2* const pProperties)
{
    (void)_physicalDevice;
    (void)_pFeatures;

    const VkPhysicalDeviceType type = pProperties->properties.deviceType;
    if (type == VK_PHYSICAL_DEVICE_TYPE_DISCRETE_GPU) {
        return UINT32_MAX;
    } else if (type == VK_PHYSICAL_DEVICE_TYPE_INTEGRATED_GPU) {
        return UINT32_MAX - 1;
    }

    return 1;
}

/** @brief Returns whether the physical device supports all the extensions. */
static bool does_physical_device_support_extensions(
    const VkPhysicalDevice physicalDevice,
    const char* const* const pExtensions,
    const uint32_t nExtensions)
{
    Enumerator(VkExtensionProperties) extensions ENUMERATOR_AUTO_FREE = {};
    enumerate(extensions, false, vkEnumerateDeviceExtensionProperties, physicalDevice, nullptr);

    for (uint32_t i = 0; i < nExtensions; i++) {
        bool found = false;
        for (uint32_t j = 0; j < extensions.n; j++) {
            if (strcmp(pExtensions[i], extensions.p[j].extensionName) == 0) {
                found = true;
                break;
            }
        }
        if (!found) {
            return false;
        }
    }

    return true;
}

/** @brief Returns whether the physical device supports all the required features. */
static bool does_physical_device_support_features(
    const VkPhysicalDeviceVulkan12Features* const pFeatures1_2,
    const VkPhysicalDeviceVulkan13Features* const pFeatures1_3,
    const VkPhysicalDeviceVulkan14Features* const pFeatures1_4)
{
    return pFeatures1_2->shaderSampledImageArrayNonUniformIndexing == VK_TRUE &&
           pFeatures1_2->descriptorBindingSampledImageUpdateAfterBind == VK_TRUE &&
           pFeatures1_2->descriptorBindingStorageImageUpdateAfterBind == VK_TRUE &&
           pFeatures1_2->descriptorBindingUpdateUnusedWhilePending == VK_TRUE &&
           pFeatures1_2->descriptorBindingPartiallyBound == VK_TRUE &&
           pFeatures1_2->runtimeDescriptorArray == VK_TRUE &&
           pFeatures1_2->timelineSemaphore == VK_TRUE &&
           pFeatures1_2->bufferDeviceAddress == VK_TRUE &&
           pFeatures1_3->synchronization2 == VK_TRUE && pFeatures1_3->dynamicRendering == VK_TRUE &&
           pFeatures1_4->maintenance5 == VK_TRUE;
}

/** @brief Returns whether the physical device supports the descriptor counts. */
static bool does_physical_device_support_descriptor_counts(
    const VkPhysicalDeviceVulkan12Properties* const pProperties1_2,
    const uint32_t nSampledImageDescriptors,
    const uint32_t nSamplerDescriptors,
    const uint32_t nStorageImageDescriptors)
{
    const VkPhysicalDeviceVulkan12Properties* const p = pProperties1_2;
    const uint64_t nTotal =
        (uint64_t)nSampledImageDescriptors + nSamplerDescriptors + nStorageImageDescriptors;
    return nSampledImageDescriptors <= p->maxPerStageDescriptorUpdateAfterBindSampledImages &&
           nSamplerDescriptors <= p->maxPerStageDescriptorUpdateAfterBindSamplers &&
           nStorageImageDescriptors <= p->maxPerStageDescriptorUpdateAfterBindStorageImages &&
           nSampledImageDescriptors <= p->maxDescriptorSetUpdateAfterBindSampledImages &&
           nSamplerDescriptors <= p->maxDescriptorSetUpdateAfterBindSamplers &&
           nStorageImageDescriptors <= p->maxDescriptorSetUpdateAfterBindStorageImages &&
           nTotal <= p->maxPerStageUpdateAfterBindResources &&
           nTotal <= p->maxUpdateAfterBindDescriptorsInAllPools;
}

/** @brief Returns whether the physical device is suitable. */
static bool is_physical_device_suitable(
    const VkPhysicalDevice physicalDevice,
    const VkPhysicalDeviceVulkan12Features* const pFeatures1_2,
    const VkPhysicalDeviceVulkan13Features* const pFeatures1_3,
    const VkPhysicalDeviceVulkan14Features* const pFeatures1_4,
    const VkPhysicalDeviceVulkan12Properties* const pProperties1_2,
    const char* const* const pExtensions,
    const uint32_t nExtensions,
    const uint32_t nSampledImageDescriptors,
    const uint32_t nSamplerDescriptors,
    const uint32_t nStorageImageDescriptors)
{
    return does_physical_device_support_extensions(physicalDevice, pExtensions, nExtensions) &&
           does_physical_device_support_features(pFeatures1_2, pFeatures1_3, pFeatures1_4) &&
           does_physical_device_support_descriptor_counts(
               pProperties1_2,
               nSampledImageDescriptors,
               nSamplerDescriptors,
               nStorageImageDescriptors);
}

/** @brief Returns whether the queue family at the index supports presentation. */
static bool queue_family_supports_presentation(
    const uint32_t i,
    const VkInstance instance,
    const VkPhysicalDevice physicalDevice)
{
    // TODO: Replace GLFW with own usage.

    return glfwGetPhysicalDevicePresentationSupport(instance, physicalDevice, i);
}

/**
 * @brief Chooses the queue family.
 * @param[out] piQueueFamily A pointer to the queue family index. Must not be null.
 * @param instance The Vulkan instance handle.
 * @param physicalDevice The physical device to choose from.
 * @return Whether a suitable queue family was found.
 */
static bool choose_queue_family(
    uint32_t* const piQueueFamily,
    const VkInstance instance,
    const VkPhysicalDevice physicalDevice)
{
    Enumerator(VkQueueFamilyProperties) queueFamilies ENUMERATOR_AUTO_FREE = {};
    enumerate(queueFamilies, false, vkGetPhysicalDeviceQueueFamilyProperties, physicalDevice);

    for (uint32_t i = 0; i < queueFamilies.n; i++) {
        constexpr VkQueueFlags flags =
            VK_QUEUE_GRAPHICS_BIT | VK_QUEUE_COMPUTE_BIT | VK_QUEUE_TRANSFER_BIT;
        const bool hasFlags = ones_match(queueFamilies.p[i].queueFlags, flags);

        if (hasFlags && queue_family_supports_presentation(i, instance, physicalDevice)) {
            *piQueueFamily = i;
            return true;
        }
    }

    return false;
}

/** @brief Returns the physical device's memory info. */
static CuPhysicalDeviceMemoryInfo get_physical_device_memory_info(
    const VkPhysicalDevice physicalDevice)
{
    VkPhysicalDeviceMemoryProperties memoryProperties = {};
    vkGetPhysicalDeviceMemoryProperties(physicalDevice, &memoryProperties);

    CuPhysicalDeviceMemoryInfo memoryInfo = {};
    for (uint32_t i = 0; i < memoryProperties.memoryTypeCount; i++) {
        const VkMemoryPropertyFlags flags = memoryProperties.memoryTypes[i].propertyFlags;
        const uint32_t b = 1U << i;

        if (ones_match(flags, VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT)) {
            memoryInfo.mDevice |= b;
        }

        if (ones_match(flags, VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT)) {
            memoryInfo.mHost |= b;
        }

        constexpr VkMemoryPropertyFlags staticFlags =
            VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT;
        if (ones_match(flags, staticFlags)) {
            memoryInfo.mDynamic |= b;
        }

        constexpr VkMemoryPropertyFlags readbackFlags = VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT |
                                                        VK_MEMORY_PROPERTY_HOST_COHERENT_BIT |
                                                        VK_MEMORY_PROPERTY_HOST_CACHED_BIT;
        if (ones_match(flags, readbackFlags)) {
            memoryInfo.mReadback |= b;
        }
    }

    return memoryInfo;
}

/** @brief Chooses the best-fit physical device for the global context. */
static CuResult context_choose_physical_device(
    const CuPhysicalDeviceGradeFn fGrade,
    const char* const* const pExtensions,
    const uint32_t nExtensions,
    const uint32_t nSampledImageDescriptors,
    const uint32_t nSamplerDescriptors,
    const uint32_t nStorageImageDescriptors)
{
    Enumerator(VkPhysicalDevice) physicalDevices ENUMERATOR_AUTO_FREE = {};
    enumerate_cu(physicalDevices, vkEnumeratePhysicalDevices, gContext._instance);

    uint32_t bestScore = 0;
    for (uint32_t i = 0; i < physicalDevices.n; i++) {
        const VkPhysicalDevice physicalDevice = physicalDevices.p[i];

        VkPhysicalDeviceVulkan14Features features1_4 = {
            .sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_4_FEATURES,
            .pNext = nullptr,
        };
        VkPhysicalDeviceVulkan13Features features1_3 = {
            .sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_3_FEATURES,
            .pNext = &features1_4,
        };
        VkPhysicalDeviceVulkan12Features features1_2 = {
            .sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_2_FEATURES,
            .pNext = &features1_3,
        };
        VkPhysicalDeviceVulkan11Features features1_1 = {
            .sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_1_FEATURES,
            .pNext = &features1_2,
        };
        VkPhysicalDeviceFeatures2 features1_0 = {
            .sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_FEATURES_2,
            .pNext = &features1_1,
        };
        vkGetPhysicalDeviceFeatures2(physicalDevice, &features1_0);

        VkPhysicalDeviceVulkan14Properties properties1_4 = {
            .sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_4_PROPERTIES,
            .pNext = nullptr,
        };
        VkPhysicalDeviceVulkan13Properties properties1_3 = {
            .sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_3_PROPERTIES,
            .pNext = &properties1_4,
        };
        VkPhysicalDeviceVulkan12Properties properties1_2 = {
            .sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_2_PROPERTIES,
            .pNext = &properties1_3,
        };
        VkPhysicalDeviceVulkan11Properties properties1_1 = {
            .sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_1_PROPERTIES,
            .pNext = &properties1_2,
        };
        VkPhysicalDeviceProperties2 properties1_0 = {
            .sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_PROPERTIES_2,
            .pNext = &properties1_1,
        };
        vkGetPhysicalDeviceProperties2(physicalDevice, &properties1_0);

        dbg_log_note(
            "Querying device %p (%s):", (void*)physicalDevice, properties1_0.properties.deviceName);

        if (!is_physical_device_suitable(
                physicalDevice,
                &features1_2,
                &features1_3,
                &features1_4,
                &properties1_2,
                pExtensions,
                nExtensions,
                nSampledImageDescriptors,
                nSamplerDescriptors,
                nStorageImageDescriptors)) {
            dbg_log_note("Device not suitable");
            continue;
        }

        uint32_t iQueueFamily = 0;
        if (!choose_queue_family(&iQueueFamily, gContext._instance, physicalDevice)) {
            dbg_log_note("Device has no suitable queue family");
            continue;
        }

        const uint32_t newScore = fGrade(physicalDevice, &features1_0, &properties1_0);
        dbg_log_note("Device was scored %u", newScore);
        if (newScore > bestScore) {
            gContext._physicalDevice = physicalDevice;
            gContext._iQueueFamily = iQueueFamily;
            gContext._memoryInfo = get_physical_device_memory_info(physicalDevice);
            dbg_log_note("Device local memory types: 0x%.8X", gContext._memoryInfo.mDevice);
            dbg_log_note("Host visible memory types: 0x%.8X", gContext._memoryInfo.mHost);
            dbg_log_note("Dynamic memory types: 0x%.8X", gContext._memoryInfo.mDynamic);
            dbg_log_note("Readback memory types: 0x%.8X", gContext._memoryInfo.mReadback);
            bestScore = newScore;
        }
    }

    if (bestScore > 0) {
        dbg_log_note(
            "Chose device %p with queue family #%u",
            (void*)gContext._physicalDevice,
            gContext._iQueueFamily);
        return CU_SUCCESS;
    } else {
        dbg_log_note("No suitable devices found");
        return cu_error(CU_ERROR_NO_VALID_DEVICE);
    }
}

/**
 * @brief Creates the global context's device.
 * @param pExtensions A pointer to the device extensions.
 * @param nExtensions The number of device extensions.
 * @note The physical device must already be chosen.
 */
static VkResult context_create_device(
    const char* const* const pExtensions,
    const uint32_t nExtensions)
{
    const float queuePriorities[] = {1.0F};
    const VkDeviceQueueCreateInfo queueCreateInfos[] = {
        {
            .sType = VK_STRUCTURE_TYPE_DEVICE_QUEUE_CREATE_INFO,
            .pNext = nullptr,
            .flags = 0,
            .queueFamilyIndex = gContext._iQueueFamily,
            .queueCount = 1,
            .pQueuePriorities = queuePriorities,
        },
    };

    const VkPhysicalDeviceVulkan14Features features1_4 = {
        .sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_4_FEATURES,
        .pNext = nullptr,
        .maintenance5 = VK_TRUE,
    };
    const VkPhysicalDeviceVulkan13Features features1_3 = {
        .sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_3_FEATURES,
        .pNext = (void*)&features1_4,
        .synchronization2 = VK_TRUE,
        .dynamicRendering = VK_TRUE,
    };
    const VkPhysicalDeviceVulkan12Features features1_2 = {
        .sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_2_FEATURES,
        .pNext = (void*)&features1_3,
        .shaderSampledImageArrayNonUniformIndexing = VK_TRUE,
        .descriptorBindingSampledImageUpdateAfterBind = VK_TRUE,
        .descriptorBindingStorageImageUpdateAfterBind = VK_TRUE,
        .descriptorBindingUpdateUnusedWhilePending = VK_TRUE,
        .descriptorBindingPartiallyBound = VK_TRUE,
        .runtimeDescriptorArray = VK_TRUE,
        .timelineSemaphore = VK_TRUE,
        .bufferDeviceAddress = VK_TRUE,
    };
    const VkPhysicalDeviceVulkan11Features features1_1 = {
        .sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_1_FEATURES,
        .pNext = (void*)&features1_2,
    };
    const VkPhysicalDeviceFeatures2 features1_0 = {
        .sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_FEATURES_2,
        .pNext = (void*)&features1_1,
    };
    const VkDeviceCreateInfo createInfo = {
        .sType = VK_STRUCTURE_TYPE_DEVICE_CREATE_INFO,
        .pNext = &features1_0,
        .flags = 0,
        .queueCreateInfoCount = arr_len(queueCreateInfos),
        .pQueueCreateInfos = queueCreateInfos,
        .enabledLayerCount = 0,
        .ppEnabledLayerNames = nullptr,
        .enabledExtensionCount = nExtensions,
        .ppEnabledExtensionNames = pExtensions,
    };
    return vkCreateDevice(gContext._physicalDevice, &createInfo, nullptr, &gContext._device);
}

/**
 * @brief Chooses a physical device for the global context and creates its device.
 * @param fGrade The physical device grading function.
 * @param pUserExtensions A pointer to the user-provided device extensions.
 * @param nUserExtensions The number of user-provided device extensions.
 * @param nSampledImageDescriptors The number of sampled image descriptors.
 * @param nSamplerDescriptors The number of sampler descriptors.
 * @param nStorageImageDescriptors The number of storage image descriptors.
 */
static CuResult context_choose_and_create_device(
    const CuPhysicalDeviceGradeFn fGrade,
    const char* const* const pUserExtensions,
    const uint32_t nUserExtensions,
    const uint32_t nSampledImageDescriptors,
    const uint32_t nSamplerDescriptors,
    const uint32_t nStorageImageDescriptors)
{
    const char* const* const pExtensions AUTO_FREE = make_merged_string_array(
        DEVICE_EXTENSIONS, N_DEVICE_EXTENSIONS, pUserExtensions, nUserExtensions);
    if (pExtensions == nullptr) {
        return cu_error(CU_ERROR_BAD_ALLOC);
    }
    const uint32_t nExtensions = N_DEVICE_EXTENSIONS + nUserExtensions;

    cu_try(context_choose_physical_device(
        (fGrade != nullptr) ? fGrade : &default_physical_device_grading_fn,
        pExtensions,
        nExtensions,
        nSampledImageDescriptors,
        nSamplerDescriptors,
        nStorageImageDescriptors));
    cu_try_vk(context_create_device(pExtensions, nExtensions));

    return CU_SUCCESS;
}

/** @brief Creates the global context's command pool. */
static VkResult context_create_command_pool()
{
    const VkCommandPoolCreateInfo createInfo = {
        .sType = VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO,
        .pNext = nullptr,
        .flags = VK_COMMAND_POOL_CREATE_RESET_COMMAND_BUFFER_BIT,
        .queueFamilyIndex = gContext._iQueueFamily,
    };
    return vkCreateCommandPool(gContext._device, &createInfo, nullptr, &gContext._commandPool);
}

/**
 * @brief Creates the global context's descriptor pool.
 * @param nSampledImageDescriptors The number of sampled image descriptors.
 * @param nSamplerDescriptors The number of sampler descriptors.
 * @param nStorageImageDescriptors The number of storage image descriptors.
 */
static VkResult context_create_descriptor_pool(
    const uint32_t nSampledImageDescriptors,
    const uint32_t nSamplerDescriptors,
    const uint32_t nStorageImageDescriptors)
{
    const VkDescriptorPoolSize poolSizes[] = {
        {
            .type = VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE,
            .descriptorCount = nSampledImageDescriptors,
        },
        {
            .type = VK_DESCRIPTOR_TYPE_SAMPLER,
            .descriptorCount = nSamplerDescriptors,
        },
        {
            .type = VK_DESCRIPTOR_TYPE_STORAGE_IMAGE,
            .descriptorCount = nStorageImageDescriptors,
        },
    };
    constexpr uint32_t nPoolSizes = arr_len(poolSizes);
    const VkDescriptorPoolCreateInfo createInfo = {
        .sType = VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO,
        .pNext = nullptr,
        .flags = VK_DESCRIPTOR_POOL_CREATE_UPDATE_AFTER_BIND_BIT,
        .maxSets = 1,
        .poolSizeCount = nPoolSizes,
        .pPoolSizes = poolSizes,
    };
    return vkCreateDescriptorPool(
        gContext._device, &createInfo, nullptr, &gContext._descriptorPool);
}

/**
 * @brief Creates the global context's descriptor set layout.
 * @param nSampledImageDescriptors The number of sampled image descriptors.
 * @param nSamplerDescriptors The number of sampler descriptors.
 * @param nStorageImageDescriptors The number of storage image descriptors.
 */
static VkResult context_create_descriptor_set_layout(
    const uint32_t nSampledImageDescriptors,
    const uint32_t nSamplerDescriptors,
    const uint32_t nStorageImageDescriptors)
{
    const VkDescriptorSetLayoutBinding bindings[] = {
        {
            .binding = 0,
            .descriptorType = VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE,
            .descriptorCount = nSampledImageDescriptors,
            .stageFlags = VK_SHADER_STAGE_ALL,
            .pImmutableSamplers = nullptr,
        },
        {
            .binding = 1,
            .descriptorType = VK_DESCRIPTOR_TYPE_SAMPLER,
            .descriptorCount = nSamplerDescriptors,
            .stageFlags = VK_SHADER_STAGE_ALL,
            .pImmutableSamplers = nullptr,
        },
        {
            .binding = 2,
            .descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_IMAGE,
            .descriptorCount = nStorageImageDescriptors,
            .stageFlags = VK_SHADER_STAGE_ALL,
            .pImmutableSamplers = nullptr,
        },
    };
    constexpr uint32_t nBindings = arr_len(bindings);
    constexpr VkDescriptorBindingFlags flags =
        VK_DESCRIPTOR_BINDING_UPDATE_AFTER_BIND_BIT |
        VK_DESCRIPTOR_BINDING_UPDATE_UNUSED_WHILE_PENDING_BIT |
        VK_DESCRIPTOR_BINDING_PARTIALLY_BOUND_BIT;
    const VkDescriptorBindingFlags bindingFlags[nBindings] = {
        flags,
        flags,
        flags,
    };
    const VkDescriptorSetLayoutBindingFlagsCreateInfo bindingFlagsCreateInfo = {
        .sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_BINDING_FLAGS_CREATE_INFO,
        .pNext = nullptr,
        .bindingCount = nBindings,
        .pBindingFlags = bindingFlags,
    };
    const VkDescriptorSetLayoutCreateInfo createInfo = {
        .sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO,
        .pNext = &bindingFlagsCreateInfo,
        .flags = VK_DESCRIPTOR_SET_LAYOUT_CREATE_UPDATE_AFTER_BIND_POOL_BIT,
        .bindingCount = nBindings,
        .pBindings = bindings,
    };
    return vkCreateDescriptorSetLayout(
        gContext._device, &createInfo, nullptr, &gContext._descriptorSetLayout);
}

/** @brief Creates the global context's descriptor set. */
static VkResult context_allocate_descriptor_set()
{
    const VkDescriptorSetAllocateInfo allocateInfo = {
        .sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO,
        .pNext = nullptr,
        .descriptorPool = gContext._descriptorPool,
        .descriptorSetCount = 1,
        .pSetLayouts = &gContext._descriptorSetLayout,
    };
    return vkAllocateDescriptorSets(gContext._device, &allocateInfo, &gContext._descriptorSet);
}

CuContext gContext = {._instance = VK_NULL_HANDLE};

CuContext* cu_context_get()
{
    return &gContext;
}

CuResult cu_context_init(const CuContextCreateInfo* const pCreateInfo)
{
#if CU_DEBUGGING
    static bool isContextUnterminatedWarnActive = false;
    if (!isContextUnterminatedWarnActive) {
        atexit(&context_unterminated_warn);
        isContextUnterminatedWarnActive = true;
    }
#endif

    CuResult result = CU_SUCCESS;

    cu_assert_catch(glfwInit() == GLFW_TRUE, cu_glfw_error());

    cu_try_catch(context_create_instance(
        pCreateInfo->appName,
        pCreateInfo->appVersion,
        pCreateInfo->pInstanceExtensions,
        pCreateInfo->nInstanceExtensions));
    dbg_log_create(gContext._instance);

#if CU_DEBUGGING
    cu_try_catch_vk(context_create_debug_messenger());
    dbg_log_create(gContext._debugMessenger);
#endif

    cu_try_catch(context_choose_and_create_device(
        pCreateInfo->fGradePhysicalDevice,
        pCreateInfo->pDeviceExtensions,
        pCreateInfo->nDeviceExtensions,
        pCreateInfo->nSampledImageDescriptors,
        pCreateInfo->nSamplerDescriptors,
        pCreateInfo->nStorageImageDescriptors));
    dbg_log_create(gContext._device);

    cu_try_catch_vk(context_create_command_pool());
    dbg_log_create(gContext._commandPool);

    vkGetDeviceQueue(gContext._device, gContext._iQueueFamily, 0, &gContext._queue);
    dbg_log_create(gContext._queue);

    cu_try_catch_vk(context_create_descriptor_pool(
        pCreateInfo->nSampledImageDescriptors,
        pCreateInfo->nSamplerDescriptors,
        pCreateInfo->nStorageImageDescriptors));
    dbg_log_create(gContext._descriptorPool);

    cu_try_catch_vk(context_create_descriptor_set_layout(
        pCreateInfo->nSampledImageDescriptors,
        pCreateInfo->nSamplerDescriptors,
        pCreateInfo->nStorageImageDescriptors));
    dbg_log_create(gContext._descriptorSetLayout);

    cu_try_catch_vk(context_allocate_descriptor_set());
    dbg_log_create(gContext._descriptorSet);

    return CU_SUCCESS;

FAIL:
    dbg_log_fail(result);
    cu_context_terminate();
    return result;
}

void cu_context_terminate()
{
    glfwTerminate();

    if (gContext._device != VK_NULL_HANDLE) {
        vkDeviceWaitIdle(gContext._device);
        vkDestroyDescriptorSetLayout(gContext._device, gContext._descriptorSetLayout, nullptr);
        dbg_log_destroy(gContext._descriptorSetLayout);
        vkDestroyDescriptorPool(gContext._device, gContext._descriptorPool, nullptr);
        dbg_log_destroy(gContext._descriptorPool);
        vkDestroyCommandPool(gContext._device, gContext._commandPool, nullptr);
        dbg_log_destroy(gContext._commandPool);
        vkDestroyDevice(gContext._device, nullptr);
    }

    if (gContext._instance != VK_NULL_HANDLE) {
#if CU_DEBUGGING
        if (gContext._debugMessenger != VK_NULL_HANDLE) {
            fDestroyDebugMessenger(gContext._instance, gContext._debugMessenger, nullptr);
            dbg_log_destroy(gContext._debugMessenger);
        }
#endif
        vkDestroyInstance(gContext._instance, nullptr);
        dbg_log_destroy(gContext._instance);
    }

    gContext = (CuContext){._instance = VK_NULL_HANDLE};
}

void cu_context_wait_for_idle()
{
    vkDeviceWaitIdle(gContext._device);
}

void cu_context_bind_sampled_image(CuImage* const pImage, const uint32_t i)
{
    const VkDescriptorImageInfo imageInfo = {
        .sampler = VK_NULL_HANDLE,
        .imageView = pImage->_imageView,
        .imageLayout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL,
    };
    const VkWriteDescriptorSet write = {
        .sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET,
        .pNext = nullptr,
        .dstSet = gContext._descriptorSet,
        .dstBinding = 0,
        .dstArrayElement = i,
        .descriptorCount = 1,
        .descriptorType = VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE,
        .pImageInfo = &imageInfo,
        .pBufferInfo = nullptr,
        .pTexelBufferView = nullptr,
    };
    vkUpdateDescriptorSets(gContext._device, 1, &write, 0, nullptr);
}

void cu_context_bind_sampler(CuSampler* const pSampler, const uint32_t i)
{
    const VkDescriptorImageInfo imageInfo = {
        .sampler = pSampler->_sampler,
        .imageView = VK_NULL_HANDLE,
        .imageLayout = VK_IMAGE_LAYOUT_UNDEFINED,
    };
    const VkWriteDescriptorSet write = {
        .sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET,
        .pNext = nullptr,
        .dstSet = gContext._descriptorSet,
        .dstBinding = 1,
        .dstArrayElement = i,
        .descriptorCount = 1,
        .descriptorType = VK_DESCRIPTOR_TYPE_SAMPLER,
        .pImageInfo = &imageInfo,
        .pBufferInfo = nullptr,
        .pTexelBufferView = nullptr,
    };
    vkUpdateDescriptorSets(gContext._device, 1, &write, 0, nullptr);
}

void cu_context_bind_storage_image(CuImage* const pImage, const uint32_t i)
{
    const VkDescriptorImageInfo imageInfo = {
        .sampler = VK_NULL_HANDLE,
        .imageView = pImage->_imageView,
        .imageLayout = VK_IMAGE_LAYOUT_GENERAL,
    };
    const VkWriteDescriptorSet write = {
        .sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET,
        .pNext = nullptr,
        .dstSet = gContext._descriptorSet,
        .dstBinding = 2,
        .dstArrayElement = i,
        .descriptorCount = 1,
        .descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_IMAGE,
        .pImageInfo = &imageInfo,
        .pBufferInfo = nullptr,
        .pTexelBufferView = nullptr,
    };
    vkUpdateDescriptorSets(gContext._device, 1, &write, 0, nullptr);
}
