// The Switch vk::Context: NVK (mesa-switch, linked loaderless) on the default nwindow through VK_NN_vi_surface.
//
// The Android context is built around SDL's window, an ImGui pass and a multi-slot mailbox composited by the main
// thread. The Switch front end has none of those: the game's render thread publishes a finished guest frame into a
// mailbox image (vk_backend.cpp) and then calls EndPublishSlot on the same thread, which here waits for the copy,
// blits the image over the swapchain image and presents. Correctness first: one frame in flight, no ImGui, no
// upscaler shaders; the blit already scales the guest frame to the panel.
#include "vk_context.h"

#include <switch.h>
#include <vulkan/vulkan.h>
#include <vulkan/vulkan_vi.h>

#include <algorithm>
#include <chrono>
#include <cstdio>
#include <cstring>
#include <thread>

#include "core/log.h"
#include "switch_platform.h"

namespace vk {

namespace {
Context* g_active = nullptr;

constexpr VkFormat kMailboxFormat = VK_FORMAT_R8G8B8A8_UNORM;

// One present at a time and vkDeviceWaitIdle before each acquire, so two reusable binary semaphores suffice: the
// swapped-out image's release fence arrives through g_image_available, the blit announces itself with g_render_done.
VkSemaphore g_render_done = VK_NULL_HANDLE;
VkSemaphore g_image_available = VK_NULL_HANDLE;

VkImageMemoryBarrier ColorBarrier(VkImage image, VkImageLayout from, VkImageLayout to, VkAccessFlags src_access,
                                  VkAccessFlags dst_access) {
    VkImageMemoryBarrier b{};
    b.sType = VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER;
    b.srcAccessMask = src_access;
    b.dstAccessMask = dst_access;
    b.oldLayout = from;
    b.newLayout = to;
    b.srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
    b.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
    b.image = image;
    b.subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1};
    return b;
}

void DestroyMailboxImage(VkDevice device, MailboxFrame& m) {
    if (m.view) vkDestroyImageView(device, m.view, nullptr);
    if (m.image) vkDestroyImage(device, m.image, nullptr);
    if (m.mem) vkFreeMemory(device, m.mem, nullptr);
    m = MailboxFrame{};
}
}  // namespace

Context* ActiveContext() { return g_active; }

