#include "renderer.h"

#include "command_buffer.h"
#include "debug.h"
#include "g_context.h"
#include "result.h"
#include "swapchain.h"
#include "util.h"
#include "vk.h"

#include <stddef.h>
#include <stdint.h>
#include <stdlib.h>
#include <vulkan/vulkan.h>

/**
 * @brief Gets the depth/stencil image aspects to use.
 * @param enableDepth Whether depth testing is enabled.
 * @param enableStencil Whether stencil testing is enabled.
 * @return The depth and/or stencil aspect bits.
 */
static VkImageAspectFlags depth_stencil_aspects(const bool enableDepth, const bool enableStencil)
{
    return (enableDepth ? VK_IMAGE_ASPECT_DEPTH_BIT : 0) |
           (enableStencil ? VK_IMAGE_ASPECT_STENCIL_BIT : 0);
}

/**
 * @brief Creates the renderer's MSAA and depth images, which share a single allocation.
 * @param[in out] pRenderer A pointer to the renderer. Must not be null.
 * @param nMsaaSamples The number of MSAA samples. No MSAA image is created if 1.
 * @param depthStencilFormat The depth/stencil image format, or `VK_FORMAT_UNDEFINED` for none.
 * @param depthStencilAspects The aspects of the depth/stencil image view.
 * @warning Depends on the renderer's swapchain as well as its extent and format to be set.
 * @note On failure, anything already created is released by `renderer_destroy_images`.
 */
CU_NODISCARD_RESULT
static CuResult renderer_create_images(
    CuRenderer* const pRenderer,
    const uint32_t nMsaaSamples,
    const VkFormat depthStencilFormat,
    const VkImageAspectFlags depthStencilAspects)
{
    pRenderer->_msaaImage = VK_NULL_HANDLE;
    pRenderer->_msaaImageView = VK_NULL_HANDLE;
    pRenderer->_depthStencilImage = VK_NULL_HANDLE;
    pRenderer->_depthStencilImageView = VK_NULL_HANDLE;
    pRenderer->_imageMemory = VK_NULL_HANDLE;

    const bool enableMsaa = nMsaaSamples > 1;
    const bool enableDepthStencil = depthStencilFormat != VK_FORMAT_UNDEFINED;
    if (!enableMsaa && !enableDepthStencil) {
        return CU_SUCCESS;
    }

    const VkExtent2D extent = pRenderer->_extent;
    VkDeviceSize size = 0;
    uint32_t mMemoryTypes = UINT32_MAX;

    if (enableMsaa) {
        cu_try(create_image(
            &pRenderer->_msaaImage,
            extent.width,
            extent.height,
            pRenderer->_format,
            nMsaaSamples,
            VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT | VK_IMAGE_USAGE_TRANSIENT_ATTACHMENT_BIT));
        dbg_log_create(pRenderer->_msaaImage);

        VkMemoryRequirements memoryRequirements = {};
        vkGetImageMemoryRequirements(gContext._device, pRenderer->_msaaImage, &memoryRequirements);
        size += memoryRequirements.size;
        mMemoryTypes &= memoryRequirements.memoryTypeBits;
    }

    VkDeviceSize depthOffset = 0;
    if (enableDepthStencil) {
        cu_try(create_image(
            &pRenderer->_depthStencilImage,
            extent.width,
            extent.height,
            depthStencilFormat,
            nMsaaSamples,
            VK_IMAGE_USAGE_DEPTH_STENCIL_ATTACHMENT_BIT | VK_IMAGE_USAGE_TRANSIENT_ATTACHMENT_BIT));
        dbg_log_create(pRenderer->_depthStencilImage);

        VkMemoryRequirements memoryRequirements = {};
        vkGetImageMemoryRequirements(
            gContext._device, pRenderer->_depthStencilImage, &memoryRequirements);
        depthOffset = align_up(size, memoryRequirements.alignment);
        size = depthOffset + memoryRequirements.size;
        mMemoryTypes &= memoryRequirements.memoryTypeBits;
    }

    mMemoryTypes &= gContext._memoryInfo.mDevice;
    if (mMemoryTypes == 0) {
        return cu_error(CU_ERROR_NO_MATCHING_MEMORY_TYPE);
    }

    const uint32_t iMemoryType = __builtin_ctz(mMemoryTypes);
    cu_try(allocate_memory(&pRenderer->_imageMemory, size, iMemoryType));
    dbg_log_create(pRenderer->_imageMemory);

    if (enableMsaa) {
        cu_try_vk(
            vkBindImageMemory(gContext._device, pRenderer->_msaaImage, pRenderer->_imageMemory, 0));

        cu_try(create_image_view(
            &pRenderer->_msaaImageView,
            pRenderer->_msaaImage,
            pRenderer->_format,
            VK_IMAGE_ASPECT_COLOR_BIT));
        dbg_log_create(pRenderer->_msaaImageView);
    }

    if (enableDepthStencil) {
        cu_try_vk(vkBindImageMemory(
            gContext._device, pRenderer->_depthStencilImage, pRenderer->_imageMemory, depthOffset));

        cu_try(create_image_view(
            &pRenderer->_depthStencilImageView,
            pRenderer->_depthStencilImage,
            depthStencilFormat,
            depthStencilAspects));
        dbg_log_create(pRenderer->_depthStencilImageView);
    }

    return CU_SUCCESS;
}

