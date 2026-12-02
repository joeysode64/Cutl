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
static VkResult create_debug_messenger()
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

static const char** get_instance_extensions(
    uint32_t* pnExtensions,
    const char* const* const pExtensions,
    const uint32_t nExtensions)
{
    const char** const p = calloc(N_INSTANCE_EXTENSIONS + nExtensions, sizeof(*p));

    memcpy(p, INSTANCE_EXTENSIONS, N_INSTANCE_EXTENSIONS * sizeof(*p));
    if (pExtensions != nullptr) {
        memcpy(p + N_INSTANCE_EXTENSIONS, pExtensions, nExtensions * sizeof(*p));
    }

    *pnExtensions = N_INSTANCE_EXTENSIONS + nExtensions;
    return p;
}

/**
 * @brief Creates the global context's Vulkan instance.
 * @param pCreateInfo A pointer to the context's create info. Must not be null.
 */
static VkResult create_instance(const CuContextCreateInfo* const pCreateInfo)
{
    const VkApplicationInfo appInfo = {
        .sType = VK_STRUCTURE_TYPE_APPLICATION_INFO,
        .pNext = nullptr,
        .pApplicationName = pCreateInfo->appName,
        .applicationVersion = pCreateInfo->appVersion,
        .pEngineName = "Cutl",
        .engineVersion = cu_version_vk_version(&CU_VERSION),
        .apiVersion = VK_API_VERSION_1_4,
    };
    uint32_t nExtensions = 0;
    const char* const* pExtenisons AUTO_FREE = get_instance_extensions(
        &nExtensions, pCreateInfo->pInstanceExtensions, pCreateInfo->nInstanceExtensions);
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
        .ppEnabledExtensionNames = pExtenisons,
    };
    return vkCreateInstance(&createInfo, nullptr, &gContext._instance);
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
static bool does_physical_device_support_extensions(const VkPhysicalDevice physicalDevice)
{
    Enumerator(VkExtensionProperties) extensions ENUMERATOR_AUTO_FREE = {};
    enumerate(extensions, false, vkEnumerateDeviceExtensionProperties, physicalDevice, nullptr);
    for (uint32_t i = 0; i < N_DEVICE_EXTENSIONS; i++) {
        bool found = false;
        for (uint32_t j = 0; j < extensions.n; j++) {
            if (strcmp(DEVICE_EXTENSIONS[i], extensions.p[j].extensionName) == 0) {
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
static bool does_physical_device_support_features(const VkPhysicalDevice physicalDevice)
{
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
    return features1_2.shaderSampledImageArrayNonUniformIndexing == VK_TRUE &&
           features1_2.descriptorBindingSampledImageUpdateAfterBind == VK_TRUE &&
           features1_2.descriptorBindingStorageImageUpdateAfterBind == VK_TRUE &&
           features1_2.descriptorBindingUpdateUnusedWhilePending == VK_TRUE &&
           features1_2.descriptorBindingPartiallyBound == VK_TRUE &&
           features1_2.runtimeDescriptorArray == VK_TRUE &&
           features1_2.timelineSemaphore == VK_TRUE && features1_2.bufferDeviceAddress == VK_TRUE &&
           features1_3.synchronization2 == VK_TRUE && features1_3.dynamicRendering == VK_TRUE &&
           features1_4.maintenance5 == VK_TRUE;
}

/** @brief Returns whether the physical device is suitable. */
static bool is_physical_device_suitable(const VkPhysicalDevice physicalDevice)
{
    return does_physical_device_support_extensions(physicalDevice) &&
           does_physical_device_support_features(physicalDevice);
}

/** @brief Returns whether the queue family at the index supports presentation. */
static bool queue_family_supports_presentation(
    const uint32_t i,
    const VkInstance instance,
    const VkPhysicalDevice physicalDevice)
{
    (void)i;
    (void)instance;
    (void)physicalDevice;

#if ON_APPLE
    // All queues support presentation with MoltenVK.
    return true;
#elif ON_LINUX
    return true;
#else
    return false;
#endif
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

/** @brief Chooses the best-fit physical device for the context. */
CuResult context_choose_physical_device(
    CuContext* const pContext,
    const CuPhysicalDeviceGradeFn fGrade)
{
    Enumerator(VkPhysicalDevice) physicalDevices ENUMERATOR_AUTO_FREE = {};
    enumerate_cu(physicalDevices, vkEnumeratePhysicalDevices, pContext->_instance);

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

        if (!is_physical_device_suitable(physicalDevice)) {
            dbg_log_note("Device not suitable");
            continue;
        }

        uint32_t iQueueFamily = 0;
        if (!choose_queue_family(&iQueueFamily, pContext->_instance, physicalDevice)) {
            dbg_log_note("Device has no suitable queue family");
            continue;
        }

        const uint32_t newScore = fGrade(physicalDevice, &features1_0, &properties1_0);
        dbg_log_note("Device was scored %u", newScore);
        if (newScore > bestScore) {
            pContext->_physicalDevice = physicalDevice;
            pContext->_iQueueFamily = iQueueFamily;
            pContext->_memoryInfo = get_physical_device_memory_info(physicalDevice);
            dbg_log_note("Device local memory types: 0x%.8X", pContext->_memoryInfo.mDevice);
            dbg_log_note("Host visible memory types: 0x%.8X", pContext->_memoryInfo.mHost);
            dbg_log_note("Dynamic memory types: 0x%.8X", pContext->_memoryInfo.mDynamic);
            dbg_log_note("Readback memory types: 0x%.8X", pContext->_memoryInfo.mReadback);
            bestScore = newScore;
        }
    }

    if (bestScore > 0) {
        dbg_log_note(
            "Chose device %p with queue family #%u",
            (void*)pContext->_physicalDevice,
            pContext->_iQueueFamily);
        return CU_SUCCESS;
    } else {
        dbg_log_note("No suitable devies found");
        return cu_error(CU_ERROR_NO_VALID_DEVICE);
    }
}

static const char** get_device_extensions(
    uint32_t* pnExtensions,
    const char* const* const pExtensions,
    const uint32_t nExtensions)
{
    const char** const p = calloc(N_INSTANCE_EXTENSIONS + nExtensions, sizeof(*p));

    memcpy(p, DEVICE_EXTENSIONS, N_DEVICE_EXTENSIONS * sizeof(*p));
    if (pExtensions != nullptr) {
        memcpy(p + N_DEVICE_EXTENSIONS, pExtensions, nExtensions * sizeof(*p));
    }

    *pnExtensions = N_DEVICE_EXTENSIONS + nExtensions;
    return p;
}

/**
 * @brief Creates the global context's logical device.
 * @param pCreateInfo A pointer to the context's create info. Must not be null.
 * @note The physical device must already be chosen.
 */
static VkResult create_device(const CuContextCreateInfo* const pCreateInfo)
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
    uint32_t nExtensions = 0;
    const char* const* pExtensions AUTO_FREE = get_device_extensions(
        &nExtensions, pCreateInfo->pDeviceExtensions, pCreateInfo->nDeviceExtensions);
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

/** @brief Creates the global context's command pool. */
static VkResult create_command_pool()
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
static VkResult create_descriptor_pool(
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
static VkResult create_descriptor_set_layout(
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
static VkResult allocate_descriptor_set()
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
    atexit(&context_unterminated_warn);
#endif

    CuResult result = CU_SUCCESS;

    cu_assert_catch(glfwInit() == GLFW_TRUE, cu_glfw_error());

    cu_try_catch_vk(create_instance(pCreateInfo));
    dbg_log_create(gContext._instance);

#if CU_DEBUGGING
    cu_try_catch_vk(create_debug_messenger());
    dbg_log_create(gContext._debugMessenger);
#endif

    const CuPhysicalDeviceGradeFn fGradePhysicalDevice =
        (pCreateInfo->fGradePhysicalDevice == nullptr) ? &default_physical_device_grading_fn
                                                       : pCreateInfo->fGradePhysicalDevice;
    cu_try_catch(context_choose_physical_device(&gContext, fGradePhysicalDevice));

    cu_try_catch_vk(create_device(pCreateInfo));
    dbg_log_create(gContext._device);

    cu_try_catch_vk(create_command_pool());
    dbg_log_create(gContext._commandPool);

    vkGetDeviceQueue(gContext._device, gContext._iQueueFamily, 0, &gContext._queue);
    dbg_log_create(gContext._queue);

    cu_try_catch_vk(create_descriptor_pool(
        pCreateInfo->nSampledImageDescriptors,
        pCreateInfo->nSamplerDescriptors,
        pCreateInfo->nStorageImageDescriptors));
    dbg_log_create(gContext._descriptorPool);

    cu_try_catch_vk(create_descriptor_set_layout(
        pCreateInfo->nSampledImageDescriptors,
        pCreateInfo->nSamplerDescriptors,
        pCreateInfo->nStorageImageDescriptors));
    dbg_log_create(gContext._descriptorSetLayout);

    cu_try_catch_vk(allocate_descriptor_set());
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