bool Context::Init(SDL_Window*, const std::filesystem::path& cache_dir) {
    cache_dir_ = cache_dir;
    g_active = this;
    std::error_code ec;
    std::filesystem::create_directories(cache_dir_, ec);

    VkApplicationInfo app{};
    app.sType = VK_STRUCTURE_TYPE_APPLICATION_INFO;
    app.pApplicationName = "scarface-nx";
    app.applicationVersion = 1;
    app.pEngineName = "littlerecomp";
    app.apiVersion = VK_API_VERSION_1_1;

    const char* instance_exts[] = {"VK_KHR_surface", "VK_NN_vi_surface"};
    VkInstanceCreateInfo ici{};
    ici.sType = VK_STRUCTURE_TYPE_INSTANCE_CREATE_INFO;
    ici.pApplicationInfo = &app;
    ici.enabledExtensionCount = 2;
    ici.ppEnabledExtensionNames = instance_exts;
    VkResult rc = vkCreateInstance(&ici, nullptr, &instance_);
    if (rc != VK_SUCCESS) {
        LOGE("vk: vkCreateInstance failed: %d (is NVK in this NRO?)", int(rc));
        return false;
    }
    port::Breadcrumb("vk instance");

    VkViSurfaceCreateInfoNN sci{};
    sci.sType = VK_STRUCTURE_TYPE_VI_SURFACE_CREATE_INFO_NN;
    sci.window = nwindowGetDefault();
    rc = vkCreateViSurfaceNN(instance_, &sci, nullptr, &surface_);
    if (rc != VK_SUCCESS) {
        LOGE("vk: vkCreateViSurfaceNN failed: %d", int(rc));
        return false;
    }

    uint32_t count = 0;
    vkEnumeratePhysicalDevices(instance_, &count, nullptr);
    if (count == 0) {
        LOGE("vk: NVK exposed no physical device");
        return false;
    }
    std::vector<VkPhysicalDevice> devices(count);
    vkEnumeratePhysicalDevices(instance_, &count, devices.data());
    physical_ = devices[0];

    VkPhysicalDeviceProperties props{};
    vkGetPhysicalDeviceProperties(physical_, &props);
    gpu_name_ = props.deviceName;
    vk_version_ = std::to_string(VK_API_VERSION_MAJOR(props.apiVersion)) + "." +
                  std::to_string(VK_API_VERSION_MINOR(props.apiVersion)) + "." +
                  std::to_string(VK_API_VERSION_PATCH(props.apiVersion));
    point_size_max_ = props.limits.pointSizeRange[1];
    min_ubo_align_ = props.limits.minUniformBufferOffsetAlignment;
    vkGetPhysicalDeviceMemoryProperties(physical_, &mem_props_);
    port::Breadcrumb("vk physical device");

    VkPhysicalDeviceFeatures features{};
    vkGetPhysicalDeviceFeatures(physical_, &features);
    has_bc_ = features.textureCompressionBC;
    has_aniso_ = features.samplerAnisotropy;
    max_aniso_ = props.limits.maxSamplerAnisotropy;
    has_wireframe_ = features.fillModeNonSolid;
    has_precise_occlusion_ = features.occlusionQueryPrecise;
    has_lazy_memory_ = false;
    has_timeline_sem_ = false;

    uint32_t family_count = 0;
    vkGetPhysicalDeviceQueueFamilyProperties(physical_, &family_count, nullptr);
    std::vector<VkQueueFamilyProperties> families(family_count);
    vkGetPhysicalDeviceQueueFamilyProperties(physical_, &family_count, families.data());
    queue_family_ = ~0u;
    for (uint32_t i = 0; i < family_count; i++) {
        if (!(families[i].queueFlags & VK_QUEUE_GRAPHICS_BIT)) continue;
        VkBool32 present = VK_FALSE;
        vkGetPhysicalDeviceSurfaceSupportKHR(physical_, i, surface_, &present);
        if (present) {
            queue_family_ = i;
            break;
        }
        if (queue_family_ == ~0u) queue_family_ = i;
    }
    if (queue_family_ == ~0u) {
        LOGE("vk: no graphics queue family");
        return false;
    }

    float priority = 1.0f;
    VkDeviceQueueCreateInfo qci{};
    qci.sType = VK_STRUCTURE_TYPE_DEVICE_QUEUE_CREATE_INFO;
    qci.queueFamilyIndex = queue_family_;
    qci.queueCount = 1;
    qci.pQueuePriorities = &priority;

    VkPhysicalDeviceFeatures want{};
    want.samplerAnisotropy = has_aniso_ ? VK_TRUE : VK_FALSE;
    want.fillModeNonSolid = has_wireframe_ ? VK_TRUE : VK_FALSE;
    want.textureCompressionBC = has_bc_ ? VK_TRUE : VK_FALSE;
    // The shared D3D8 backend assumes these whenever the device offers them (the Android context enables the same
    // set): depth bias clamping, per-render-target blending and precise occlusion queries.
    want.depthBiasClamp = features.depthBiasClamp;
    want.independentBlend = features.independentBlend;
    want.occlusionQueryPrecise = features.occlusionQueryPrecise;

    const char* device_exts[] = {"VK_KHR_swapchain"};
    VkDeviceCreateInfo dci{};
    dci.sType = VK_STRUCTURE_TYPE_DEVICE_CREATE_INFO;
    dci.queueCreateInfoCount = 1;
    dci.pQueueCreateInfos = &qci;
    dci.enabledExtensionCount = 1;
    dci.ppEnabledExtensionNames = device_exts;
    dci.pEnabledFeatures = &want;
    rc = vkCreateDevice(physical_, &dci, nullptr, &device_);
    if (rc != VK_SUCCESS) {
        LOGE("vk: vkCreateDevice failed: %d", int(rc));
        return false;
    }
    vkGetDeviceQueue(device_, queue_family_, 0, &queue_);
    port::Breadcrumb("vk device");

    if (!CreateSwapchain()) return false;
    port::Breadcrumb("vk swapchain");
    if (!CreateFrameSync()) return false;
    port::Breadcrumb("vk sync");

    LoadPipelineCache();
    if (!shader_cache_.Init(device_, cache_dir_ / "shaders.cache")) {
        LOGW("vk: shader cache could not be opened; compiling every shader each run");
    }
    LOGI("vk: %s, Vulkan %s, swapchain %ux%u format %d, mailbox format %d", gpu_name_.c_str(), vk_version_.c_str(),
         extent_.width, extent_.height, int(swap_format_), int(kMailboxFormat));
    return true;
}

