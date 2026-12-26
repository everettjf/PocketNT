// Linux Vulkan integration test. Build with bptc.cpp and dxbc.cpp, then link against libvulkan.
// Force BC5 decoding so a desktop GPU can exercise the mobile upload path.
#define main pntgpu_main
#include "../driver/gpu/server.cpp"
#undef main
#include <cassert>
int main() {
    static Header h;
    g_header = &h;
    init_device();
    configure_bc([](VkFormat) { return false; });
    int fd = make_arena({Readback, 0, 65536});
    assert(fd >= 0);
    close(fd);
    auto& arena = g_arenas[1];
    int src = make_arena({Upload, 0, 65536});
    assert(src >= 0);
    auto* input = static_cast<u8*>(mmap(nullptr, 65536, PROT_READ | PROT_WRITE, MAP_SHARED, src, 0));
    assert(input != MAP_FAILED);
    close(src);
    Image im{};
    im.format = format_of(83);
    im.is.format = 83;
    VkImageCreateInfo ci{VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO};
    ci.imageType = VK_IMAGE_TYPE_2D;
    ci.format = im.format.color;
    ci.extent = {8, 4, 1};
    ci.mipLevels = ci.arrayLayers = 1;
    ci.samples = VK_SAMPLE_COUNT_1_BIT;
    ci.usage = VK_IMAGE_USAGE_TRANSFER_DST_BIT | VK_IMAGE_USAGE_TRANSFER_SRC_BIT;
    VK(vkCreateImage(g_dev, &ci, nullptr, &im.image));
    VkMemoryRequirements req;
    vkGetImageMemoryRequirements(g_dev, im.image, &req);
    VkMemoryAllocateInfo ma{VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO, nullptr, req.size,
                            memory_type(req.memoryTypeBits, VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT)};
    VkDeviceMemory m;
    VK(vkAllocateMemory(g_dev, &ma, nullptr, &m));
    VK(vkBindImageMemory(g_dev, im.image, m, 0));
    VkBuffer initial{};
    for (int pass = 0; pass < 3; pass++) {
        start_submission();
        VkImageMemoryBarrier barrier{VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER,
                                     nullptr,
                                     0,
                                     VK_ACCESS_TRANSFER_WRITE_BIT,
                                     VK_IMAGE_LAYOUT_UNDEFINED,
                                     VK_IMAGE_LAYOUT_GENERAL,
                                     VK_QUEUE_FAMILY_IGNORED,
                                     VK_QUEUE_FAMILY_IGNORED,
                                     im.image,
                                     {VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1}};
        vkCmdPipelineBarrier(g_cmd, VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT, 0, 0, nullptr, 0, nullptr, 1,
                             &barrier);
        for (unsigned i = 0; i < 2; i++) {
            memset(input, 0, 16);
            input[0] = 10 + pass + i;
            input[8] = 77 + pass + i;
            TransferCmd k{};
            k.at = {2, 0};
            k.row_pitch = 16;
            k.w = k.h = 4;
            k.d = 1;
            k.x = i * 4;
            upload_decoded(k, im);
        }
        auto& pool = g_now->uploads;
        assert(pool.used == 64);
        if (!pass)
            initial = pool.buffer;
        assert(initial == pool.buffer);
        auto end = scratch(512 * 1024 - 64);
        assert(end.offset == 64 && end.buffer == initial);
        auto spill = scratch(16);
        assert(spill.buffer != initial && spill.offset == 0);
        barrier.oldLayout = VK_IMAGE_LAYOUT_GENERAL;
        barrier.srcAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT;
        barrier.dstAccessMask = VK_ACCESS_TRANSFER_READ_BIT;
        vkCmdPipelineBarrier(g_cmd, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT, 0, 0, nullptr, 0, nullptr, 1, &barrier);
        VkBufferImageCopy copy{};
        copy.imageExtent = ci.extent;
        copy.imageSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1};
        vkCmdCopyImageToBuffer(g_cmd, im.image, VK_IMAGE_LAYOUT_GENERAL, arena.buffer, 1, &copy);
        VkMemoryBarrier read{VK_STRUCTURE_TYPE_MEMORY_BARRIER, nullptr, VK_ACCESS_TRANSFER_WRITE_BIT, VK_ACCESS_HOST_READ_BIT};
        vkCmdPipelineBarrier(g_cmd, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_HOST_BIT, 0, 1, &read, 0, nullptr, 0, nullptr);
        VK(vkEndCommandBuffer(g_cmd));
        VkSubmitInfo si{VK_STRUCTURE_TYPE_SUBMIT_INFO};
        si.commandBufferCount = 1;
        si.pCommandBuffers = &g_cmd;
        VK(vkQueueSubmit(g_queue, 1, &si, g_now->fence));
        VK(vkWaitForFences(g_dev, 1, &g_now->fence, VK_TRUE, 5000000000ull));
        sync_range({1, 0}, 65536, false);
        for (int i = 0; i < 32; i++) {
            assert(arena.map[2 * i] == 10 + pass + i % 8 / 4);
            assert(arena.map[2 * i + 1] == 77 + pass + i % 8 / 4);
        }
        g_idle.push_back(g_now);
    }
    puts("PASS BC5 multi-upload, spill, reuse x3");
    fflush(stdout);
    _exit(0);
}