/**
 * @brief Destroys the renderer's MSAA and depth images and their allocation.
 * @param[in out] pRenderer A pointer to the renderer. Must not be null.
 */
static void renderer_destroy_images(CuRenderer* const pRenderer)
{
    vkDestroyImageView(gContext._device, pRenderer->_depthStencilImageView, nullptr);
    dbg_log_destroy(pRenderer->_depthStencilImageView);
    vkDestroyImage(gContext._device, pRenderer->_depthStencilImage, nullptr);
    dbg_log_destroy(pRenderer->_depthStencilImage);
    vkDestroyImageView(gContext._device, pRenderer->_msaaImageView, nullptr);
    dbg_log_destroy(pRenderer->_msaaImageView);
    vkDestroyImage(gContext._device, pRenderer->_msaaImage, nullptr);
    dbg_log_destroy(pRenderer->_msaaImage);
    vkFreeMemory(gContext._device, pRenderer->_imageMemory, nullptr);
    dbg_log_destroy(pRenderer->_imageMemory);
}

/**
 * @brief Creates the renderer's swapchain images.
 * @param[in out] pRenderer A pointer to the renderer. Must not be null.
 */
CU_NODISCARD_RESULT
static CuResult renderer_create_swapchain_images(CuRenderer* const pRenderer)
{
    uint32_t nImages = 0;
    cu_try_vk(vkGetSwapchainImagesKHR(gContext._device, pRenderer->_swapchain, &nImages, nullptr));
    VkImage images[nImages];
    cu_try_vk(vkGetSwapchainImagesKHR(gContext._device, pRenderer->_swapchain, &nImages, images));

    allocate_n(pRenderer->_pSwapchainImages, nImages);
    pRenderer->_nSwapchainImages = nImages;

    for (uint32_t i = 0; i < pRenderer->_nSwapchainImages; i++) {
        CuSwapchainImage* const pSwapchainImage = &pRenderer->_pSwapchainImages[i];
        dbg_log_note("Creating swapchain image object for image #%u (%p)", i, (void*)images[i]);

        cu_try(create_image_view(
            &pSwapchainImage->_imageView,
            images[i],
            pRenderer->_format,
            VK_IMAGE_ASPECT_COLOR_BIT));
        dbg_log_create(pSwapchainImage->_imageView);

        cu_try(create_semaphore(&pSwapchainImage->_renderFinished, VK_SEMAPHORE_TYPE_BINARY, 0));
        dbg_log_create(pSwapchainImage->_renderFinished);

        pSwapchainImage->_image = images[i];
    }

    return CU_SUCCESS;
}

/**
 * @brief Destroys the renderer's swapchain images.
 * @param[in out] pRenderer A pointer to the renderer. Must not be null.
 */
static void renderer_destroy_swapchain_images(CuRenderer* const pRenderer)
{
    for (uint32_t i = 0; i < pRenderer->_nSwapchainImages; i++) {
        const CuSwapchainImage* const pSwapchainImage = &pRenderer->_pSwapchainImages[i];

        vkDestroyImageView(gContext._device, pSwapchainImage->_imageView, nullptr);
        vkDestroySemaphore(gContext._device, pSwapchainImage->_renderFinished, nullptr);
    }

    free(pRenderer->_pSwapchainImages);
}