void Context::Shutdown() {
    StopCacheWriter();
    if (device_ != VK_NULL_HANDLE) vkDeviceWaitIdle(device_);
    SaveCaches();
    shader_cache_.Shutdown();
    DestroyMailbox();
    DestroyFrameSync();
    DestroySwapchain();
    if (pipeline_cache_) vkDestroyPipelineCache(device_, pipeline_cache_, nullptr);
    pipeline_cache_ = VK_NULL_HANDLE;
    if (device_) vkDestroyDevice(device_, nullptr);
    device_ = VK_NULL_HANDLE;
    if (surface_) vkDestroySurfaceKHR(instance_, surface_, nullptr);
    surface_ = VK_NULL_HANDLE;
    if (instance_) vkDestroyInstance(instance_, nullptr);
    instance_ = VK_NULL_HANDLE;
    g_active = nullptr;
}

bool Context::Suspend() {
    suspended_ = true;
    return true;
}

bool Context::Resume(SDL_Window*) {
    suspended_ = false;
    resume_pending_ = false;
    return true;
}

void Context::NotifyResized() { needs_recreate_ = true; }

bool Context::RenderFrame(const std::function<void()>&, bool) { return !suspended_; }

void Context::WaitIdle() {
    if (device_ != VK_NULL_HANDLE) vkDeviceWaitIdle(device_);
}

int Context::BeginPublishSlot(uint32_t width, uint32_t height, MailboxFrame*& out_slot) {
    out_slot = nullptr;
    if (device_ == VK_NULL_HANDLE || !width || !height) return -1;
    std::lock_guard<std::mutex> lock(mailbox_mutex_);

    int chosen = -1;
    for (int i = 0; i < kMailboxSlots; ++i) {
        if (i == latest_slot_) continue;  // it may still be on screen
        chosen = i;
        break;
    }
    if (chosen < 0) chosen = (latest_slot_ + 1) % kMailboxSlots;

    MailboxFrame& m = mailbox_[size_t(chosen)];
    if (m.image == VK_NULL_HANDLE || m.width != width || m.height != height) {
        DestroyMailboxImage(device_, m);
        VkImageCreateInfo ici{};
        ici.sType = VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO;
        ici.imageType = VK_IMAGE_TYPE_2D;
        ici.format = kMailboxFormat;
        ici.extent = {width, height, 1};
        ici.mipLevels = 1;
        ici.arrayLayers = 1;
        ici.samples = VK_SAMPLE_COUNT_1_BIT;
        ici.tiling = VK_IMAGE_TILING_OPTIMAL;
        ici.usage = VK_IMAGE_USAGE_TRANSFER_DST_BIT | VK_IMAGE_USAGE_TRANSFER_SRC_BIT | VK_IMAGE_USAGE_SAMPLED_BIT;
        ici.sharingMode = VK_SHARING_MODE_EXCLUSIVE;
        ici.initialLayout = VK_IMAGE_LAYOUT_UNDEFINED;
        if (vkCreateImage(device_, &ici, nullptr, &m.image) != VK_SUCCESS) {
            LOGE("vk: mailbox image %ux%u failed", width, height);
            m = MailboxFrame{};
            return -1;
        }
        VkMemoryRequirements req{};
        vkGetImageMemoryRequirements(device_, m.image, &req);
        VkMemoryAllocateInfo mai{};
        mai.sType = VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO;
        mai.allocationSize = req.size;
        mai.memoryTypeIndex = FindMemoryType(req.memoryTypeBits, VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT);
        if (vkAllocateMemory(device_, &mai, nullptr, &m.mem) != VK_SUCCESS ||
            vkBindImageMemory(device_, m.image, m.mem, 0) != VK_SUCCESS) {
            LOGE("vk: mailbox memory %ux%u failed", width, height);
            DestroyMailboxImage(device_, m);
            return -1;
        }
        VkImageViewCreateInfo vci{};
        vci.sType = VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO;
        vci.image = m.image;
        vci.viewType = VK_IMAGE_VIEW_TYPE_2D;
        vci.format = kMailboxFormat;
        vci.subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1};
        if (vkCreateImageView(device_, &vci, nullptr, &m.view) != VK_SUCCESS) {
            DestroyMailboxImage(device_, m);
            return -1;
        }
        m.width = width;
        m.height = height;
    }
    m.generation = latest_gen_;
    writing_slot_ = chosen;
    out_slot = &m;
    return chosen;
}

