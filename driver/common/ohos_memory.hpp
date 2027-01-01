#pragma once

#include <cstdint>
#include <fcntl.h>
#include <native_buffer/native_buffer.h>
#include <native_window/external_window.h>
#include <sys/mman.h>
#include <unistd.h>
#include <vulkan/vulkan.h>
#include <vulkan/vulkan_ohos.h>

namespace pnt_ohos {

struct SharedBuffer {
    VkDeviceMemory memory{};
    VkBuffer buffer{};
    void* map{};
    bool cached{};
};

inline int share_buffer(VkDevice device, PFN_vkGetNativeBufferPropertiesOHOS properties, VkDeviceSize size,
                        VkBufferUsageFlags usage, bool cached, SharedBuffer& shared, const char*& why) {
    int fd = -1;
    OH_NativeBuffer* native = nullptr;
    auto fail = [&](const char* reason) {
        why = reason;
        if (shared.buffer) vkDestroyBuffer(device, shared.buffer, nullptr);
        if (shared.memory) vkFreeMemory(device, shared.memory, nullptr);
        if (native) OH_NativeBuffer_Unreference(native);
        if (fd >= 0) close(fd);
        shared = {};
        return -1;
    };
    if (!properties) return fail("no VK_OHOS_external_memory");
    VkExternalMemoryBufferCreateInfo external{VK_STRUCTURE_TYPE_EXTERNAL_MEMORY_BUFFER_CREATE_INFO, nullptr,
                                             VK_EXTERNAL_MEMORY_HANDLE_TYPE_OH_NATIVE_BUFFER_BIT_OHOS};
    VkBufferCreateInfo buffer{VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO, &external, 0, size, usage};
    if (vkCreateBuffer(device, &buffer, nullptr, &shared.buffer)) return fail("cannot create an external Vulkan buffer");
    VkMemoryRequirements req;
    vkGetBufferMemoryRequirements(device, shared.buffer, &req);
    if (req.size > INT32_MAX) return fail("native buffer size exceeds the platform limit");

    OH_NativeBuffer_Config config{};
    config.width = static_cast<int32_t>(req.size);
    config.height = 1;
    config.format = NATIVEBUFFER_PIXEL_FMT_BLOB;
    config.usage = NATIVEBUFFER_USAGE_MEM_DMA | NATIVEBUFFER_USAGE_HW_TEXTURE | NATIVEBUFFER_USAGE_HW_RENDER |
                   NATIVEBUFFER_USAGE_CPU_READ | NATIVEBUFFER_USAGE_CPU_WRITE;
    if (cached) config.usage |= NATIVEBUFFER_USAGE_MEM_MMZ_CACHE | NATIVEBUFFER_USAGE_CPU_READ_OFTEN;
    native = OH_NativeBuffer_Alloc(&config);
    if (!native) return fail("cannot allocate a native BLOB buffer");
    VkNativeBufferPropertiesOHOS props{VK_STRUCTURE_TYPE_NATIVE_BUFFER_PROPERTIES_OHOS};
    if (properties(device, native, &props) || props.allocationSize < req.size)
        return fail("cannot get the native buffer's memory properties");
    const uint32_t types = req.memoryTypeBits & props.memoryTypeBits;
    if (!types) return fail("the native buffer has no compatible memory type");

    VkMemoryDedicatedAllocateInfo dedicated{VK_STRUCTURE_TYPE_MEMORY_DEDICATED_ALLOCATE_INFO, nullptr, VK_NULL_HANDLE, shared.buffer};
    VkImportNativeBufferInfoOHOS imported{VK_STRUCTURE_TYPE_IMPORT_NATIVE_BUFFER_INFO_OHOS, &dedicated, native};
    VkMemoryAllocateInfo allocation{VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO, &imported, props.allocationSize,
                                    static_cast<uint32_t>(__builtin_ctz(types))};
    if (vkAllocateMemory(device, &allocation, nullptr, &shared.memory) || vkBindBufferMemory(device, shared.buffer, shared.memory, 0))
        return fail("cannot bind a native buffer to Vulkan");

    auto* window = OH_NativeWindow_CreateNativeWindowBufferFromNativeBuffer(native);
    if (!window) return fail("cannot obtain the native buffer handle");
    const BufferHandle* handle = OH_NativeWindow_GetBufferHandleFromNative(window);
    if (handle && handle->fd >= 0 && handle->size > 0 && static_cast<VkDeviceSize>(handle->size) >= size)
        fd = fcntl(handle->fd, F_DUPFD_CLOEXEC, 0);
    OH_NativeWindow_DestroyNativeWindowBuffer(window);
    if (fd < 0) return fail("no shared native buffer descriptor");
    void* map = mmap(nullptr, size, PROT_READ | PROT_WRITE, MAP_SHARED, fd, 0);
    if (map == MAP_FAILED) return fail("cannot map the native buffer descriptor");

    // The mapping is shared with the guest even if the import's Vulkan memory type is device-local.
    // For cached readback the renderer's per-submission CacheRanges synchronizes this mapping.
    shared.map = map;
    shared.cached = cached;
    OH_NativeBuffer_Unreference(native);  // the Vulkan import and the descriptor each own their references
    return fd;
}

}  // namespace pnt_ohos