/**
 * @brief Destroys the renderer's frame in flight objects.
 * @param[in out] pRenderer A pointer to the renderer. Must not be null.
 */
static void renderer_destroy_frames(CuRenderer* const pRenderer)
{
    VkCommandBuffer commandBuffers[pRenderer->_nFramesInFlight];

    for (size_t i = 0; i < pRenderer->_nFramesInFlight; i++) {
        CuFrame* const pFrame = &pRenderer->_pFramesInFlight[i];

        commandBuffers[i] = pFrame->_commandBuffer;
        vkDestroySemaphore(gContext._device, pFrame->_imageAvailable, nullptr);
    }

    if (pRenderer->_nFramesInFlight > 0) {
        vkFreeCommandBuffers(
            gContext._device, gContext._commandPool, pRenderer->_nFramesInFlight, commandBuffers);
    }

    free(pRenderer->_pFramesInFlight);
}

/**
 * @brief Creates the renderer's frame in flight objects.
 * @param[in out] pRenderer A pointer to the renderer. Must not be null.
 * @param n The number of frame in flight objects to create. Must not be 0.
 */
CU_NODISCARD_RESULT
static CuResult renderer_create_frames(CuRenderer* const pRenderer, const uint32_t n)
{
    allocate_n(pRenderer->_pFramesInFlight, n);
    pRenderer->_nFramesInFlight = n;

    CuResult result = CU_SUCCESS;

    VkCommandBuffer commandBuffers[n];
    cu_try_catch(allocate_command_buffers(commandBuffers, n));

    for (size_t i = 0; i < n; i++) {
        CuFrame* const pFrame = &pRenderer->_pFramesInFlight[i];

        cu_try_catch(create_semaphore(&pFrame->_imageAvailable, VK_SEMAPHORE_TYPE_BINARY, 0));
        pFrame->_commandBuffer = commandBuffers[i];
    }

    return CU_SUCCESS;

FAIL:
    renderer_destroy_frames(pRenderer);
    return result;
}

CuResult cu_renderer_create(
    CuRenderer* const pRenderer,
    const CuRendererCreateInfo* const pCreateInfo,
    const CuWindow* const pWindow)
{
    CuResult result = CU_SUCCESS;

    if (pWindow != nullptr) {
        cu_try_catch(create_surface(&pRenderer->_surface, pWindow->_handle));
    } else {
        cu_try_catch(create_headless_surface(&pRenderer->_surface));
    }
    dbg_log_create(pRenderer->_surface);

    CuSwapchainInfo swapchainInfo = {};
    cu_try_catch(create_swapchain(
        &swapchainInfo,
        pCreateInfo->minSwapchainImages,
        pWindow,
        pRenderer->_surface,
        pCreateInfo->preferredPresentMode,
        VK_NULL_HANDLE));
    pRenderer->_swapchain = swapchainInfo._handle;
    pRenderer->_extent = swapchainInfo._extent;
    pRenderer->_format = swapchainInfo._format;

    cu_try_catch(renderer_create_swapchain_images(pRenderer));

    cu_try_catch(renderer_create_frames(pRenderer, pCreateInfo->maxFramesInFlight));

    cu_try_catch(renderer_create_images(
        pRenderer,
        pCreateInfo->nMsaaSamples,
        pCreateInfo->depthStencilFormat,
        depth_stencil_aspects(pCreateInfo->enableDepth, pCreateInfo->enableStencil)));

    cu_try_catch(create_semaphore(&pRenderer->_timelineSemaphore, VK_SEMAPHORE_TYPE_TIMELINE, 0));
    dbg_log_create(pRenderer->_timelineSemaphore);

    pRenderer->_pWindow = pWindow;
    pRenderer->_config = (CuRendererConfig){
        .nSwapchainImages = pCreateInfo->minSwapchainImages,
        .nMsaaSamples = pCreateInfo->nMsaaSamples,
        .preferredPresentMode = pCreateInfo->preferredPresentMode,
        .depthStencilFormat = pCreateInfo->depthStencilFormat,
        .enableDepth = pCreateInfo->enableDepth,
        .enableStencil = pCreateInfo->enableStencil,
    };

    pRenderer->_frameCounter = (uint64_t)pRenderer->_nFramesInFlight - 1;
    pRenderer->_iSwapchainImage = 0;

    return CU_SUCCESS;

FAIL:
    dbg_log_fail(result);
    cu_renderer_destroy(pRenderer);
    return result;
}