void Context::EndPublishSlot(int slot, bool, uint64_t generation) {
    if (slot < 0 || slot >= kMailboxSlots || device_ == VK_NULL_HANDLE || queue_ == VK_NULL_HANDLE) return;
    MailboxFrame* mb = nullptr;
    {
        std::lock_guard<std::mutex> lock(mailbox_mutex_);
        latest_slot_ = slot;
        latest_gen_ = generation;
        writing_slot_ = -1;
        mb = &mailbox_[size_t(slot)];
    }
    if (!mb->image || !swapchain_) return;

    std::lock_guard<std::mutex> queue_lock(queue_mutex_);
    // The backend submitted the copy into the mailbox image just before this call; idle also means the previous
    // present has completed, so the swapchain image can be acquired without extra semaphores.
    vkDeviceWaitIdle(device_);
    if (needs_recreate_ && !RecreateSwapchain()) return;

    uint32_t image_index = 0;
    VkResult rc = vkAcquireNextImageKHR(device_, swapchain_, UINT64_MAX, g_image_available, VK_NULL_HANDLE, &image_index);
    if (rc == VK_ERROR_OUT_OF_DATE_KHR) {
        if (!RecreateSwapchain()) return;
        rc = vkAcquireNextImageKHR(device_, swapchain_, UINT64_MAX, g_image_available, VK_NULL_HANDLE, &image_index);
    }
    // SUBOPTIMAL still hands over a usable image (and, unlike OUT_OF_DATE, has already signalled
    // g_image_available), so the frame is shown and the swapchain is rebuilt after the present.
    if (rc == VK_SUBOPTIMAL_KHR) needs_recreate_ = true;
    if (rc != VK_SUCCESS && rc != VK_SUBOPTIMAL_KHR) {
        LOG_FIRST(4, "vk: vkAcquireNextImageKHR failed: %d", int(rc));
        return;
    }

    VkCommandBuffer cmd = frames_[0].cmd;
    vkResetCommandBuffer(cmd, 0);
    VkCommandBufferBeginInfo bi{};
    bi.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO;
    bi.flags = VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT;
    vkBeginCommandBuffer(cmd, &bi);

    VkImageMemoryBarrier to_dst =
        ColorBarrier(images_[image_index], VK_IMAGE_LAYOUT_UNDEFINED, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 0,
                     VK_ACCESS_TRANSFER_WRITE_BIT);
    vkCmdPipelineBarrier(cmd, VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT, 0, 0, nullptr, 0,
                         nullptr, 1, &to_dst);

    VkImageBlit blit{};
    blit.srcSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1};
    blit.srcOffsets[1] = {int32_t(mb->width), int32_t(mb->height), 1};
    blit.dstSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1};
    blit.dstOffsets[1] = {int32_t(extent_.width), int32_t(extent_.height), 1};
    // vk_backend leaves the published image in SHADER_READ_ONLY_OPTIMAL after its copy.
    vkCmdBlitImage(cmd, mb->image, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL, images_[image_index],
                   VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 1, &blit, VK_FILTER_LINEAR);

    VkImageMemoryBarrier to_present =
        ColorBarrier(images_[image_index], VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, VK_IMAGE_LAYOUT_PRESENT_SRC_KHR,
                     VK_ACCESS_TRANSFER_WRITE_BIT, 0);
    vkCmdPipelineBarrier(cmd, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_BOTTOM_OF_PIPE_BIT, 0, 0, nullptr, 0,
                         nullptr, 1, &to_present);
    vkEndCommandBuffer(cmd);

    VkSubmitInfo si{};
    si.sType = VK_STRUCTURE_TYPE_SUBMIT_INFO;
    // The acquire fence of the image just dequeued from NWindow gates the blit; the compositor is told the frame is
    // ready through g_render_done. ALL_COMMANDS also covers the layout barrier that starts from TOP_OF_PIPE, so the
    // swapchain image is not transitioned before the compositor has released it.
    VkPipelineStageFlags wait_stage = VK_PIPELINE_STAGE_ALL_COMMANDS_BIT;
    si.waitSemaphoreCount = 1;
    si.pWaitSemaphores = &g_image_available;
    si.pWaitDstStageMask = &wait_stage;
    si.commandBufferCount = 1;
    si.pCommandBuffers = &cmd;
    si.signalSemaphoreCount = 1;
    si.pSignalSemaphores = &g_render_done;
    if (vkQueueSubmit(queue_, 1, &si, VK_NULL_HANDLE) != VK_SUCCESS) {
        LOGE("vk: present submit failed");
        return;
    }
    VkPresentInfoKHR pi{};
    pi.sType = VK_STRUCTURE_TYPE_PRESENT_INFO_KHR;
    pi.waitSemaphoreCount = 1;
    pi.pWaitSemaphores = &g_render_done;
    pi.swapchainCount = 1;
    pi.pSwapchains = &swapchain_;
    pi.pImageIndices = &image_index;
    VkResult pr = vkQueuePresentKHR(queue_, &pi);
    if (pr == VK_ERROR_OUT_OF_DATE_KHR || pr == VK_SUBOPTIMAL_KHR) needs_recreate_ = true;
    else if (pr != VK_SUCCESS) LOG_FIRST(4, "vk: vkQueuePresentKHR failed: %d", int(pr));
    if (generation == 1) LOGR("vk: first frame presented (%dx%d -> %dx%d)", mb->width, mb->height, extent_.width,
                              extent_.height);
    last_presented_gen_ = generation;
    // Cache persistence is scheduled by vk_backend (SaveCachesAsync) and handled by the background writer thread;
    // nothing on this per-frame path touches the SD card.
}

