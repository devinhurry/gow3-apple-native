// SPDX-License-Identifier: GPL-2.0-or-later
// Reuse the game's renderer up to its final color pass. The image is shared
// with Metal 4, never presented through a second drawable or copied by the CPU.
#import <Metal/Metal.h>
#include "common/assert.h"
#include "sdl_window.h"
#include "video_core/renderer_vulkan/vk_instance.h"
#include "video_core/renderer_vulkan/vk_scheduler.h"
#include "video_core/renderer_vulkan/vk_swapchain.h"
#include <vk_mem_alloc.h>
#include <vulkan/vulkan_metal.h>

extern "C" int g3_present_metal(void* texture);

namespace Vulkan {
struct Swapchain::MobileImages {
    VmaAllocation backing[3]{};
    id<MTLTexture> textures[3]{};
    vk::Fence completed;
};

Swapchain::Swapchain(const Instance& device, const Frontend::WindowSDL& screen)
    : instance(device), window(screen) {
    surface_format = vk::SurfaceFormatKHR{vk::Format::eB8G8R8A8Unorm, vk::ColorSpaceKHR::eSrgbNonlinear};
    Create(window.GetWidth(),window.GetHeight());
}

Swapchain::~Swapchain() { Destroy(); }

void Swapchain::Create(u32 w, u32 h) {
    const auto device = instance.GetDevice();
    const auto exportObjects = reinterpret_cast<PFN_vkExportMetalObjectsEXT>(
        VULKAN_HPP_DEFAULT_DISPATCHER.vkGetDeviceProcAddr(device, "vkExportMetalObjectsEXT"));
    ASSERT_MSG(exportObjects, "Missing Metal texture interop");
    mobile = new MobileImages{};
    width = w;
    height = h;
    extent = vk::Extent2D{w,h};
    image_count = 3;
    images.resize(image_count);
    images_view.resize(image_count);
    image_acquired.resize(image_count);
    present_ready.resize(image_count);
    frame_index = image_index = 0;
    needs_recreation = false;
    auto [status, fence] = device.createFence({});
    ASSERT(status == vk::Result::eSuccess);
    mobile->completed = fence;
    for (unsigned i = 0; i < image_count; ++i) {
        const VkExportMetalObjectCreateInfoEXT share{
            .sType = VK_STRUCTURE_TYPE_EXPORT_METAL_OBJECT_CREATE_INFO_EXT,
            .exportObjectType = VK_EXPORT_METAL_OBJECT_TYPE_METAL_TEXTURE_BIT_EXT};
        const VkImageCreateInfo info{
            .sType = VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO, .pNext = &share,
            .imageType = VK_IMAGE_TYPE_2D, .format = VK_FORMAT_B8G8R8A8_UNORM,
            .extent = {w,h,1}, .mipLevels = 1, .arrayLayers = 1, .samples = VK_SAMPLE_COUNT_1_BIT,
            .tiling = VK_IMAGE_TILING_OPTIMAL,
            .usage = VK_IMAGE_USAGE_TRANSFER_DST_BIT | VK_IMAGE_USAGE_TRANSFER_SRC_BIT |
                     VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT | VK_IMAGE_USAGE_SAMPLED_BIT};
        const VmaAllocationCreateInfo alloc{.usage = VMA_MEMORY_USAGE_AUTO_PREFER_DEVICE};
        VkImage image{};
        auto result = vmaCreateImage(instance.GetAllocator(),&info,&alloc,&image,&mobile->backing[i],nullptr);
        ASSERT_MSG(result == VK_SUCCESS, "Mobile presentation image allocation failed: {}", int(result));
        images[i] = image;
        const vk::ImageViewCreateInfo view{.image = images[i], .viewType = vk::ImageViewType::e2D,
            .format = surface_format.format, .subresourceRange = {vk::ImageAspectFlagBits::eColor,0,1,0,1}};
        auto [viewStatus, handle] = device.createImageView(view);
        ASSERT(viewStatus == vk::Result::eSuccess);
        images_view[i] = handle;
        VkExportMetalTextureInfoEXT texture{VK_STRUCTURE_TYPE_EXPORT_METAL_TEXTURE_INFO_EXT};
        texture.image = image;
        texture.plane = VK_IMAGE_ASPECT_PLANE_0_BIT;
        VkExportMetalObjectsInfoEXT objects{VK_STRUCTURE_TYPE_EXPORT_METAL_OBJECTS_INFO_EXT};
        objects.pNext = &texture;
        exportObjects(device,&objects);
        mobile->textures[i] = texture.mtlTexture;
        ASSERT_MSG(mobile->textures[i] != nil, "Cannot export mobile color target");
        for (auto* slot : {&image_acquired[i], &present_ready[i]}) {
            auto [semStatus, semaphore] = device.createSemaphore({});
            ASSERT(semStatus == vk::Result::eSuccess);
            *slot = semaphore;
        }
    }
}

void Swapchain::Destroy() {
    const auto device = instance.GetDevice();
    for (unsigned i = 0; i < image_count; ++i) {
        device.destroySemaphore(image_acquired[i]);
        device.destroySemaphore(present_ready[i]);
        device.destroyImageView(images_view[i]);
        mobile->textures[i] = nil;
        vmaDestroyImage(instance.GetAllocator(), images[i], mobile->backing[i]);
    }
    device.destroyFence(mobile->completed);
    delete mobile;
    mobile = nullptr;
}

void Swapchain::Recreate(u32 w, u32 h) {
    const auto idle = instance.GetDevice().waitIdle();
    ASSERT(idle == vk::Result::eSuccess);
    Destroy();
    Create(w,h);
}

bool Swapchain::AcquireNextImage() {
    image_index = frame_index;
    const vk::SubmitInfo acquire{.signalSemaphoreCount = 1, .pSignalSemaphores = &image_acquired[image_index]};
    std::scoped_lock lock{Scheduler::submit_mutex};
    const auto result = instance.GetPresentQueue().submit(acquire);
    ASSERT_MSG(result == vk::Result::eSuccess,"Mobile image acquire failed: {}",vk::to_string(result));
    return result == vk::Result::eSuccess;
}

// Serialize queue access only. Other GPU work can be submitted while the
// final pass and Metal feedback complete before the image returns to the ring.
bool Swapchain::Present(bool generated) {
    ASSERT(!generated);
    const auto device = instance.GetDevice();
    const vk::PipelineStageFlags stage = vk::PipelineStageFlagBits::eAllCommands;
    const vk::SubmitInfo ready{.waitSemaphoreCount = 1, .pWaitSemaphores = &present_ready[image_index],
                                .pWaitDstStageMask = &stage};
    vk::Result result;
    {
        std::scoped_lock lock{Scheduler::submit_mutex};
        result = instance.GetPresentQueue().submit(ready,mobile->completed);
    }
    if (result == vk::Result::eSuccess)
        result = device.waitForFences(mobile->completed, true, 30000000000ull);
    if (result == vk::Result::eSuccess) result = device.resetFences(mobile->completed);
    ASSERT_MSG(result == vk::Result::eSuccess,"Mobile frame fence failed: {}",vk::to_string(result));
    if (result != vk::Result::eSuccess) return false;
    @autoreleasepool {
        if (!g3_present_metal((__bridge void*)mobile->textures[image_index])) return false;
    }
    frame_index = (frame_index + 1) % image_count;
    return true;
}

// UIKit drives the refresh cadence. The mobile profile is fixed SDR.
void Swapchain::UpdateVsync() {}
void Swapchain::SetHDR(bool enabled) { ASSERT_MSG(!enabled,"HDR is unavailable in the SDR mobile profile"); }
} // namespace Vulkan