void cu_renderer_destroy(CuRenderer* const pRenderer)
{
    if (pRenderer == nullptr) {
        return;
    }

    vkDeviceWaitIdle(gContext._device);

    vkDestroySemaphore(gContext._device, pRenderer->_timelineSemaphore, nullptr);
    dbg_log_destroy(pRenderer->_timelineSemaphore);
    renderer_destroy_frames(pRenderer);
    renderer_destroy_swapchain_images(pRenderer);
    vkDestroySwapchainKHR(gContext._device, pRenderer->_swapchain, nullptr);
    dbg_log_destroy(pRenderer->_swapchain);
    vkDestroySurfaceKHR(gContext._instance, pRenderer->_surface, nullptr);
    dbg_log_destroy(pRenderer->_surface);
    renderer_destroy_images(pRenderer);
}

CuResult cu_renderer_recreate_swapchain(CuRenderer* const pRenderer)
{
    dbg_log_note("Recreating the swapchain %p", (void*)pRenderer->_swapchain);

    CuSwapchainInfo swapchainInfo = {};
    cu_try(create_swapchain(
        &swapchainInfo,
        pRenderer->_config.nSwapchainImages,
        pRenderer->_pWindow,
        pRenderer->_surface,
        pRenderer->_config.preferredPresentMode,
        pRenderer->_swapchain));
    dbg_log_create(swapchainInfo._handle);

    vkQueueWaitIdle(gContext._queue);
    vkDestroySwapchainKHR(gContext._device, pRenderer->_swapchain, nullptr);
    dbg_log_destroy(pRenderer->_swapchain);
    renderer_destroy_swapchain_images(pRenderer);

    pRenderer->_swapchain = swapchainInfo._handle;
    pRenderer->_format = swapchainInfo._format;
    pRenderer->_extent = swapchainInfo._extent;

    cu_try(renderer_create_swapchain_images(pRenderer));

    renderer_destroy_images(pRenderer);
    cu_try(renderer_create_images(
        pRenderer,
        pRenderer->_config.nMsaaSamples,
        pRenderer->_config.depthStencilFormat,
        depth_stencil_aspects(pRenderer->_config.enableDepth, pRenderer->_config.enableStencil)));

    return CU_SUCCESS;
}

CuResult cu_renderer_begin_frame(CuRenderer* const pRenderer, VkCommandBuffer* const pCommandBuffer)
{
    const CuFrame* const pFrame = cu_renderer_get_current_frame(pRenderer);

    // Wait for the image to be available.
    const uint64_t waitValue = pRenderer->_frameCounter + 1 - pRenderer->_nFramesInFlight;
    const VkSemaphoreWaitInfo waitInfo = {
        .sType = VK_STRUCTURE_TYPE_SEMAPHORE_WAIT_INFO,
        .pNext = nullptr,
        .flags = 0,
        .semaphoreCount = 1,
        .pSemaphores = &pRenderer->_timelineSemaphore,
        .pValues = &waitValue,
    };
    cu_try_vk(vkWaitSemaphores(gContext._device, &waitInfo, TIMEOUT_NANOS));

    // Get the next target swapchain image's index.
    const VkResult acquireResult = vkAcquireNextImageKHR(
        gContext._device,
        pRenderer->_swapchain,
        TIMEOUT_NANOS,
        pFrame->_imageAvailable,
        VK_NULL_HANDLE,
        &pRenderer->_iSwapchainImage);
    if (acquireResult == VK_ERROR_OUT_OF_DATE_KHR) {
        *pCommandBuffer = VK_NULL_HANDLE;
        return cu_renderer_recreate_swapchain(pRenderer);
    } else if (acquireResult != VK_SUCCESS && acquireResult != VK_SUBOPTIMAL_KHR) {
        return cu_vk_error(acquireResult);
    }

    // Begin the frame's command buffer.
    const VkCommandBufferBeginInfo beginInfo = {
        .sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO,
        .pNext = nullptr,
        .flags = 0,
        .pInheritanceInfo = nullptr,
    };
    cu_try_vk(vkBeginCommandBuffer(pFrame->_commandBuffer, &beginInfo));

    *pCommandBuffer = pFrame->_commandBuffer;
    return CU_SUCCESS;
}