void Context::InvalidatePublished() {}

bool Context::CreateSwapchain() {
    VkSurfaceCapabilitiesKHR caps{};
    if (vkGetPhysicalDeviceSurfaceCapabilitiesKHR(physical_, surface_, &caps) != VK_SUCCESS) {
        LOGE("vk: no surface capabilities");
        return false;
    }
    uint32_t format_count = 0;
    vkGetPhysicalDeviceSurfaceFormatsKHR(physical_, surface_, &format_count, nullptr);
    std::vector<VkSurfaceFormatKHR> formats(std::max(1u, format_count));
    if (format_count) vkGetPhysicalDeviceSurfaceFormatsKHR(physical_, surface_, &format_count, formats.data());
    swap_format_ = VK_FORMAT_R8G8B8A8_UNORM;
    swap_color_space_ = VK_COLOR_SPACE_SRGB_NONLINEAR_KHR;
    bool found = format_count == 0;
    for (uint32_t i = 0; i < format_count; i++) {
        if (formats[i].format == VK_FORMAT_R8G8B8A8_UNORM) {
            swap_format_ = formats[i].format;
            swap_color_space_ = formats[i].colorSpace;
            found = true;
            break;
        }
    }
    for (uint32_t i = 0; i < format_count && !found; i++) {
        if (formats[i].format == VK_FORMAT_B8G8R8A8_UNORM) {
            swap_format_ = formats[i].format;
            swap_color_space_ = formats[i].colorSpace;
            found = true;
        }
    }
    if (!found && format_count) {
        swap_format_ = formats[0].format;
        swap_color_space_ = formats[0].colorSpace;
    }

    VkExtent2D extent = caps.currentExtent;
    if (extent.width == 0xFFFFFFFFu || extent.height == 0xFFFFFFFFu) {
        extent.width = logical_w_;
        extent.height = logical_h_;
        extent.width = std::clamp(extent.width, caps.minImageExtent.width, caps.maxImageExtent.width);
        extent.height = std::clamp(extent.height, caps.minImageExtent.height, caps.maxImageExtent.height);
    }
    extent_ = extent;
    logical_w_ = extent.width;
    logical_h_ = extent.height;

    uint32_t image_count = std::max(caps.minImageCount, 2u);
    if (caps.maxImageCount) image_count = std::min(image_count, caps.maxImageCount);

    VkSwapchainCreateInfoKHR ci{};
    ci.sType = VK_STRUCTURE_TYPE_SWAPCHAIN_CREATE_INFO_KHR;
    ci.surface = surface_;
    ci.minImageCount = image_count;
    ci.imageFormat = swap_format_;
    ci.imageColorSpace = swap_color_space_;
    ci.imageExtent = extent_;
    ci.imageArrayLayers = 1;
    ci.imageUsage = VK_IMAGE_USAGE_TRANSFER_DST_BIT | VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT;
    ci.imageSharingMode = VK_SHARING_MODE_EXCLUSIVE;
    ci.preTransform = caps.currentTransform;
    ci.compositeAlpha = VK_COMPOSITE_ALPHA_OPAQUE_BIT_KHR;
    ci.presentMode = VK_PRESENT_MODE_FIFO_KHR;
    ci.clipped = VK_TRUE;
    VkResult rc = vkCreateSwapchainKHR(device_, &ci, nullptr, &swapchain_);
    if (rc != VK_SUCCESS) {
        LOGE("vk: vkCreateSwapchainKHR failed: %d (%ux%u, format %d)", int(rc), extent_.width, extent_.height,
             int(swap_format_));
        return false;
    }
    uint32_t got = 0;
    vkGetSwapchainImagesKHR(device_, swapchain_, &got, nullptr);
    images_.resize(got);
    vkGetSwapchainImagesKHR(device_, swapchain_, &got, images_.data());
    LOGI("vk: swapchain %ux%u, %u images, present FIFO", extent_.width, extent_.height, got);
    return true;
}

