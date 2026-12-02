#include "vk.h"

#include "allocation.h"
#include "g_context.h"
#include "result.h"
#include "util.h"

#include <GLFW/glfw3.h>
#include <stddef.h>
#include <stdint.h>
#include <vulkan/vulkan.h>

CuResult create_surface(VkSurfaceKHR* const pSurface, GLFWwindow* const window)
{
    return cu_vk_result(glfwCreateWindowSurface(gContext._instance, window, nullptr, pSurface));
}

CuResult create_headless_surface(VkSurfaceKHR* const pSurface)
{
    auto const fCreateHeadlessSurface = (PFN_vkCreateHeadlessSurfaceEXT)vkGetInstanceProcAddr(
        gContext._instance, "vkCreateHeadlessSurfaceEXT");
    if (fCreateHeadlessSurface == nullptr) {
        return cu_vk_error(VK_ERROR_EXTENSION_NOT_PRESENT);
    }

    const VkHeadlessSurfaceCreateInfoEXT createInfo = {
        .sType = VK_STRUCTURE_TYPE_HEADLESS_SURFACE_CREATE_INFO_EXT,
        .pNext = nullptr,
        .flags = 0,
    };
    return cu_vk_result(fCreateHeadlessSurface(gContext._instance, &createInfo, nullptr, pSurface));
}

CuResult create_image(
    VkImage* const pImage,
    const uint32_t w,
    const uint32_t h,
    const VkFormat format,
    const VkSampleCountFlags samples,
    const VkImageUsageFlags usage)
{
    const VkImageCreateInfo createInfo = {
        .sType = VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO,
        .pNext = nullptr,
        .flags = 0,
        .imageType = VK_IMAGE_TYPE_2D,
        .format = format,
        .extent =
            {
                .width = w,
                .height = h,
                .depth = 1,
            },
        .mipLevels = 1,
        .arrayLayers = 1,
        .samples = samples,
        .tiling = VK_IMAGE_TILING_OPTIMAL,
        .usage = usage,
        .sharingMode = VK_SHARING_MODE_EXCLUSIVE,
        .queueFamilyIndexCount = 0,
        .pQueueFamilyIndices = nullptr,
        .initialLayout = VK_IMAGE_LAYOUT_UNDEFINED,
    };
    return cu_vk_result(vkCreateImage(gContext._device, &createInfo, nullptr, pImage));
}

CuResult create_image_view(
    VkImageView* const pImageView,
    const VkImage image,
    const VkFormat format,
    const VkImageAspectFlags aspectMask)
{
    const VkComponentMapping componentMapping = {
        .r = VK_COMPONENT_SWIZZLE_IDENTITY,
        .g = VK_COMPONENT_SWIZZLE_IDENTITY,
        .b = VK_COMPONENT_SWIZZLE_IDENTITY,
        .a = VK_COMPONENT_SWIZZLE_IDENTITY,
    };
    const VkImageSubresourceRange subresourceRange = {
        .aspectMask = aspectMask,
        .baseMipLevel = 0,
        .levelCount = 1,
        .baseArrayLayer = 0,
        .layerCount = 1,
    };
    const VkImageViewCreateInfo createInfo = {
        .sType = VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO,
        .pNext = nullptr,
        .flags = 0,
        .image = image,
        .viewType = VK_IMAGE_VIEW_TYPE_2D,
        .format = format,
        .components = componentMapping,
        .subresourceRange = subresourceRange,
    };
    return cu_vk_result(vkCreateImageView(gContext._device, &createInfo, nullptr, pImageView));
}

CuResult allocate_command_buffers(
    VkCommandBuffer* const pCommandBuffers,
    const size_t nCommandBuffers)
{
    const VkCommandBufferAllocateInfo allocateInfo = {
        .sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO,
        .pNext = nullptr,
        .commandPool = gContext._commandPool,
        .level = VK_COMMAND_BUFFER_LEVEL_PRIMARY,
        .commandBufferCount = nCommandBuffers,
    };
    return cu_vk_result(vkAllocateCommandBuffers(gContext._device, &allocateInfo, pCommandBuffers));
}

CuResult create_semaphore(
    VkSemaphore* const pSemaphore,
    const VkSemaphoreType type,
    const uint64_t x)
{
    const VkSemaphoreTypeCreateInfo typeCreateInfo = {
        .sType = VK_STRUCTURE_TYPE_SEMAPHORE_TYPE_CREATE_INFO,
        .pNext = nullptr,
        .semaphoreType = type,
        .initialValue = x,
    };
    const VkSemaphoreCreateInfo createInfo = {
        .sType = VK_STRUCTURE_TYPE_SEMAPHORE_CREATE_INFO,
        .pNext = &typeCreateInfo,
        .flags = 0,
    };
    return cu_vk_result(vkCreateSemaphore(gContext._device, &createInfo, nullptr, pSemaphore));
}

CuResult allocate_memory(VkDeviceMemory* const pMemory, const uint64_t size, const uint32_t i)
{
    const VkMemoryAllocateFlagsInfo allocateFlagsInfo = {
        .sType = VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_FLAGS_INFO,
        .pNext = nullptr,
        .flags = VK_MEMORY_ALLOCATE_DEVICE_ADDRESS_BIT,
        .deviceMask = 1,
    };
    const VkMemoryAllocateInfo allocateInfo = {
        .sType = VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO,
        .pNext = &allocateFlagsInfo,
        .allocationSize = size,
        .memoryTypeIndex = i,
    };
    return cu_vk_result(vkAllocateMemory(gContext._device, &allocateInfo, nullptr, pMemory));
}

CuResult create_buffer(
    VkBuffer* const pBuffer,
    CuAllocation* const pAllocation,
    void** const ppData,
    const size_t z,
    const VkBufferUsageFlags usage,
    const CuAllocationMode mode,
    const uint32_t mMemoryTypes)
{
    CuResult result = CU_SUCCESS;

    // Keep the buffer and allocation safe to destroy on failure.
    *pBuffer = VK_NULL_HANDLE;
    *pAllocation = (CuAllocation){};

    const VkBufferCreateInfo bufferCreateInfo = {
        .sType = VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO,
        .pNext = nullptr,
        .flags = 0,
        .size = z,
        .usage = usage,
        .sharingMode = VK_SHARING_MODE_EXCLUSIVE,
        .queueFamilyIndexCount = 0,
        .pQueueFamilyIndices = nullptr,
    };
    VkBuffer buffer = VK_NULL_HANDLE;
    cu_try_catch_vk(vkCreateBuffer(gContext._device, &bufferCreateInfo, nullptr, &buffer));

    VkMemoryRequirements memoryRequirements = {};
    vkGetBufferMemoryRequirements(gContext._device, buffer, &memoryRequirements);

    cu_try_catch(cu_mode_allocate(pAllocation, ppData, mode, &memoryRequirements, mMemoryTypes));

    cu_try_catch_vk(
        vkBindBufferMemory(gContext._device, buffer, pAllocation->_memory, pAllocation->_offset));

    *pBuffer = buffer;

    return CU_SUCCESS;

FAIL:
    vkDestroyBuffer(gContext._device, buffer, nullptr);
    cu_mode_free(pAllocation, mode);
    return result;
}

VkDeviceAddress get_buffer_device_address(const VkBuffer buffer)
{
    const VkBufferDeviceAddressInfo info = {
        .sType = VK_STRUCTURE_TYPE_BUFFER_DEVICE_ADDRESS_INFO,
        .pNext = nullptr,
        .buffer = buffer,
    };
    return vkGetBufferDeviceAddress(gContext._device, &info);
}