CuResult cu_renderer_submit_frame(CuRenderer* const pRenderer)
{
    const CuFrame* const pFrame = cu_renderer_get_current_frame(pRenderer);

    // End the frame's command buffer.
    cu_try_vk(vkEndCommandBuffer(pFrame->_commandBuffer));

    CuSwapchainImage* const pSwapchainImage =
        &pRenderer->_pSwapchainImages[pRenderer->_iSwapchainImage];

    // Submit the command buffer.
    const VkSemaphoreSubmitInfoKHR semaphoreSubmitInfo = {
        .sType = VK_STRUCTURE_TYPE_SEMAPHORE_SUBMIT_INFO,
        .pNext = nullptr,
        .semaphore = pFrame->_imageAvailable,
        .value = 0,
        .stageMask = VK_PIPELINE_STAGE_2_COLOR_ATTACHMENT_OUTPUT_BIT,
        .deviceIndex = 0,
    };
    const VkCommandBufferSubmitInfo commandBufferSubmitInfo = {
        .sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_SUBMIT_INFO,
        .pNext = nullptr,
        .commandBuffer = pFrame->_commandBuffer,
        .deviceMask = 1,
    };
    const VkSemaphoreSubmitInfo signalSemaphoreInfos[2] = {
        {
            .sType = VK_STRUCTURE_TYPE_SEMAPHORE_SUBMIT_INFO,
            .pNext = nullptr,
            .semaphore = pSwapchainImage->_renderFinished,
            .value = 0,
            .stageMask = VK_PIPELINE_STAGE_2_BOTTOM_OF_PIPE_BIT,
            .deviceIndex = 0,
        },
        {
            .sType = VK_STRUCTURE_TYPE_SEMAPHORE_SUBMIT_INFO,
            .pNext = nullptr,
            .semaphore = pRenderer->_timelineSemaphore,
            .value = pRenderer->_frameCounter + 1,
            .stageMask = VK_PIPELINE_STAGE_2_BOTTOM_OF_PIPE_BIT,
            .deviceIndex = 0,
        },
    };
    const VkSubmitInfo2 submitInfo = {
        .sType = VK_STRUCTURE_TYPE_SUBMIT_INFO_2,
        .pNext = nullptr,
        .flags = 0,
        .waitSemaphoreInfoCount = 1,
        .pWaitSemaphoreInfos = &semaphoreSubmitInfo,
        .commandBufferInfoCount = 1,
        .pCommandBufferInfos = &commandBufferSubmitInfo,
        .signalSemaphoreInfoCount = 2,
        .pSignalSemaphoreInfos = signalSemaphoreInfos,
    };
    cu_try_vk(vkQueueSubmit2(gContext._queue, 1, &submitInfo, VK_NULL_HANDLE));
    pRenderer->_frameCounter += 1;

    // Submit presentation.
    const VkPresentInfoKHR presentInfo = {
        .sType = VK_STRUCTURE_TYPE_PRESENT_INFO_KHR,
        .pNext = nullptr,
        .waitSemaphoreCount = 1,
        .pWaitSemaphores = &pSwapchainImage->_renderFinished,
        .swapchainCount = 1,
        .pSwapchains = &pRenderer->_swapchain,
        .pImageIndices = &pRenderer->_iSwapchainImage,
        .pResults = nullptr,
    };
    const VkResult presentResult = vkQueuePresentKHR(gContext._queue, &presentInfo);
    if (presentResult == VK_ERROR_OUT_OF_DATE_KHR || presentResult == VK_SUBOPTIMAL_KHR) {
        cu_try(cu_renderer_recreate_swapchain(pRenderer));
    } else if (presentResult != VK_SUCCESS) {
        return cu_vk_error(presentResult);
    }

    return CU_SUCCESS;
}