void Context::DestroySwapchain() {
    if (swapchain_) vkDestroySwapchainKHR(device_, swapchain_, nullptr);
    swapchain_ = VK_NULL_HANDLE;
    images_.clear();
    image_views_.clear();
    framebuffers_.clear();
}

bool Context::CreateFrameSync() {
    VkCommandPoolCreateInfo pci{};
    pci.sType = VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO;
    pci.flags = VK_COMMAND_POOL_CREATE_RESET_COMMAND_BUFFER_BIT;
    pci.queueFamilyIndex = queue_family_;
    if (vkCreateCommandPool(device_, &pci, nullptr, &cmd_pool_) != VK_SUCCESS) return false;
    VkCommandBufferAllocateInfo ai{};
    ai.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO;
    ai.commandPool = cmd_pool_;
    ai.level = VK_COMMAND_BUFFER_LEVEL_PRIMARY;
    ai.commandBufferCount = 1;
    if (vkAllocateCommandBuffers(device_, &ai, &frames_[0].cmd) != VK_SUCCESS) return false;
    VkFenceCreateInfo fci{};
    fci.sType = VK_STRUCTURE_TYPE_FENCE_CREATE_INFO;
    fci.flags = VK_FENCE_CREATE_SIGNALED_BIT;
    if (vkCreateFence(device_, &fci, nullptr, &frames_[0].in_flight) != VK_SUCCESS) return false;
    VkSemaphoreCreateInfo sci{};
    sci.sType = VK_STRUCTURE_TYPE_SEMAPHORE_CREATE_INFO;
    if (vkCreateSemaphore(device_, &sci, nullptr, &g_render_done) != VK_SUCCESS) return false;
    return vkCreateSemaphore(device_, &sci, nullptr, &g_image_available) == VK_SUCCESS;
}

void Context::DestroyFrameSync() {
    if (g_image_available) vkDestroySemaphore(device_, g_image_available, nullptr);
    g_image_available = VK_NULL_HANDLE;
    if (g_render_done) vkDestroySemaphore(device_, g_render_done, nullptr);
    g_render_done = VK_NULL_HANDLE;
    for (Frame& f : frames_) {
        if (f.in_flight) vkDestroyFence(device_, f.in_flight, nullptr);
        f.in_flight = VK_NULL_HANDLE;
    }
    if (cmd_pool_) vkDestroyCommandPool(device_, cmd_pool_, nullptr);
    cmd_pool_ = VK_NULL_HANDLE;
}

bool Context::RecreateSwapchain() {
    if (device_ == VK_NULL_HANDLE || surface_ == VK_NULL_HANDLE) return false;
    vkDeviceWaitIdle(device_);
    DestroySwapchain();
    needs_recreate_ = false;
    return CreateSwapchain();
}

void Context::DestroyMailbox() {
    for (MailboxFrame& m : mailbox_) DestroyMailboxImage(device_, m);
    latest_slot_ = -1;
}