void cu_renderer_start_rendering(
    const CuRenderer* const pRenderer,
    const VkCommandBuffer commandBuffer)
{
    // Set the viewport and scissor.
    const VkRect2D area = {
        .offset =
            {
                .x = 0,
                .y = 0,
            },
        .extent = pRenderer->_extent,
    };
    const VkViewport viewport = {
        .x = 0.0F,
        .y = (float)area.extent.height,
        .width = (float)area.extent.width,
        .height = -(float)area.extent.height,
        .minDepth = 0.0F,
        .maxDepth = 1.0F,
    };
    vkCmdSetViewport(commandBuffer, 0, 1, &viewport);
    vkCmdSetScissor(commandBuffer, 0, 1, &area);

    // Convert image for rendering.
    const VkImageSubresourceRange subresourceRange = {
        .aspectMask = VK_IMAGE_ASPECT_COLOR_BIT,
        .baseMipLevel = 0,
        .levelCount = 1,
        .baseArrayLayer = 0,
        .layerCount = 1,
    };
    CuSwapchainImage* const pSwapchainImage =
        &pRenderer->_pSwapchainImages[pRenderer->_iSwapchainImage];
    const VkImageMemoryBarrier2 imageBarrier = {
        .sType = VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER_2,
        .pNext = nullptr,
        .srcStageMask = VK_PIPELINE_STAGE_2_COLOR_ATTACHMENT_OUTPUT_BIT,
        .srcAccessMask = VK_ACCESS_2_NONE,
        .dstStageMask = VK_PIPELINE_STAGE_2_COLOR_ATTACHMENT_OUTPUT_BIT,
        .dstAccessMask = VK_ACCESS_2_COLOR_ATTACHMENT_WRITE_BIT,
        .oldLayout = VK_IMAGE_LAYOUT_UNDEFINED,
        .newLayout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL,
        .srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED,
        .dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED,
        .image = pSwapchainImage->_image,
        .subresourceRange = subresourceRange,
    };
    const VkDependencyInfo dependencyInfo = {
        .sType = VK_STRUCTURE_TYPE_DEPENDENCY_INFO,
        .pNext = nullptr,
        .dependencyFlags = 0,
        .memoryBarrierCount = 0,
        .pMemoryBarriers = nullptr,
        .bufferMemoryBarrierCount = 0,
        .pBufferMemoryBarriers = nullptr,
        .imageMemoryBarrierCount = 1,
        .pImageMemoryBarriers = &imageBarrier,
    };
    vkCmdPipelineBarrier2(commandBuffer, &dependencyInfo);

    // Convert MSAA image if active.
    const bool msaaActive = pRenderer->_msaaImage != VK_NULL_HANDLE;
    if (msaaActive) {
        cu_cmd_image_barrier(
            commandBuffer,
            pRenderer->_msaaImage,
            VK_IMAGE_ASPECT_COLOR_BIT,
            VK_PIPELINE_STAGE_2_COLOR_ATTACHMENT_OUTPUT_BIT,
            VK_ACCESS_2_COLOR_ATTACHMENT_WRITE_BIT,
            VK_PIPELINE_STAGE_2_COLOR_ATTACHMENT_OUTPUT_BIT,
            VK_ACCESS_2_COLOR_ATTACHMENT_WRITE_BIT,
            VK_IMAGE_LAYOUT_UNDEFINED,
            VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL);
    }

    // Convert depth/stencil image if active.
    const bool depthStencilActive =
        pRenderer->_config.enableDepth || pRenderer->_config.enableStencil;
    if (depthStencilActive) {
        const VkPipelineStageFlags2 depthStages = VK_PIPELINE_STAGE_2_EARLY_FRAGMENT_TESTS_BIT |
                                                  VK_PIPELINE_STAGE_2_LATE_FRAGMENT_TESTS_BIT;
        cu_cmd_image_barrier(
            commandBuffer,
            pRenderer->_depthStencilImage,
            depth_stencil_aspects(pRenderer->_config.enableDepth, pRenderer->_config.enableStencil),
            depthStages,
            VK_ACCESS_2_DEPTH_STENCIL_ATTACHMENT_WRITE_BIT,
            depthStages,
            VK_ACCESS_2_DEPTH_STENCIL_ATTACHMENT_READ_BIT |
                VK_ACCESS_2_DEPTH_STENCIL_ATTACHMENT_WRITE_BIT,
            VK_IMAGE_LAYOUT_UNDEFINED,
            VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL);
    }

    // Begin rendering.
    const VkClearValue colorClearValue = {
        .color.float32 = {0.0F, 0.0F, 0.0F, 1.0F},
    };
    const VkClearValue depthStencilClearValue = {
        .depthStencil =
            {
                .depth = 1.0f,
                .stencil = 0,
            },
    };
    const VkImageView imageView =
        msaaActive ? pRenderer->_msaaImageView : pSwapchainImage->_imageView;
    const VkResolveModeFlagBits resolveMode =
        msaaActive ? VK_RESOLVE_MODE_AVERAGE_BIT : VK_RESOLVE_MODE_NONE;
    const VkImageView resolveImageView = msaaActive ? pSwapchainImage->_imageView : VK_NULL_HANDLE;
    const VkAttachmentStoreOp storeOp =
        msaaActive ? VK_ATTACHMENT_STORE_OP_DONT_CARE : VK_ATTACHMENT_STORE_OP_STORE;
    const VkRenderingAttachmentInfo colorAttachment = {
        .sType = VK_STRUCTURE_TYPE_RENDERING_ATTACHMENT_INFO,
        .pNext = nullptr,
        .imageView = imageView,
        .imageLayout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL,
        .resolveMode = resolveMode,
        .resolveImageView = resolveImageView,
        .resolveImageLayout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL,
        .loadOp = VK_ATTACHMENT_LOAD_OP_CLEAR,
        .storeOp = storeOp,
        .clearValue = colorClearValue,
    };
    const VkRenderingAttachmentInfo depthStencilAttachment = {
        .sType = VK_STRUCTURE_TYPE_RENDERING_ATTACHMENT_INFO,
        .pNext = nullptr,
        .imageView = pRenderer->_depthStencilImageView,
        .imageLayout = VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL,
        .resolveMode = VK_RESOLVE_MODE_NONE,
        .resolveImageView = VK_NULL_HANDLE,
        .resolveImageLayout = VK_IMAGE_LAYOUT_UNDEFINED,
        .loadOp = VK_ATTACHMENT_LOAD_OP_CLEAR,
        .storeOp = VK_ATTACHMENT_STORE_OP_DONT_CARE,
        .clearValue = depthStencilClearValue,
    };
    const VkRenderingInfo renderingInfo = {
        .sType = VK_STRUCTURE_TYPE_RENDERING_INFO,
        .pNext = nullptr,
        .flags = 0,
        .renderArea = area,
        .layerCount = 1,
        .viewMask = 0,
        .colorAttachmentCount = 1,
        .pColorAttachments = &colorAttachment,
        .pDepthAttachment = pRenderer->_config.enableDepth ? &depthStencilAttachment : nullptr,
        .pStencilAttachment = pRenderer->_config.enableStencil ? &depthStencilAttachment : nullptr,
    };
    vkCmdBeginRendering(commandBuffer, &renderingInfo);
}

void cu_renderer_end_rendering(
    const CuRenderer* const pRenderer,
    const VkCommandBuffer commandBuffer)
{
    // End the render.
    vkCmdEndRendering(commandBuffer);

    // Convert the swapchain image to presentable.
    const VkImageSubresourceRange subresourceRange = {
        .aspectMask = VK_IMAGE_ASPECT_COLOR_BIT,
        .baseMipLevel = 0,
        .levelCount = 1,
        .baseArrayLayer = 0,
        .layerCount = 1,
    };
    const VkImageMemoryBarrier2 imageBarrier = {
        .sType = VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER_2,
        .pNext = nullptr,
        .srcStageMask = VK_PIPELINE_STAGE_2_COLOR_ATTACHMENT_OUTPUT_BIT,
        .srcAccessMask = VK_ACCESS_2_COLOR_ATTACHMENT_WRITE_BIT,
        .dstStageMask = VK_PIPELINE_STAGE_2_NONE,
        .dstAccessMask = VK_ACCESS_2_NONE,
        .oldLayout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL,
        .newLayout = VK_IMAGE_LAYOUT_PRESENT_SRC_KHR,
        .srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED,
        .dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED,
        .image = pRenderer->_pSwapchainImages[pRenderer->_iSwapchainImage]._image,
        .subresourceRange = subresourceRange,
    };
    const VkDependencyInfo dependencyInfo = {
        .sType = VK_STRUCTURE_TYPE_DEPENDENCY_INFO,
        .pNext = nullptr,
        .dependencyFlags = 0,
        .memoryBarrierCount = 0,
        .pMemoryBarriers = nullptr,
        .bufferMemoryBarrierCount = 0,
        .pBufferMemoryBarriers = nullptr,
        .imageMemoryBarrierCount = 1,
        .pImageMemoryBarriers = &imageBarrier,
    };
    vkCmdPipelineBarrier2(commandBuffer, &dependencyInfo);
}