void Context::LoadPipelineCache() {
    std::vector<uint8_t> blob;
    if (FILE* f = std::fopen((cache_dir_ / "pipeline.cache").string().c_str(), "rb")) {
        std::fseek(f, 0, SEEK_END);
        long size = std::ftell(f);
        std::fseek(f, 0, SEEK_SET);
        if (size > 0) {
            blob.resize(size_t(size));
            if (std::fread(blob.data(), 1, blob.size(), f) != blob.size()) blob.clear();
        }
        std::fclose(f);
    }
    VkPipelineCacheCreateInfo ci{};
    ci.sType = VK_STRUCTURE_TYPE_PIPELINE_CACHE_CREATE_INFO;
    ci.initialDataSize = blob.size();
    ci.pInitialData = blob.empty() ? nullptr : blob.data();
    if (vkCreatePipelineCache(device_, &ci, nullptr, &pipeline_cache_) != VK_SUCCESS) {
        LOGW("vk: pipeline cache could not be created");
        pipeline_cache_ = VK_NULL_HANDLE;
    }
}

namespace {

uint64_t SteadyMs() {
    using namespace std::chrono;
    return duration_cast<milliseconds>(steady_clock::now().time_since_epoch()).count();
}

}  // namespace

// Runs off the render thread: all Vulkan state was copied on the render thread before the job was queued, so this
// loop only touches SD files. Priority is lowered so shader/pipeline writes never compete with the game's threads.
void Context::CacheWriterLoop() {
    svcSetThreadPriority(CUR_THREAD_HANDLE, 0x35);
    for (;;) {
        CacheSaveJob job;
        {
            std::unique_lock<std::mutex> lk(cache_save_mutex_);
            cache_save_cv_.wait(lk, [this] {
                return cache_writer_stop_ || pending_cache_job_.has_shader || pending_cache_job_.has_pipeline;
            });
            if (!pending_cache_job_.has_shader && !pending_cache_job_.has_pipeline) {
                if (cache_writer_stop_) break;
                continue;
            }
            job = std::move(pending_cache_job_);
            pending_cache_job_ = CacheSaveJob{};
        }
        const uint64_t t0 = SteadyMs();
        if (job.has_shader) {
            const std::filesystem::path path = cache_dir_ / "shaders.cache";
            if (vk_sh::WriteFileAtomic(path, job.shader_bytes.data(), job.shader_bytes.size())) {
                shader_cache_.MarkSaved(job.shader_version);
                LOGR("vk_sh: saved %zu SPIR-V shaders to %s in background (%llu ms)", job.shader_count,
                     path.string().c_str(), (unsigned long long)(SteadyMs() - t0));
            } else {
                LOGW("vk_sh: failed to save %s in background", path.string().c_str());
            }
        }
        if (job.has_pipeline) {
            const std::filesystem::path path = cache_dir_ / "pipeline.cache";
            if (vk_sh::WriteFileAtomic(path, job.pipeline_bytes.data(), job.pipeline_bytes.size())) {
                LOGR("vk: saved pipeline.cache (%zu bytes) in background (%llu ms)", job.pipeline_bytes.size(),
                     (unsigned long long)(SteadyMs() - t0));
            } else {
                LOGW("vk: failed to save %s in background", path.string().c_str());
            }
        }
    }
}

void Context::StopCacheWriter() {
    {
        std::lock_guard<std::mutex> lk(cache_save_mutex_);
        cache_writer_stop_ = true;
    }
    cache_save_cv_.notify_all();
    if (save_thread_.joinable()) save_thread_.join();
    std::lock_guard<std::mutex> lk(cache_save_mutex_);
    cache_writer_stop_ = false;
    pending_cache_job_ = CacheSaveJob{};
}

void Context::SaveCaches() {
    if (device_ == VK_NULL_HANDLE) return;
    shader_cache_.FlushToDisk();
    if (pipeline_cache_ == VK_NULL_HANDLE || cache_dir_.empty()) return;
    size_t size = 0;
    if (vkGetPipelineCacheData(device_, pipeline_cache_, &size, nullptr) != VK_SUCCESS || !size) return;
    std::vector<uint8_t> blob(size);
    if (vkGetPipelineCacheData(device_, pipeline_cache_, &size, blob.data()) != VK_SUCCESS || !size) return;
    const std::filesystem::path path = cache_dir_ / "pipeline.cache";
    if (!vk_sh::WriteFileAtomic(path, blob.data(), size)) {
        LOGW("vk: failed to save %s", path.string().c_str());
        return;
    }
    LOGR("vk: saved pipeline.cache (%zu bytes)", size);
}

void Context::SaveCachesAsync() {
    if (device_ == VK_NULL_HANDLE || cache_dir_.empty()) return;
    CacheSaveJob job;
    std::vector<uint8_t> shader_bytes;
    uint64_t shader_version = 0;
    size_t shader_count = 0;
    if (shader_cache_.SaveSnapshot(shader_bytes, shader_version, shader_count)) {
        job.shader_bytes = std::move(shader_bytes);
        job.shader_version = shader_version;
        job.shader_count = shader_count;
        job.has_shader = true;
    }
    if (pipeline_cache_ != VK_NULL_HANDLE) {
        size_t size = 0;
        if (vkGetPipelineCacheData(device_, pipeline_cache_, &size, nullptr) == VK_SUCCESS && size) {
            job.pipeline_bytes.resize(size);
            if (vkGetPipelineCacheData(device_, pipeline_cache_, &size, job.pipeline_bytes.data()) == VK_SUCCESS &&
                size) {
                job.pipeline_bytes.resize(size);
                job.has_pipeline = true;
            } else {
                job.pipeline_bytes.clear();
            }
        }
    }
    if (!job.has_shader && !job.has_pipeline) return;
    const size_t shader_bytes_size = job.shader_bytes.size();
    const size_t pipeline_bytes_size = job.pipeline_bytes.size();
    {
        std::lock_guard<std::mutex> lk(cache_save_mutex_);
        // A newer snapshot supersedes one that has not started writing yet (its shader image contains every compiled
        // shader, because MarkSaved only clears dirty_ for the exact snapshot version).
        pending_cache_job_ = std::move(job);
        if (!save_thread_.joinable()) {
            cache_writer_stop_ = false;
            save_thread_ = std::thread([this] { CacheWriterLoop(); });
        }
    }
    cache_save_cv_.notify_one();
    LOGR("vk: cache snapshot queued for background save (shaders=%zu bytes, pipeline=%zu bytes)", shader_bytes_size,
         pipeline_bytes_size);
}

uint32_t Context::FindMemoryType(uint32_t type_bits, VkMemoryPropertyFlags required,
                                 VkMemoryPropertyFlags preferred) const {
    auto score = [&](uint32_t i) {
        if (!(type_bits & (1u << i))) return -1;
        const auto& t = mem_props_.memoryTypes[i];
        if ((t.propertyFlags & required) != required) return -1;
        return (t.propertyFlags & preferred) == preferred ? 2 : 1;
    };
    uint32_t best = ~0u;
    int best_score = -1;
    for (uint32_t i = 0; i < mem_props_.memoryTypeCount; i++) {
        int s = score(i);
        if (s > best_score) best_score = s, best = i;
    }
    if (best == ~0u) {
        for (uint32_t i = 0; i < mem_props_.memoryTypeCount && best == ~0u; i++)
            if (type_bits & (1u << i)) best = i;
    }
    return best == ~0u ? 0u : best;
}

bool Context::GetSemaphoreCounter(VkSemaphore, uint64_t&) const { return false; }
VkResult Context::WaitTimelineSemaphore(VkSemaphore, uint64_t, uint64_t) const { return VK_TIMEOUT; }

bool Context::SupportsVertexFormat(VkFormat format) const {
    switch (format) {
        case VK_FORMAT_R32G32B32A32_SFLOAT:
        case VK_FORMAT_R32G32B32_SFLOAT:
        case VK_FORMAT_R32G32_SFLOAT:
        case VK_FORMAT_R32_SFLOAT:
        case VK_FORMAT_R16G16B16A16_SINT:
        case VK_FORMAT_R16G16B16A16_SNORM:
        case VK_FORMAT_R16G16_SINT:
        case VK_FORMAT_R16G16_SNORM:
        case VK_FORMAT_R16_SINT:
        case VK_FORMAT_R8G8B8A8_UNORM:
        case VK_FORMAT_R8G8_UNORM:
        case VK_FORMAT_R8_UNORM:
            return true;
        default:
            return true;
    }
}

}  // namespace vk
