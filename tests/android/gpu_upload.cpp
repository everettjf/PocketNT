#include <poll.h>
#include <signal.h>
#include <sys/wait.h>
#include <vulkan/vulkan.h>

#include <array>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <string>
#include <vector>

namespace {

// Record the Vulkan calls themselves. Counts alone cannot tell if a query
// crossed a pass boundary or if consecutive draws used separate passes.
std::string* command_trace = nullptr;

auto trace_command(char event, auto command) {
    return [=](auto... args) {
        if (command_trace) *command_trace += event;
        command(args...);
    };
}

// Identify the actual pass used by a draw, including a cache hit. A pipeline
// can be built with a different, compatible render pass.
std::vector<VkRenderPass> read_only_passes;
const auto vkCreateRenderPass = [](VkDevice device, const VkRenderPassCreateInfo* info, const VkAllocationCallbacks* callbacks,
                                   VkRenderPass* pass) {
    VkResult result = ::vkCreateRenderPass(device, info, callbacks, pass);
    if (result != VK_SUCCESS) return result;
    const auto* depth = info->pSubpasses[0].pDepthStencilAttachment;
    for (uint32_t i = 0; i < info->attachmentCount; ++i) {
        const auto& a = info->pAttachments[i];
        if (a.storeOp != VK_ATTACHMENT_STORE_OP_NONE && a.stencilStoreOp != VK_ATTACHMENT_STORE_OP_NONE) continue;
        if (!depth || depth->attachment != i || a.storeOp != VK_ATTACHMENT_STORE_OP_NONE || a.stencilStoreOp != VK_ATTACHMENT_STORE_OP_NONE ||
            a.loadOp != VK_ATTACHMENT_LOAD_OP_LOAD || a.stencilLoadOp != VK_ATTACHMENT_LOAD_OP_LOAD) {
            std::fprintf(stderr, "Unexpected STORE_OP_NONE on attachment %u\n", i);
            std::abort();
        }
        read_only_passes.push_back(*pass);
    }
    return result;
};
const auto vkCmdBeginRenderPass = [](VkCommandBuffer cmd, const VkRenderPassBeginInfo* info, VkSubpassContents contents) {
    if (command_trace) {
        *command_trace += '[';
        for (auto pass : read_only_passes)
            if (pass == info->renderPass) *command_trace += 'N';
    }
    ::vkCmdBeginRenderPass(cmd, info, contents);
};
const auto vkCmdEndRenderPass = trace_command(']', ::vkCmdEndRenderPass);
const auto vkCmdBeginQuery = trace_command('B', ::vkCmdBeginQuery);
const auto vkCmdEndQuery = trace_command('E', ::vkCmdEndQuery);
const auto vkCmdDraw = trace_command('D', ::vkCmdDraw);
const auto vkCmdClearAttachments = trace_command('C', ::vkCmdClearAttachments);
const auto vkCmdCopyBufferToImage = trace_command('U', ::vkCmdCopyBufferToImage);
const auto vkCmdCopyImageToBuffer = trace_command('R', ::vkCmdCopyImageToBuffer);
const auto vkCmdCopyBuffer = trace_command('T', ::vkCmdCopyBuffer);

// Observe the driver's actual allocations, including a retry with a smaller block.
struct MemoryTrace {
    VkDeviceSize refused = 0, last_size = 0;
    unsigned allocated = 0, freed = 0;
};
MemoryTrace* memory_trace = nullptr;

const auto vkAllocateMemory = [](VkDevice device, const VkMemoryAllocateInfo* info, const VkAllocationCallbacks* callbacks,
                                 VkDeviceMemory* memory) {
    VkResult result = ::vkAllocateMemory(device, info, callbacks, memory);
    if (memory_trace) {
        if (result == VK_SUCCESS) {
            ++memory_trace->allocated;
            memory_trace->last_size = info->allocationSize;
        } else if (result == VK_ERROR_OUT_OF_DEVICE_MEMORY || result == VK_ERROR_OUT_OF_HOST_MEMORY)
            memory_trace->refused = info->allocationSize;
    }
    return result;
};

const auto vkFreeMemory = [](VkDevice device, VkDeviceMemory memory, const VkAllocationCallbacks* callbacks) {
    if (memory_trace && memory) ++memory_trace->freed;
    ::vkFreeMemory(device, memory, callbacks);
};

// Trace only the commands under test. Image initialization and submission
// also issue barriers, which cannot satisfy the dependencies being checked.
enum class BarrierTrace { Off, Attachments, Fragment };
BarrierTrace trace_barriers = BarrierTrace::Off;

char barrier_event(VkPipelineStageFlags src, VkPipelineStageFlags dst, VkDependencyFlags flags,
                   uint32_t count, const VkMemoryBarrier* memory) {
    constexpr auto all = VK_PIPELINE_STAGE_ALL_COMMANDS_BIT;
    constexpr auto color = VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT;
    constexpr auto fragment = VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT;
    constexpr VkPipelineStageFlags narrow = color | fragment | VK_PIPELINE_STAGE_EARLY_FRAGMENT_TESTS_BIT |
                                            VK_PIPELINE_STAGE_LATE_FRAGMENT_TESTS_BIT;
    // Arbitrary sampling can cross framebuffer regions. An execution-only
    // dependency or a layout transition alone cannot make the writes visible.
    if (flags & VK_DEPENDENCY_BY_REGION_BIT) return '?';
    for (uint32_t i = 0; i < count; ++i) {
        const auto from = memory[i].srcAccessMask, to = memory[i].dstAccessMask;
        if ((src & all) && (dst & all) && (from & VK_ACCESS_MEMORY_WRITE_BIT) &&
            (to & VK_ACCESS_MEMORY_READ_BIT) && (to & VK_ACCESS_MEMORY_WRITE_BIT)) return 'F';
        if (!(src & (all | VK_PIPELINE_STAGE_ALL_GRAPHICS_BIT | color)) || !(dst & color) || (dst & ~narrow)) continue;
        if (!(from & (VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT | VK_ACCESS_MEMORY_WRITE_BIT)) ||
            !(to & (VK_ACCESS_COLOR_ATTACHMENT_READ_BIT | VK_ACCESS_MEMORY_READ_BIT)) ||
            !(to & (VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT | VK_ACCESS_MEMORY_WRITE_BIT))) continue;
        if (trace_barriers == BarrierTrace::Attachments ||
            ((dst & fragment) && (to & (VK_ACCESS_SHADER_READ_BIT | VK_ACCESS_MEMORY_READ_BIT)))) return 'N';
    }
    return '?';
}

const auto vkCmdPipelineBarrier = [](VkCommandBuffer cmd, VkPipelineStageFlags src, VkPipelineStageFlags dst,
                                     VkDependencyFlags flags, uint32_t count, const VkMemoryBarrier* memory, auto... rest) {
    if (command_trace && trace_barriers != BarrierTrace::Off) {
        char event = barrier_event(src, dst, flags, count, memory);
        *command_trace += event;
        if (event == '?') {
            fprintf(stderr, "Unexpected Vulkan barrier stages %#x -> %#x, flags %#x, memory barriers %u\n", src, dst, flags, count);
            for (uint32_t i = 0; i < count; ++i)
                fprintf(stderr, "  access %#x -> %#x\n", memory[i].srcAccessMask, memory[i].dstAccessMask);
        }
    }
    ::vkCmdPipelineBarrier(cmd, src, dst, flags, count, memory, rest...);
};

}  // namespace

// Keep the traced Vulkan entry points above visible in the included server.
#define PNT_VK_LOADER_IMPLEMENTATION
#include "../../driver/common/vk_loader.hpp"
#undef PNT_VK_LOADER_IMPLEMENTATION

namespace {

// Pixel checks alone cannot tell whether a full upload paid for a clear first.
VkImage watched_clear_image = VK_NULL_HANDLE;
unsigned watched_image_clears = 0;
const auto vkCmdClearColorImage = [](VkCommandBuffer cmd, VkImage image, auto... args) {
    if (image == watched_clear_image) ++watched_image_clears;
    pnt_vk_loader::fn::p_vkCmdClearColorImage(cmd, image, args...);
};

}  // namespace

#define main pntgpu_main
#include "../../driver/gpu/server.cpp"
#undef main

namespace {

constexpr u32 kBC1 = 71, kBC3 = 77, kBC5 = 83, kRGBA8 = 28, kRG8 = 49;  // DXGI UNORM

// Exercise the recorder before the completion thread starts. The test
// slots contain only ended, never-submitted commands, so no GPU owns them.
void test_retire_idle() {
    unsigned order = 0;
    Submission* slots[3];
    for (unsigned i = 0; i < 3; ++i) {
        start_submission();
        slots[i] = g_now;
        later([&order, i] {
            if (order++ != i) die("submission retirement order");
        });
        VK(vkEndCommandBuffer(g_cmd));
    }
    g_idle.assign(std::begin(slots), std::end(slots));
    for (auto* expected : slots) {
        start_submission();
        if (order != 3 || g_now != expected) die("idle submissions retained resources");
        VK(vkEndCommandBuffer(g_cmd));
        g_idle.push_back(g_now);
    }
    puts("Vulkan idle submission retirement passed");
}

void test_image_memory() {
    constexpr u64 MiB = 1 << 20, page = 4096;
    static_assert(image_block_size(page, page, false) == 16 * MiB);
    static_assert(image_block_size(4 * MiB, page, false, 1) == 16 * MiB);
    static_assert(image_block_size(page, page, false, 2) == 32 * MiB);
    static_assert(image_block_size(4 * MiB + page, page, false) == 32 * MiB);
    static_assert(image_block_size(page, 8 * MiB, false) == 32 * MiB);
    static_assert(image_block_size(page, page, true) == page);
    static_assert(image_block_size(9 * MiB + page, MiB, false) == 40 * MiB);
    static_assert(image_block_size(16 * MiB, page, false) == 64 * MiB);
    static_assert(image_block_size(16 * MiB, 32 * MiB, false) == 64 * MiB);
    static_assert(image_block_size(16 * MiB + page, MiB, false) == 16 * MiB + page);
    static_assert(image_block_size(9 * MiB + page, MiB, true) == 9 * MiB + page);

    VkImageCreateInfo ic{VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO};
    ic.imageType = VK_IMAGE_TYPE_2D;
    ic.format = VK_FORMAT_R8G8B8A8_UNORM;
    ic.extent = {64, 64, 1};
    ic.mipLevels = ic.arrayLayers = 1;
    ic.samples = VK_SAMPLE_COUNT_1_BIT;
    ic.usage = VK_IMAGE_USAGE_SAMPLED_BIT;
    VkImage image;
    VK(vkCreateImage(g_dev, &ic, nullptr, &image));
    VkMemoryRequirements need;
    vkGetImageMemoryRequirements(g_dev, image, &need);

    // Use the image's compatible memory types with sizes that leave alignment gaps on every GPU.
    std::vector<MemoryBlock> saved;
    saved.swap(g_blocks);
    MemoryTrace trace;
    memory_trace = &trace;
    const VkMemoryRequirements request{9 * MiB + 1, MiB, need.memoryTypeBits};
    const Piece first = take_memory(request);
    const VkDeviceMemory shared = g_blocks[first.block].memory;
    if (!shared || first.offset || first.size != 9 * MiB + page || trace.allocated != 1 || trace.last_size != g_blocks[first.block].size)
        die("bad first image piece");
    if (trace.refused) {
        if (trace.refused != 40 * MiB || g_blocks[first.block].size != first.size) die("bad image allocation retry");
        puts("Vulkan image block sharing skipped after out-of-memory retry");
    } else {
        if (g_blocks[first.block].size != 40 * MiB) die("wrong shared image block size");
        Piece pieces[4] = {first};
        for (u32 i = 1; i < 4; ++i) {
            const Piece p = take_memory(request);
            if (p.block != first.block || p.offset != i * 10 * MiB || p.size != first.size) die("bad aligned image piece", i);
            pieces[i] = p;
        }
        const Piece gap = take_memory({1, 256, need.memoryTypeBits});
        if (gap.block != first.block || gap.offset != first.size || gap.size != page) die("lost image alignment gap");
        give_memory(pieces[1]);
        pieces[1] = take_memory(request);
        if (pieces[1].block != first.block || pieces[1].offset != 10 * MiB || pieces[1].size != first.size ||
            g_blocks[first.block].memory != shared || trace.allocated != 1 || trace.freed)
            die("image block hole not reused");

        // Only a completed submission can make room for another aligned piece.
        // Simulate its signaled fence before the completion thread starts.
        Submission done{};
        unsigned releases = 0;
        const Piece pending = pieces[2];
        done.trash.push_back([pending, &releases] {
            if (++releases != 1) die("idle image piece released twice");
            give_memory(pending);
        });
        g_idle.push_back(&done);
        pieces[2] = take_memory(request);
        if (releases != 1 || pieces[2].block != pending.block || pieces[2].offset != pending.offset || pieces[2].size != pending.size ||
            g_blocks[first.block].memory != shared || trace.allocated != 1 || trace.freed || trace.refused)
            die("allocator failed to reuse idle image piece before growing");
        retire_idle();
        if (g_idle.size() != 1 || g_idle.front() != &done || !done.trash.empty()) die("bad idle slot after image allocation");
        g_idle.pop_back();

        give_memory(gap);
        for (u32 i : {2u, 1u, 3u}) give_memory(pieces[i]);
    }

    // An exclusive image must bypass even a compatible shared block with room to spare.
    const Piece own = take_memory(need, true);
    const auto& block = g_blocks[own.block];
    if (own.block == first.block || !block.memory || block.memory == shared || own.offset || !block.free.empty() ||
        own.size != (need.size + page - 1) / page * page || block.size != own.size || trace.last_size != own.size ||
        trace.allocated != 2 || trace.freed)
        die("bad exclusive image allocation");
    VK(vkBindImageMemory(g_dev, image, block.memory, own.offset));
    vkDestroyImage(g_dev, image, nullptr);
    give_memory(own);
    if (block.memory || trace.freed != 1 || g_blocks[first.block].memory != shared) die("bad exclusive image release");
    give_memory(first);
    if (g_blocks[first.block].memory || trace.freed != 2) die("shared image block not coalesced and freed");

    // Above 16 MiB a fresh block takes just one piece and reuses the vacant slot.
    const Piece large = take_memory({16 * MiB + 1, MiB, need.memoryTypeBits});
    if (large.block != first.block || large.offset || large.size != 16 * MiB + page || trace.last_size != large.size ||
        !g_blocks[large.block].memory || g_blocks[large.block].size != large.size || trace.allocated != 3)
        die("bad large image allocation");
    give_memory(large);
    if (g_blocks[large.block].memory || trace.freed != trace.allocated) die("large image block not freed");

    // Fill both small blocks. The next miss grows normally, even though the
    // full blocks no longer have any free ranges. Releasing one restores room.
    trace = {};
    const VkMemoryRequirements small{4 * MiB, page, need.memoryTypeBits};
    Piece tiles[9]{};
    for (u32 i = 0; i < 9; ++i) {
        tiles[i] = take_memory(small);
        const auto& pool = g_blocks[tiles[i].block];
        if (trace.refused) {
            if (pool.size != small.size || pool.small_pool) die("bad small image retry");
            break;
        }
        if (pool.size != (i < 8 ? 16 : 32) * MiB || tiles[i].offset != (i % 4) * small.size || trace.allocated != i / 4 + 1)
            die("bad small image pool growth", i);
    }
    if (!trace.refused) {
        give_memory(tiles[8]);
        const u32 vacant = tiles[0].block;
        for (u32 i = 0; i < 4; ++i) {
            give_memory(tiles[i]);
            tiles[i] = {};
        }
        tiles[8] = take_memory(small);
        if (!trace.refused && (trace.freed != 2 || trace.last_size != 16 * MiB || tiles[8].block != vacant))
            die("small image pool capacity not restored");
    }
    for (const Piece& tile : tiles) give_memory(tile);
    if (trace.allocated != trace.freed) die("small image block not freed");
    memory_trace = nullptr;
    saved.swap(g_blocks);
    puts("Vulkan image memory regression passed");
}

template <typename T>
void send_cmd(T c, Op op) {
    c.op = op;
    c.size = (sizeof c + 7) & ~7u;
    run(&c);
}

u32 arena(ArenaKind kind, u32 bytes) {
    int fd = make_arena({kind, 0, bytes + kArenaTail});
    if (fd < 0) die("cannot share test arena", kind);
    close(fd);
    return g_arena_count;
}

void submit_and_wait() {
    FlushCmd f{};
    f.serial = g_flushed + 1;
    send_cmd(f, Op::Flush);
    // The completion thread also invalidates readback ranges and returns the submission to the idle list.
    std::unique_lock lock(g_mu);
    if (!g_cv.wait_for(lock, std::chrono::seconds(10), [] { return g_running.empty(); }) || g_header->completed != f.serial)
        die("upload fence did not complete", f.serial);
}

struct Level {
    TransferCmd upload{}, read{};
};

// Regenerate the input for verification even after the application has reused its upload memory.
void fill_row(u8* p, const TransferCmd& src, u32 y, u32 pass) {
    u32 seed = (pass << 24) | (src.mip << 16) | y;
    for (u32 i = 0; i < src.row_pitch; ++i) {
        seed = seed * 1664525 + 1013904223;
        p[i] = u8(seed >> 24);
    }
}

// Decode one block at a time as a reference, independently of the server's staging layout and row copies.
void check_level(const Level& level, u32 format, u32 pass) {
    const auto& src = level.upload;
    const auto& dst = level.read;
    std::vector<u8> row(src.row_pitch);
    const u8* out = g_arenas[dst.at.arena].map + dst.at.offset;
    const u32 block = format == kBC1 ? 8 : 16, channels = format == kBC5 ? 2 : 4;
    for (u32 y = 0; y < src.h; y += 4) {
        fill_row(row.data(), src, y, pass);
        for (u32 x = 0; x < src.w; x += 4) {
            const u8* p = row.data() + x / 4 * block;
            u8 want[16][4];
            if (format != kBC5) bptc::decode_bc123(p, format == kBC1 ? 1 : 3, want);
            else {
                bptc::decode_bc4(p, false, &want[0][0], 4);
                bptc::decode_bc4(p + 8, false, &want[0][1], 4);
            }
            for (u32 j = 0; j < 4 && y + j < src.h; ++j)
                for (u32 i = 0; i < 4 && x + i < src.w; ++i) {
                    const u8* got = out + (y + j) * dst.row_pitch + (x + i) * channels;
                    for (u32 c = 0; c < channels; ++c)
                        if (got[c] != want[4 * j + i][c]) {
                            log("BC%u pass %u mip %u (%u,%u) channel %u: got %u, expected %u", u32(format_of(format).decode),
                                pass, src.mip, x + i, y + j, c, got[c], want[4 * j + i][c]);
                            die("upload mismatch", format);
                        }
                }
        }
    }
}

void bind_slot(Op op, u32 stage, u32 id) {
    struct Binding : BindCmd { u32 id, pad; } b{};
    b.stage = stage, b.count = 1, b.id = id;
    send_cmd(b, op);
}

void test_upload(u32 format, u32 width, u32 height, u32 upload, u32 readback, bool bind_first) {
    ImageCmd image{};
    image.id = 1, image.format = format, image.bind = 8, image.dimension = 2;
    image.width = width, image.height = height, image.depth = image.layers = image.samples = 1;
    image.mips = std::bit_width(std::max(width, height));
    send_cmd(image, Op::CreateImage);
    // ImageReadback cannot recompress decoded images. Copy into a matching plain image first.
    image.id = 2, image.format = format == kBC5 ? kRG8 : kRGBA8, image.bind = 0x28;
    send_cmd(image, Op::CreateImage);
    const Image* decoded = g_images.get(1);
    if (!decoded || !g_images.get(2)) die("cannot create test images", format);
    if (decoded->vk() != format_of(image.format).color || !(g_header->formats[format] & NoBuffers))
        die("unexpected BC storage format", format);
    if (bind_first) {
        ViewCmd v{};
        v.id = v.resource = 1, v.kind = ViewKind::Texture, v.format = format;
        v.dimension = dxbc::Tex2D, v.count = 1, v.mips = image.mips;
        send_cmd(v, Op::CreateView);
    }

    std::vector<Level> levels(image.mips);
    u32 in = 256, out = 256;
    for (u32 m = 0; m < image.mips; ++m) {
        auto& [src, dst] = levels[m];
        src.image = 1, src.mip = m, src.at = {upload, in};
        src.w = std::max(1u, width >> m), src.h = std::max(1u, height >> m), src.d = 1;
        src.row_pitch = ((src.w + 3) / 4 + 1) * format_of(format).bytes;  // one padding block per row
        src.slice_pitch = src.row_pitch * ((src.h + 3) / 4);
        dst = src;
        dst.image = 2, dst.at = {readback, out};
        dst.row_pitch = dst.w * format_of(image.format).bytes;
        dst.slice_pitch = dst.row_pitch * dst.h;
        in += (src.slice_pitch + 255) & ~255u;
        out += (dst.slice_pitch + 255) & ~255u;
    }
    if (in + kArenaTail > g_arenas[upload].size || out + kArenaTail > g_arenas[readback].size) die("test arena too small");

    // A large image can cross several internal submissions. Check actual page reuse below.
    std::vector<VkBuffer> pages;
    for (u32 pass = 0; pass < 3; ++pass) {
        for (const auto& level : levels) {
            const auto& t = level.upload;
            u8* p = g_arenas[upload].map + t.at.offset;
            for (u32 y = 0; y < t.h; y += 4) fill_row(p + y / 4 * t.row_pitch, t, y, pass);
            send_cmd(t, Op::ImageUpload);
        }
        if (width == 36) pages.push_back(g_now->decode_buffer);
        if (bind_first && !pass) {
            // A deferred texture must own the blocks by the time the upload fence signals.
            submit_and_wait();
            if (u64(width) * height >= 128 * 128 && (decoded->memory.block != ~0u || decoded->packed.size() != levels.size()))
                die("expected deferred BC upload", format);
            memset(g_arenas[upload].map, 0xA5, in);
        }
        if (bind_first) {
            const bool deferred = decoded->memory.block == ~0u;
            bind_slot(Op::Textures, 0, 1);
            View* view = g_views.get(1);
            if (!view || view->image.get() != decoded || !decoded->image) die("texture missing after bind", format);
            auto& stage = g_ctx->stage[0];
            Variant shader{};
            if (deferred) {
                if (view->view || decoded->memory.block != ~0u) die("BC texture materialized on bind", format);
                // The shader uses s0 and t1, leaving the bound texture at t0 unused.
                shader.info.slots = {{dxbc::Kind::Sampler, dxbc::Unknown, 0, dxbc::kSamplers},
                                     {dxbc::Kind::Texture, dxbc::Tex2D, 1, dxbc::kResources + 1}};
                if (prepare_texture_views(stage, shader) || view->view || decoded->memory.block != ~0u ||
                    decoded->packed.size() != levels.size())
                    die("unused BC texture materialized", format);
            }
            shader.info.slots = {{dxbc::Kind::Texture, dxbc::Tex2D, 0, dxbc::kResources}};
            if (prepare_texture_views(stage, shader) != deferred || !view->view || decoded->memory.block == ~0u || !decoded->packed.empty())
                die("unexpected BC texture state on shader use", format);
        }
        for (const auto& level : levels) {
            const auto& t = level.read;
            CopyImageCmd copy{};
            copy.from = 1, copy.to = 2, copy.from_mip = copy.to_mip = t.mip;
            copy.w = t.w, copy.h = t.h, copy.d = 1;
            send_cmd(copy, Op::CopyImage);
            send_cmd(t, Op::ImageReadback);
        }
        submit_and_wait();
        for (const auto& level : levels) check_level(level, format, pass);
    }
    if (width == 36 && (!pages[0] || (pages[0] != pages[1] && pages[0] != pages[2] && pages[1] != pages[2]))) die("no page reused");
    ObjectCmd object{};
    object.id = 1;
    if (bind_first) {
        bind_slot(Op::Textures, 0, 0);
        send_cmd(object, Op::DestroyView);
    }
    send_cmd(object, Op::DestroyImage);
    object.id = 2;
    send_cmd(object, Op::DestroyImage);
}

// Large sampled RGB32 images also need conversion, but must never use deferred BC storage.
void test_padded_rgb32(u32 upload, u32 readback) {
    constexpr u32 rgb = 7;  // DXGI_FORMAT_R32G32B32_UINT
    ImageCmd image{};
    image.id = 1, image.format = rgb, image.bind = 8, image.dimension = 2;
    image.width = 129, image.height = 128, image.depth = image.layers = image.samples = image.mips = 1;
    send_cmd(image, Op::CreateImage);
    const Image* im = g_images.get(image.id);
    if (!im || im->vk() != VK_FORMAT_R32G32B32A32_UINT || im->memory.block == ~0u) die("unbound padded RGB32 image");
    if (format_of(rgb).bytes != 12 || format_of(rgb).decode || !(g_header->formats[rgb] & Sampled) || (g_header->formats[rgb] & NoBuffers))
        die("RGB32 buffer support changed by image fallback");
    TransferCmd t{};
    t.image = image.id, t.w = image.width, t.h = image.height, t.d = 1;
    t.row_pitch = (t.w + 1) * 12, t.slice_pitch = t.row_pitch * t.h;
    t.at = {upload, 256};
    u8* src = g_arenas[upload].map + t.at.offset;
    for (u32 y = 0; y < t.h; ++y) fill_row(src + y * t.row_pitch, t, y, 1);
    send_cmd(t, Op::ImageUpload);
    t.at = {readback, 512};
    u8* dst = g_arenas[readback].map + t.at.offset;
    memset(dst, 0xA5, t.slice_pitch);
    send_cmd(t, Op::ImageReadback);
    submit_and_wait();
    for (u32 y = 0; y < t.h; ++y) {
        const u32 at = y * t.row_pitch;
        if (memcmp(src + at, dst + at, t.w * 12)) die("RGB32 texel mismatch", y);
        for (u32 i = t.w * 12; i < t.row_pitch; ++i)
            if (dst[at + i] != 0xA5) die("RGB32 row padding overwritten", y);
    }
    send_cmd(ObjectCmd{{}, image.id}, Op::DestroyImage);
    puts("RGB32 Vulkan upload and readback regression passed");
}

// Reuse a pitched D24 source for two uploads in one submission. Conversion must
// preserve its high bytes and padding, even while the GPU is using both copies.
void test_depth_upload(u32 upload, u32 readback) {
    VkImageFormatProperties props;
    constexpr VkImageUsageFlags usage = VK_IMAGE_USAGE_DEPTH_STENCIL_ATTACHMENT_BIT | VK_IMAGE_USAGE_TRANSFER_SRC_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT;
    if (vkGetPhysicalDeviceImageFormatProperties(g_physical, VK_FORMAT_D32_SFLOAT_S8_UINT, VK_IMAGE_TYPE_2D, VK_IMAGE_TILING_OPTIMAL, usage, 0, &props)) {
        puts("D24 upload regression skipped (no D32 with stencil)");
        return;
    }
    ImageCmd image{};
    image.id = 1, image.format = 45, image.bind = 0x40, image.dimension = 2;
    image.width = 8, image.height = 2, image.depth = image.layers = image.samples = image.mips = 1;
    send_cmd(image, Op::CreateImage);
    const Image* im = g_images.get(image.id);
    if (!im || im->vk() != VK_FORMAT_D32_SFLOAT_S8_UINT) die("expected D24 fallback");
    constexpr u32 data[2][5] = {{0xAA000000, 0xAA000001, 0xAA7FFFFF, 0xAA800000, 0xDEADBEEF},
                                 {0x55FFFFFF, 0x55FFFFFE, 0x5500FFFF, 0x55123456, 0xDEADBEEF}};
    TransferCmd t{};
    t.at = {upload, 256}, t.image = image.id, t.w = 4, t.h = 2, t.d = 1;
    t.row_pitch = sizeof data[0], t.slice_pitch = sizeof data;
    u8* src = g_arenas[upload].map + t.at.offset;
    memcpy(src, data, sizeof data);
    for (u32 x : {0u, 4u}) {
        t.x = x;
        send_cmd(t, Op::ImageUpload);
        if (memcmp(src, data, sizeof data)) die("D24 upload changed the source", x);
    }
    t.at = {readback, 512}, t.x = 0, t.w = image.width;
    t.row_pitch = t.w * 4, t.slice_pitch = t.row_pitch * t.h;
    send_cmd(t, Op::ImageReadback);
    submit_and_wait();
    if (memcmp(src, data, sizeof data)) die("D24 completion changed the source");
    const u8* out = g_arenas[readback].map + t.at.offset;
    for (u32 y = 0; y < t.h; ++y)
        for (u32 x = 0; x < t.w; ++x) {
            u32 value;
            memcpy(&value, out + y * t.row_pitch + x * 4, 4);
            if ((value & 0xFFFFFF) != (data[y][x % 4] & 0xFFFFFF)) die("D24 depth mismatch", y * t.w + x);
        }
    send_cmd(ObjectCmd{{}, image.id}, Op::DestroyImage);
    puts("D24 repeated upload and readback regression passed");
}

template <size_t N>
void clear_rects(ClearCmd all, const int32_t (&rects)[N][4]) {
    struct Rects : ClearRectsCmd { int32_t r[N][4]; } c{};
    static_assert(sizeof c == sizeof(ClearRectsCmd) + sizeof rects);
    c.all = all, c.count = N;
    memcpy(c.r, rects, sizeof rects);
    send_cmd(c, Op::ClearRects);
}

void create_target_view(u32 id, u32 image) {
    ViewCmd v{};
    v.id = id, v.resource = image, v.kind = ViewKind::Target, v.format = kRGBA8;
    v.dimension = dxbc::Tex2D, v.count = v.mips = 1;
    send_cmd(v, Op::CreateView);
    if (const View* view = g_views.get(id); !view || !view->view) die("cannot create test target", id);
}

void create_target(u32 id, u32 width, u32 height, u32 bind = 0x20) {
    ImageCmd image{};
    image.id = id, image.format = kRGBA8, image.bind = bind, image.dimension = 2;
    image.width = width, image.height = height;
    image.depth = image.mips = image.layers = image.samples = 1;
    send_cmd(image, Op::CreateImage);
    create_target_view(id, id);
}

using Pixel = std::array<u8, 4>;

ClearCmd color(u32 view, Pixel p) {
    ClearCmd c{};
    c.view = view;
    for (u32 i = 0; i < 4; ++i) c.f[i] = p[i] / 255.f;
    return c;
}

constexpr u32 kStripSide = 8;
void begin_strip_test(u32 upload, u32 width = kStripSide, u32 height = kStripSide);
void end_strip_test();

void test_attachment_clears(u32 upload, u32 readback, const auto& expect) {
    const char* mode = g_old ? "render pass" : "dynamic rendering";
    log("Testing Vulkan attachment clears (%s)", mode);
    constexpr int w = 17, h = 11;
    constexpr Pixel red{255, 0, 0, 255}, green{0, 255, 0, 255}, blue{0, 0, 255, 255};
    constexpr Pixel yellow{255, 255, 0, 0}, cyan{0, 255, 255, 255};

    begin_strip_test(upload, w, h);
    TransferCmd reads[4]{};
    u32 offset = g_old ? 16384 : 0;  // separate results for the two rendering paths
    for (u32 id = 1; id <= 4; ++id) {
        auto& t = reads[id - 1];
        t.image = id, t.at = {readback, offset};
        t.w = id == 4 ? 2 * w : w, t.h = id == 4 ? 2 * h : h, t.d = 1;
        if (id != 1) create_target(id, t.w, t.h);
        t.row_pitch = t.w * 4, t.slice_pitch = t.row_pitch * t.h;
        offset += (t.slice_pitch + 255) & ~255u;
    }

    // A covering rectangle anywhere in the list replaces the old clear for just that view.
    send_cmd(color(1, blue), Op::ClearTarget);
    clear_rects(color(3, blue), {{0, 0, w, h}});
    send_cmd(color(4, cyan), Op::ClearTarget);
    send_cmd(color(2, green), Op::ClearTarget);
    clear_rects(color(1, red), {{1, 1, 3, 3}, {-2, -1, w + 1, h + 2}});
    expect("");

    ClearRectsCmd empty{};
    empty.all = color(1, green);
    send_cmd(empty, Op::ClearRects);
    clear_rects(color(2, red), {{3, 0, 3, h}, {w, 0, w + 2, h}, {6, 6, 2, 1}});
    expect("");

    // Only target 3 needs its background now. Readback would flush the whole queue.
    clear_rects(color(3, yellow), {{-2, 2, 5, 7}, {w - 3, h - 4, w + 2, h + 2}});
    expect("[CC]");

    // Two strip vertices start a pass without generating any fragments. Target 4
    // needs a separate full-size clear, while 2 and 1 can still use loadOp=CLEAR.
    // Leave a hole to test colour slot numbering.
    TargetsCmd targets{};
    targets.target[0] = 2, targets.target[2] = 1, targets.target[3] = 4;
    send_cmd(targets, Op::Targets);
    send_cmd(DrawCmd{{}, 2, 1}, Op::Draw);
    expect("[][D");
    clear_rects(color(1, yellow), {{2, 1, w - 2, h - 1}});
    expect("C");
    send_cmd(TargetsCmd{}, Op::Targets);
    for (const auto& t : reads) {
        send_cmd(t, Op::ImageReadback);
        if (t.image == 1) continue;  // owned by the strip fixture
        ObjectCmd obj{};
        obj.id = t.image;
        send_cmd(obj, Op::DestroyView);
        send_cmd(obj, Op::DestroyImage);
    }
    end_strip_test();
    expect("]RRRR");

    constexpr Pixel background[] = {red, green, blue, cyan};
    for (const auto& t : reads) {
        const u8* out = g_arenas[readback].map + t.at.offset;
        for (u32 y = 0; y < t.h; ++y)
            for (u32 x = 0; x < t.w; ++x) {
                Pixel want = background[t.image - 1];
                if (t.image == 1 && x >= 2 && x < w - 2 && y >= 1 && y < h - 1) want = yellow;
                if (t.image == 3 && ((x < 5 && y >= 2 && y < 7) || (x >= w - 3 && y >= h - 4))) want = yellow;
                const u8* got = out + y * t.row_pitch + x * 4;
                for (u32 c = 0; c < 4; ++c)
                    if (got[c] != want[c]) {
                        log("%s target %u (%u,%u) channel %u: got %u, expected %u", mode, t.image, x, y, c, got[c], want[c]);
                        die("attachment clear mismatch", t.image);
                    }
            }
    }
    printf("Vulkan attachment clear regression passed (%s)\n", mode);
}

template <size_t N>
void create_shader(u32 id, const u32 (&code)[N]) {
    struct Program : ShaderCmd { u32 words_in[(N + 1) & ~1u]; } s{};
    s.id = id, s.words = N;
    memcpy(s.words_in, code, sizeof code);
    send_cmd(s, Op::CreateShader);
}

// A single-sample strip covering the viewport, with no depth test or discard.
// Each pixel contributes exactly one sample to a precise occlusion query.
void begin_strip_test(u32 upload, u32 width, u32 height) {
    send_cmd(ContextCmd{{}, 1, 0}, Op::Context);
    create_target(1, width, height);
    // vs_5_0: float4 vs(float4 p : POSITION) : SV_Position { return p; }
    create_shader(2, {0x10050u, 16u, 0x100086Au, 0x300005Fu, 0x1010F2u, 0u, 0x4000067u, 0x1020F2u, 0u, 1u,
                      0x5000036u, 0x1020F2u, 0u, 0x101E46u, 0u, 0x100003Eu});
    // ps_5_0: float4 ps() : SV_Target { return 1; }
    create_shader(1, {0x50u, 15u, 0x100086Au, 0x3000065u, 0x1020F2u, 0u, 0x8000036u, 0x1020F2u, 0u, 0x4002u,
                      0x3F800000u, 0x3F800000u, 0x3F800000u, 0x3F800000u, 0x100003Eu});
    send_cmd(ObjectCmd{{}, 2, 1}, Op::Shader);
    send_cmd(ObjectCmd{{}, 1, 0}, Op::Shader);

    constexpr float positions[][4] = {{-1, 1, 0, 1}, {1, 1, 0, 1}, {-1, -1, 0, 1}, {1, -1, 0, 1}};
    memcpy(g_arenas[upload].map, positions, sizeof positions);
    send_cmd(BufferCmd{{}, 1, sizeof positions, {upload, 0}, 1, 0}, Op::CreateBuffer);
    struct Layout : LayoutCmd { LayoutElement position; } layout{};
    layout.id = layout.count = 1;
    layout.position.format = 2;  // DXGI_FORMAT_R32G32B32A32_FLOAT
    send_cmd(layout, Op::CreateLayout);
    send_cmd(ObjectCmd{{}, 1}, Op::Layout);
    struct Vertices : VertexBuffersCmd { VertexBuffer vb; u32 pad; } vertices{};
    vertices.count = 1, vertices.vb = {1, sizeof positions[0], 0};
    send_cmd(vertices, Op::VertexBuffers);
    send_cmd(ObjectCmd{{}, 5}, Op::Topology);  // triangle strip
}

void end_strip_test() {
    send_cmd(ContextCmd{{}, 1, 1}, Op::Context);
    for (Op op : {Op::DestroyView, Op::DestroyImage, Op::DestroyBuffer, Op::DestroyLayout, Op::DestroyShader})
        send_cmd(ObjectCmd{{}, 1}, op);
    send_cmd(ObjectCmd{{}, 2}, Op::DestroyShader);
    submit_and_wait();
}

void strip_viewport(u32 width, u32 x = 0) {
    ViewportsCmd v{};
    v.count = 1, v.v[0][0] = float(x), v.v[0][2] = float(width), v.v[0][3] = kStripSide, v.v[0][5] = 1;
    send_cmd(v, Op::Viewports);
}

void draw_strip(u32 width, u32 x = 0) {
    strip_viewport(width, x);
    send_cmd(DrawCmd{{}, 4, 1}, Op::Draw);
}

void test_lazy_texture_upload(u32 upload, u32 readback) {
    constexpr Pixel texel{17, 63, 129, 211};
    constexpr u32 side = kStripSide;
    std::array<Pixel, side * side> pixels;
    pixels.fill(texel);
    begin_strip_test(upload);
    // ps_5_0: return t0.Load(int3(int2(SV_Position.xy), 0));
    create_shader(3, {0x50u, 34u, 0x100086Au, 0x4001858u, 0x107000u, 0u, 0x5555u,
                      0x4002064u, 0x101032u, 0u, 1u, 0x3000065u, 0x1020F2u, 0u,
                      0x2000068u, 1u, 0x500001Cu, 0x100032u, 0u, 0x101E46u, 0u,
                      0x5000036u, 0x1000C2u, 0u, 0x4001u, 0u,
                      0x700002Du, 0x1020F2u, 0u, 0x100E46u, 0u, 0x107E46u, 0u, 0x100003Eu});
    TargetsCmd targets{};
    targets.target[0] = 1;
    send_cmd(targets, Op::Targets);

    enum class Update { Full, Partial, None };
    struct Case { Update update; u32 mips; };
    // A full mip 0 upload only replaces the entire image in the first case.
    constexpr Case cases[] = {{Update::Full, 1}, {Update::Full, 2}, {Update::Partial, 1}, {Update::None, 1}};
    for (u32 i = 0; i < std::size(cases); ++i) {
        const auto [update, mips] = cases[i];
        ImageCmd image{};
        image.id = 2, image.format = kRGBA8, image.bind = 8, image.dimension = 2;
        image.width = image.height = side;
        image.depth = image.layers = image.samples = 1, image.mips = mips;
        send_cmd(image, Op::CreateImage);
        const Image* texture = g_images.get(image.id);
        if (!texture || !texture->image || texture->memory.block != ~0u) die("expected unbound sampled texture", i);

        ViewCmd srv{};
        srv.id = srv.resource = image.id, srv.kind = ViewKind::Texture, srv.format = kRGBA8;
        srv.dimension = dxbc::Tex2D, srv.count = 1, srv.mips = mips;
        send_cmd(srv, Op::CreateView);
        bind_slot(Op::Textures, 0, srv.id);
        const View* view = g_views.get(srv.id);
        if (!view || view->view || texture->memory.block != ~0u) die("sampled texture materialized on SRV bind", i);
        // Paint white first. This shader does not use t0, even when it is bound.
        send_cmd(ObjectCmd{{}, 1, 0}, Op::Shader);
        draw_strip(side);
        if (view->view || texture->memory.block != ~0u) die("unused sampled texture materialized", i);

        const bool overwrites_image = update == Update::Full && mips == 1;
        if (overwrites_image) {
            watched_clear_image = texture->image;
            watched_image_clears = 0;
        }
        TransferCmd t{};
        t.image = image.id, t.d = 1;
        if (update != Update::None) {
            t.at = {upload, 256};
            const bool partial = update == Update::Partial;
            t.x = t.y = partial ? 1 : 0;
            t.w = t.h = partial ? 1 : side;
            t.row_pitch = t.w * sizeof(Pixel), t.slice_pitch = t.row_pitch * t.h;
            memcpy(g_arenas[upload].map + t.at.offset, pixels.data(), t.slice_pitch);
            send_cmd(t, Op::ImageUpload);
        }
        send_cmd(ObjectCmd{{}, 3, 0}, Op::Shader);
        draw_strip(side);
        if (!view->view || texture->memory.block == ~0u) die("sampled texture missing on shader use", i);
        if (overwrites_image) {
            watched_clear_image = VK_NULL_HANDLE;
            if (watched_image_clears) die("full texture upload issued an initial clear", watched_image_clears);
        }

        t.image = 1, t.at = {readback, 0}, t.x = t.y = 0;
        t.w = t.h = side, t.row_pitch = side * sizeof(Pixel), t.slice_pitch = t.row_pitch * side;
        u8* out = g_arenas[readback].map;
        memset(out, 0xA5, t.slice_pitch);
        send_cmd(t, Op::ImageReadback);
        const u32 blank_offset = t.slice_pitch;
        if (mips == 2) {
            t.image = image.id, t.mip = 1, t.at.offset = blank_offset;
            t.w = t.h = side / 2, t.row_pitch = t.w * sizeof(Pixel), t.slice_pitch = t.row_pitch * t.h;
            memset(out + blank_offset, 0xA5, t.slice_pitch);
            send_cmd(t, Op::ImageReadback);
        }
        bind_slot(Op::Textures, 0, 0);
        send_cmd(ObjectCmd{{}, srv.id}, Op::DestroyView);
        send_cmd(ObjectCmd{{}, image.id}, Op::DestroyImage);
        submit_and_wait();

        for (u32 y = 0; y < side; ++y)
            for (u32 x = 0; x < side; ++x) {
                const Pixel want = update == Update::Full || (update == Update::Partial && x == 1 && y == 1) ? texel : Pixel{};
                if (memcmp(out + (y * side + x) * sizeof(Pixel), want.data(), sizeof(Pixel))) {
                    log("lazy texture shader read mismatch at (%u,%u)", x, y);
                    die("lazy texture upload case", i);
                }
            }
        if (mips == 2 && std::any_of(out + blank_offset, out + blank_offset + t.slice_pitch, [](u8 byte) { return byte != 0; }))
            die("untouched texture mip is not zero", i);
    }
    send_cmd(ObjectCmd{{}, 3}, Op::DestroyShader);
    end_strip_test();
    puts("Vulkan lazy texture upload regression passed");
}

void test_target_changes(u32 upload, u32 readback, const auto& expect) {
    const char* mode = g_old ? "render pass" : "dynamic rendering";
    log("Testing Vulkan target changes (%s)", mode);
    constexpr Pixel white{255, 255, 255, 255}, red{255, 0, 0, 255}, green{0, 255, 0, 255}, blue{0, 0, 255, 255};
    begin_strip_test(upload);
    create_target(2, kStripSide, kStripSide);
    create_target(3, kStripSide, kStripSide);
    TargetsCmd a{}, b{};
    a.target[0] = 1, b.target[0] = 2;
    send_cmd(color(1, red), Op::ClearTarget);
    send_cmd(a, Op::Targets);
    draw_strip(1);
    expect("[D");

    // Only state changes in the gap. Keep the pass and apply the new viewport.
    send_cmd(TargetsCmd{}, Op::Targets);
    strip_viewport(1, 2);
    send_cmd(a, Op::Targets);
    send_cmd(DrawCmd{{}, 4, 1}, Op::Draw);
    expect("D");

    // Equal formats and dimensions still refer to different images.
    send_cmd(b, Op::Targets);
    draw_strip(kStripSide);
    expect("][D");
    send_cmd(a, Op::Targets);
    draw_strip(1, 4);
    expect("][D");

    // A real draw with no attachments must leave the red columns intact.
    send_cmd(TargetsCmd{}, Op::Targets);
    draw_strip(2);
    expect("][D");
    // Grow the render area with just a viewport change, without rebinding
    // targets. Also keep the case where the client explicitly rebinds none.
    draw_strip(4);
    expect("][D");
    send_cmd(TargetsCmd{}, Op::Targets);
    draw_strip(kStripSide);
    expect("][D");
    send_cmd(a, Op::Targets);
    draw_strip(1, 6);
    expect("][D");

    // A clear after switching targets cannot use the old pass's slot zero.
    send_cmd(b, Op::Targets);
    send_cmd(color(2, green), Op::ClearTarget);
    expect("]");
    draw_strip(2);
    expect("[D");
    clear_rects(color(2, blue), {{3, 0, 5, kStripSide}});
    expect("C");

    // Recycle the bound view ID without allocating an image or submitting in
    // between. Both images stay readable so a stale framebuffer is observable.
    send_cmd(ObjectCmd{{}, 2}, Op::DestroyView);
    expect("]");
    create_target_view(2, 3);
    send_cmd(b, Op::Targets);
    draw_strip(kStripSide);
    expect("[D");
    send_cmd(TargetsCmd{}, Op::Targets);

    TransferCmd reads[3]{};
    u32 offset = g_old ? 49152 : 32768;  // keep both paths' results separate
    for (u32 id = 1; id <= 3; ++id) {
        auto& t = reads[id - 1];
        t.image = id, t.at = {readback, offset};
        t.w = t.h = kStripSide, t.d = 1;
        t.row_pitch = t.w * 4, t.slice_pitch = t.row_pitch * t.h;
        offset += (t.slice_pitch + 255) & ~255u;
        send_cmd(t, Op::ImageReadback);
    }
    expect("]RRR");
    for (u32 id : {2u, 3u}) {
        send_cmd(ObjectCmd{{}, id}, Op::DestroyView);
        send_cmd(ObjectCmd{{}, id}, Op::DestroyImage);
    }
    end_strip_test();

    for (const auto& t : reads) {
        const u8* out = g_arenas[readback].map + t.at.offset;
        for (u32 y = 0; y < t.h; ++y)
            for (u32 x = 0; x < t.w; ++x) {
                Pixel want = white;
                if (t.image == 1 && x % 2) want = red;
                if (t.image == 2 && x >= 2) want = x >= 3 && x < 5 ? blue : green;
                const u8* got = out + y * t.row_pitch + x * 4;
                if (!std::equal(want.begin(), want.end(), got)) {
                    log("%s target %u (%u,%u): got %u %u %u %u, expected %u %u %u %u", mode, t.image, x, y,
                        got[0], got[1], got[2], got[3], want[0], want[1], want[2], want[3]);
                    die("target change mismatch", t.image);
                }
            }
    }
    printf("Vulkan target change regression passed (%s)\n", mode);
}

void test_framebuffer_cache(u32 upload) {
    if (!g_old) return;
    begin_strip_test(upload);
    constexpr u32 last = kFramebufferCacheSize + 2;
    TargetsCmd target{};
    auto draw_to = [&](u32 id) {
        target.target[0] = id;
        send_cmd(target, Op::Targets);
        draw_strip(kStripSide);
    };
    auto cached = [](u32 id) -> VkFramebuffer {
        auto view = g_views.get(id)->view;
        for (const auto& entry : g_framebuffers)
            if (entry.key.count == 1 && entry.key.views[0] == view) return entry.framebuffer;
        return {};
    };
    draw_to(1);
    const auto first = cached(1);
    if (!first) die("framebuffer was not cached");
    for (u32 id = 2; id <= last; ++id) {
        create_target(id, kStripSide, kStripSide);
        draw_to(id);
        draw_to(1);
        if (cached(1) != first || g_framebuffers.size() > kFramebufferCacheSize)
            die("framebuffer reuse or cache limit failed", id);
    }
    if (cached(2) || !cached(last)) die("framebuffer eviction failed");
    for (u32 id = 2; id <= last; ++id) {
        const auto view = g_views.get(id)->view;
        send_cmd(ObjectCmd{{}, id}, Op::DestroyView);
        for (const auto& entry : g_framebuffers)
            if (entry.key.views[0] == view) die("framebuffer retained a destroyed view", id);
        send_cmd(ObjectCmd{{}, id}, Op::DestroyImage);
    }
    end_strip_test();
    puts("Vulkan framebuffer cache regression passed");
}

void test_render_barriers(u32 upload, Place readback, const u8* mapped, const auto& expect) {
    constexpr u32 side = kStripSide, half = side / 2;
    constexpr Pixel white{255, 255, 255, 255}, red{255, 0, 0, 255};
    begin_strip_test(upload);
    create_target(2, side, side, 0x28);  // render target and shader resource
    ViewCmd srv{};
    srv.id = 3, srv.resource = 2, srv.kind = ViewKind::Texture, srv.format = kRGBA8;
    srv.dimension = dxbc::Tex2D, srv.count = srv.mips = 1;
    send_cmd(srv, Op::CreateView);
    SamplerCmd sampler{};
    sampler.id = 1;
    for (auto& address : sampler.address) address = 3;  // clamp, point sampling
    send_cmd(sampler, Op::CreateSampler);
    for (u32 stage : {0u, 1u}) bind_slot(Op::Samplers, stage, sampler.id);

    // ps_5_0: return t0.SampleLevel(s0, float2(.5, .5), 0);
    create_shader(3, {0x50u, 25u, 0x100086Au, 0x300005Au, 0x106000u, 0u, 0x4001858u, 0x107000u, 0u, 0x5555u,
                      0x3000065u, 0x1020F2u, 0u, 0xB000048u, 0x1020F2u, 0u, 0x4001u, 0x3F000000u, 0x107E46u, 0u,
                      0x106000u, 0u, 0x4001u, 0u, 0x100003Eu});
    // vs_5_0: return p * t0.SampleLevel(s0, float2(.5, .5), 0);
    // The white texel preserves the strip. A zero texel collapses it.
    create_shader(4, {0x10050u, 38u, 0x100086Au, 0x300005Au, 0x106000u, 0u, 0x4001858u, 0x107000u, 0u, 0x5555u,
                      0x300005Fu, 0x1010F2u, 0u, 0x4000067u, 0x1020F2u, 0u, 1u, 0x2000068u, 1u,
                      0xB000048u, 0x1000F2u, 0u, 0x4001u, 0x3F000000u, 0x107E46u, 0u, 0x106000u, 0u, 0x4001u, 0u,
                      0x7000038u, 0x1020F2u, 0u, 0x101E46u, 0u, 0x100E46u, 0u, 0x100003Eu});

    TargetsCmd producer{}, consumer{};
    producer.target[0] = 2, consumer.target[0] = 1;
    TransferCmd t{};
    t.image = 1, t.at = readback;
    t.w = t.h = side, t.d = 1;
    t.row_pitch = side * 4, t.slice_pitch = t.row_pitch * side;
    struct Case { bool fragment, vertex; };
    constexpr Case cases[] = {{false, false}, {false, true}, {true, false}, {true, true}};
    for (auto [fragment, vertex] : cases) {
        send_cmd(producer, Op::Targets);
        draw_strip(side);
        expect("[D");
        trace_barriers = fragment ? BarrierTrace::Fragment : BarrierTrace::Attachments;
        send_cmd(consumer, Op::Targets);
        send_cmd(color(1, red), Op::ClearTarget);
        if (fragment) {
            bind_slot(Op::Textures, 0, srv.id);
            send_cmd(ObjectCmd{{}, 3, 0}, Op::Shader);
        }
        draw_strip(half);
        expect("]N[D");

        if (vertex) {
            // Same targets. The second draw is the first pre-fragment
            // reader of the previous pass, so it must wait for a full barrier.
            bind_slot(Op::Textures, 1, srv.id);
            send_cmd(ObjectCmd{{}, 4, 1}, Op::Shader);
            draw_strip(half, half);
            expect("]F[D");
        }
        // Also test readback straight after the narrow dependency, with
        // no intervening vertex read or submission to force synchronization.
        send_cmd(t, Op::ImageReadback);
        expect("]FR");
        trace_barriers = BarrierTrace::Off;
        t.at.offset += t.slice_pitch;
        for (u32 stage : {0u, 1u}) {
            bind_slot(Op::Textures, stage, 0);
            send_cmd(ObjectCmd{{}, stage + 1, stage}, Op::Shader);
        }
    }
    send_cmd(ObjectCmd{{}, sampler.id}, Op::DestroySampler);
    send_cmd(ObjectCmd{{}, srv.id}, Op::DestroyView);
    send_cmd(ObjectCmd{{}, 2}, Op::DestroyView);
    send_cmd(ObjectCmd{{}, 2}, Op::DestroyImage);
    for (u32 id : {3u, 4u}) send_cmd(ObjectCmd{{}, id}, Op::DestroyShader);
    end_strip_test();

    for (u32 i = 0; i < std::size(cases); ++i) {
        const u8* out = mapped + readback.offset + i * t.slice_pitch;
        for (u32 y = 0; y < side; ++y)
            for (u32 x = 0; x < side; ++x) {
                const Pixel& want = x < half || cases[i].vertex ? white : red;
                if (memcmp(out + y * t.row_pitch + x * 4, want.data(), 4)) die("render barrier pixel mismatch", i);
            }
    }
    puts("Vulkan render barrier regression passed");
}

// As in ring_loop, each command sees only the following published bytes.
template <typename... T>
void run_batch(T... commands) {
    static_assert(((sizeof(T) % 8 == 0) && ...));
    alignas(8) std::array<u8, (sizeof(T) + ...)> bytes;
    auto* at = bytes.data();
    auto append = [&](auto& c) {
        c.size = sizeof c;
        memcpy(at, &c, sizeof c);
        at += sizeof c;
    };
    (append(commands), ...);
    std::span<const u8> next(bytes);
    while (!next.empty()) {
        const auto* c = reinterpret_cast<const Command*>(next.data());
        next = next.subspan(c->size);
        run(c, next);
    }
}

void test_depth_transitions(u32 upload, u32 readback, std::string& trace, auto expect) {
    const char* mode = g_old ? "render pass" : "dynamic rendering";
    log("Testing Vulkan D32_SFLOAT depth transitions (%s)", mode);
    constexpr Pixel white{255, 255, 255, 255}, red{255, 0, 0, 255};
    begin_strip_test(upload);
    ImageCmd image{};
    image.id = 2, image.format = 40, image.bind = 0x40, image.dimension = 2;  // DXGI_FORMAT_D32_FLOAT, depth-stencil
    image.width = image.height = kStripSide;
    image.depth = image.mips = image.layers = image.samples = 1;
    send_cmd(image, Op::CreateImage);
    ViewCmd depth{};
    depth.id = depth.resource = image.id, depth.kind = ViewKind::Depth, depth.format = image.format;
    depth.dimension = dxbc::Tex2D, depth.count = depth.mips = 1;
    send_cmd(depth, Op::CreateView);

    constexpr u32 disabled = 1, read_only = 2, writable = 3, less = 2;  // D3D11_COMPARISON_LESS
    send_cmd(DepthCmd{{}, disabled, 0, 1, less}, Op::CreateDepth);
    send_cmd(DepthCmd{{}, read_only, 1, 0, less}, Op::CreateDepth);
    send_cmd(DepthCmd{{}, writable, 1, 1, less}, Op::CreateDepth);
    ClearCmd clear{};
    clear.view = depth.id, clear.flags = 1, clear.f[0] = .5f;
    send_cmd(clear, Op::ClearDepth);
    send_cmd(color(1, red), Op::ClearTarget);
    submit_and_wait();  // Start the draws with stored depth, no pending clear.

    TargetsCmd targets{};
    targets.target[0] = 1, targets.depth = depth.id;
    send_cmd(targets, Op::Targets);
    auto column = [](u32 x, u32 state, float z) {
        send_cmd(ObjectCmd{{}, state}, Op::DepthState);
        ViewportsCmd v{};
        v.count = 1, v.v[0][0] = float(x), v.v[0][2] = 1, v.v[0][3] = kStripSide;
        v.v[0][4] = v.v[0][5] = z;
        send_cmd(v, Op::Viewports);
        send_cmd(DrawCmd{{}, 4, 1}, Op::Draw);
    };
    TransferCmd t{};
    t.at = {readback, g_old ? 212992u : 196608u};
    t.w = t.h = kStripSide, t.d = 1;
    t.row_pitch = t.w * 4, t.slice_pitch = t.row_pitch * t.h;
    auto read_image = [&](u32 id) {
        t.image = id;
        send_cmd(t, Op::ImageReadback);
        const u8* out = g_arenas[readback].map + t.at.offset;
        t.at.offset += t.slice_pitch;
        return out;
    };

    // Limit these draws to column zero, which the transition test overwrites.
    command_trace = &trace;
    strip_viewport(1);
    const DrawCmd draw{{Op::Draw}, 4, 1};
    const ContextCmd boundary{{Op::Context}, 1, 0};
    const ObjectCmd read{{Op::DepthState}, read_only}, write{{Op::DepthState}, writable};
    const TargetsCmd unbind{{Op::Targets}, {1}};  // detach depth only
    targets.op = Op::Targets;
    clear.op = Op::ClearDepth;
    const bool eligible = g_old && g_store_none;
    run_batch(read, draw, ObjectCmd{{Op::DepthState}, disabled}, draw, boundary);
    expect(eligible ? "[NDD]" : "[DD]");
    const u8* preserved = read_image(image.id);
    expect("R");

    // A restored binding can still write in this pass. Never split it to use NONE.
    run_batch(read, draw, unbind, write, targets, draw, boundary);
    expect("[DD]");
    const u8* mixed = read_image(image.id);
    expect("R");
    run_batch(read, draw, clear, draw, boundary);
    expect("[DCD]");
    run_batch(clear, draw, boundary);  // pending depth loadOp=CLEAR
    expect("[D]");
    run_batch(draw, unbind, write, draw, boundary);  // actual change of attachments
    expect(eligible ? "[ND][D]" : "[D][D]");
    run_batch(targets, read, draw);  // publication ends before the pass does
    run_batch(boundary);
    expect("[D]");
    const bool supported = g_store_none;
    g_store_none = false;
    run_batch(draw, boundary);
    expect("[D]");
    g_store_none = supported;
    command_trace = nullptr;

    // Keep both targets bound. Disabled testing must ignore even an enabled write mask.
    column(0, disabled, .75f);
    column(1, read_only, .25f);
    column(2, read_only, .75f);
    column(3, writable, .25f);
    const u8* before = read_image(image.id);

    // Clear immediately after a read-only draw. The next .625 fragments only pass after the clear.
    column(4, read_only, .25f);
    clear.f[0] = .75f;
    send_cmd(clear, Op::ClearDepth);
    column(5, read_only, .625f);
    column(6, writable, .625f);
    column(7, writable, .875f);
    send_cmd(TargetsCmd{}, Op::Targets);
    const u8* after = read_image(image.id);
    const u8* pixels = read_image(1);
    for (u32 id : {disabled, read_only, writable}) send_cmd(ObjectCmd{{}, id}, Op::DestroyDepth);
    send_cmd(ObjectCmd{{}, depth.id}, Op::DestroyView);
    send_cmd(ObjectCmd{{}, image.id}, Op::DestroyImage);
    end_strip_test();

    for (u32 y = 0; y < t.h; ++y)
        for (u32 x = 0; x < t.w; ++x) {
            const u32 offset = y * t.row_pitch + x * 4;
            float original, written, first, last;
            memcpy(&original, preserved + offset, sizeof original);
            memcpy(&written, mixed + offset, sizeof written);
            if (original != .5f || written != (x ? .5f : 0.f)) die("read-only or mixed depth store mismatch", offset);
            memcpy(&first, before + offset, sizeof first);
            memcpy(&last, after + offset, sizeof last);
            const float want_first = x == 3 ? .25f : .5f, want_last = x == 6 ? .625f : .75f;
            const Pixel& want = x == 2 || x == 7 ? red : white;
            const u8* got = pixels + offset;
            if (first != want_first || last != want_last || memcmp(got, want.data(), 4)) {
                log("%s D32 (%u,%u): depth %g -> %g, expected %g -> %g, RGBA %u %u %u %u, expected %u %u %u %u",
                    mode, x, y, first, last, want_first, want_last, got[0], got[1], got[2], got[3], want[0], want[1], want[2], want[3]);
                die("depth transition mismatch", x);
            }
        }
    printf("Vulkan D32_SFLOAT depth transition regression passed (%s)\n", mode);
}

void test_texture_load(u32 upload, u32 readback) {
    constexpr Pixel texels[2][3] = {
        {{11, 21, 31, 41}, {12, 22, 32, 42}, {13, 23, 33, 43}},
        {{51, 61, 71, 81}, {52, 62, 72, 82}, {53, 63, 73, 83}},
    };
    constexpr Pixel mip1{91, 101, 111, 121};
    begin_strip_test(upload);
    create_target(2, kStripSide, kStripSide);
    create_target(3, kStripSide, kStripSide);
    ImageCmd image{};
    image.id = 4, image.format = kRGBA8, image.bind = 8, image.dimension = 2;
    image.width = std::size(texels[0]), image.height = std::size(texels);
    image.depth = image.layers = image.samples = 1, image.mips = 2;
    send_cmd(image, Op::CreateImage);
    TransferCmd t{};
    t.image = image.id, t.at = {upload, 256};
    t.w = image.width, t.h = image.height, t.d = 1;
    t.row_pitch = sizeof texels[0], t.slice_pitch = sizeof texels;
    memcpy(g_arenas[upload].map + t.at.offset, texels, sizeof texels);
    send_cmd(t, Op::ImageUpload);
    TransferCmd level = t;
    level.mip = 1, level.at = {upload, 512};
    level.w = level.h = 1, level.row_pitch = level.slice_pitch = sizeof mip1;
    memcpy(g_arenas[upload].map + level.at.offset, mip1.data(), sizeof mip1);
    send_cmd(level, Op::ImageUpload);
    ViewCmd srv{};
    srv.id = srv.resource = image.id, srv.kind = ViewKind::Texture, srv.format = kRGBA8;
    srv.dimension = dxbc::Tex2D, srv.count = 1, srv.mips = image.mips;
    send_cmd(srv, Op::CreateView);
    bind_slot(Op::Textures, 0, srv.id);

    // ps_5_0: o0 = t0.Load(int3(int2(SV_Position.xy) - 1, 0)), including a border on all sides.
    // o1.x reads the same alpha alone. o1.yzw read alpha at (0,0) with integer mips 2, -1 and INT_MIN.
    // o2.xy read red and alpha separately at the same coordinates in mip 1 (1x1).
    // o2.zw use r0.zzzx to read red and alpha at (0,0) with mip int(SV_Position.x) - 1.
    create_shader(3, {0x50u, 117u, 0x100086Au, 0x4001858u, 0x107000u, 0u, 0x5555u,
                      0x4002064u, 0x101032u, 0u, 1u, 0x3000065u, 0x1020F2u, 0u, 0x3000065u, 0x1020F2u, 1u,
                      0x3000065u, 0x1020F2u, 2u,
                      0x2000068u, 1u, 0x500001Cu, 0x100032u, 0u, 0x101E46u, 0u,
                      0x700001Eu, 0x100032u, 0u, 0x100E46u, 0u, 0x4001u, ~0u,
                      0x5000036u, 0x1000C2u, 0u, 0x4001u, 0u,
                      0x700002Du, 0x1020F2u, 0u, 0x100E46u, 0u, 0x107E46u, 0u,
                      0x700002Du, 0x102012u, 1u, 0x100E46u, 0u, 0x107FF6u, 0u,
                      0xA00002Du, 0x102022u, 1u, 0x4002u, 0u, 0u, 0u, 2u, 0x107FF6u, 0u,
                      0xA00002Du, 0x102042u, 1u, 0x4002u, 0u, 0u, 0u, ~0u, 0x107FF6u, 0u,
                      0xA00002Du, 0x102082u, 1u, 0x4002u, 0u, 0u, 0u, 0x80000000u, 0x107FF6u, 0u,
                      0x5000036u, 0x100082u, 0u, 0x4001u, 1u,
                      0x700002Du, 0x102012u, 2u, 0x100E46u, 0u, 0x107006u, 0u,
                      0x700002Du, 0x102022u, 2u, 0x100E46u, 0u, 0x107FF6u, 0u,
                      0x700002Du, 0x102042u, 2u, 0x1002A6u, 0u, 0x107006u, 0u,
                      0x700002Du, 0x102082u, 2u, 0x1002A6u, 0u, 0x107FF6u, 0u, 0x100003Eu});
    send_cmd(ObjectCmd{{}, 3, 0}, Op::Shader);
    TargetsCmd targets{};
    targets.target[0] = 1, targets.target[1] = 2, targets.target[2] = 3;
    send_cmd(targets, Op::Targets);
    draw_strip(kStripSide);
    send_cmd(TargetsCmd{}, Op::Targets);
    bind_slot(Op::Textures, 0, 0);

    const u32 base = g_old ? 180224u : 163840u;
    t.w = t.h = kStripSide, t.row_pitch = t.w * 4, t.slice_pitch = t.row_pitch * t.h;
    for (u32 i = 0; i < 3; ++i) {
        t.image = i + 1, t.at = {readback, base + i * t.slice_pitch};
        send_cmd(t, Op::ImageReadback);
    }
    for (u32 id : {2u, 3u, 4u}) {
        send_cmd(ObjectCmd{{}, id}, Op::DestroyView);
        send_cmd(ObjectCmd{{}, id}, Op::DestroyImage);
    }
    send_cmd(ObjectCmd{{}, 3}, Op::DestroyShader);
    end_strip_test();

    const u8* out = g_arenas[readback].map + base;
    for (u32 y = 0; y < t.h; ++y)
        for (u32 x = 0; x < t.w; ++x) {
            Pixel p = x && x <= image.width && y && y <= image.height ? texels[y - 1][x - 1] : Pixel{};
            const Pixel q = x == 1 && y == 1 ? mip1 : Pixel{};
            const Pixel dynamic = x == 1 ? texels[0][0] : x == 2 ? mip1 : Pixel{};
            const Pixel want[] = {p, {p[3], 0, 0, 0}, {q[0], q[3], dynamic[0], dynamic[3]}};
            for (u32 i = 0; i < std::size(want); ++i) {
                const u8* got = out + i * t.slice_pitch + y * t.row_pitch + x * 4;
                if (memcmp(got, want[i].data(), 4)) {
                    log("Texture2D.Load o%u (%d,%d): got %u %u %u %u, expected %u %u %u %u", i, int(x) - 1, int(y) - 1,
                        got[0], got[1], got[2], got[3], want[i][0], want[i][1], want[i][2], want[i][3]);
                    die("Texture2D.Load mismatch", i);
                }
            }
        }
    printf("Vulkan Texture2D.Load regression passed (%s)\n", g_old ? "render pass" : "dynamic rendering");
}

void test_draw_uav_barriers(u32 upload, u32 readback, const auto& expect) {
    const char* mode = g_old ? "render pass" : "dynamic rendering";
    if (!g_can.fragmentStoresAndAtomics) {
        printf("Skipping Vulkan draw UAV barriers (%s): fragment stores unsupported\n", mode);
        return;
    }
    begin_strip_test(upload);
    ImageCmd image{};
    image.id = 2, image.format = 42, image.bind = 0x80, image.dimension = 2;  // DXGI_FORMAT_R32_UINT, UAV
    image.width = image.height = kStripSide;
    image.depth = image.mips = image.layers = image.samples = 1;
    send_cmd(image, Op::CreateImage);
    ViewCmd uav{};
    uav.id = uav.resource = image.id, uav.kind = ViewKind::Uav, uav.format = image.format;
    uav.dimension = dxbc::Tex2D, uav.count = uav.mips = 1;
    send_cmd(uav, Op::CreateView);
    if (const View* v = g_views.get(uav.id); !v || !v->view) die("cannot create test UAV", uav.id);
    ClearCmd clear{};
    clear.view = uav.id, clear.flags = 1, clear.u[0] = 17;
    send_cmd(clear, Op::ClearUav);

    // ps_5_0: RWTexture2D<uint> data : register(u1);
    // float4 ps(float4 p : SV_Position) : SV_Target { data[uint2(p.xy)] += 1; return 1; }
    // Each draw has exactly one writer per texel. The second must see the first store.
    create_shader(3, {0x50u, 48u, 0x100086Au, 0x400189Cu, 0x11E000u, 1u, 0x4444u,
                      0x4002064u, 0x101032u, 0u, 1u, 0x3000065u, 0x1020F2u, 0u, 0x2000068u, 2u,
                      0x500001Cu, 0x100032u, 0u, 0x101E46u, 0u,
                      0x70000A3u, 0x100012u, 1u, 0x100E46u, 0u, 0x11EE46u, 1u,
                      0x700001Eu, 0x100012u, 1u, 0x10000Au, 1u, 0x4001u, 1u,
                      0x70000A4u, 0x11E0F2u, 1u, 0x100E46u, 0u, 0x100006u, 1u,
                      0x5000036u, 0x1020F2u, 0u, 0x4001u, 0x3F800000u, 0x100003Eu});
    send_cmd(ObjectCmd{{}, 3, 0}, Op::Shader);
    TargetsCmd targets{};
    targets.target[0] = 1, targets.uav_start = targets.uav_count = 1, targets.uav[0] = uav.id;
    send_cmd(targets, Op::Targets);
    strip_viewport(kStripSide);

    // Rebinding the targets would force a pass break even without per-draw synchronization.
    send_cmd(DrawCmd{{}, 4, 1}, Op::Draw);
    expect("[D]");
    trace_barriers = BarrierTrace::Fragment;
    send_cmd(DrawCmd{{}, 4, 1}, Op::Draw);
    expect("F[D]");
    TransferCmd t{};
    t.image = image.id, t.at = {readback, g_old ? 147456u : 131072u};
    t.w = t.h = kStripSide, t.d = 1;
    t.row_pitch = t.w * sizeof(u32), t.slice_pitch = t.row_pitch * t.h;
    send_cmd(t, Op::ImageReadback);
    expect("FR");
    trace_barriers = BarrierTrace::Off;

    // The same bound UAV is unused by the plain pixel shader. Keep both draws in one pass.
    send_cmd(ObjectCmd{{}, 1, 0}, Op::Shader);
    send_cmd(DrawCmd{{}, 4, 1}, Op::Draw);
    send_cmd(DrawCmd{{}, 4, 1}, Op::Draw);
    expect("[DD");
    send_cmd(TargetsCmd{}, Op::Targets);
    expect("]");
    send_cmd(ObjectCmd{{}, uav.id}, Op::DestroyView);
    send_cmd(ObjectCmd{{}, image.id}, Op::DestroyImage);
    send_cmd(ObjectCmd{{}, 3}, Op::DestroyShader);
    end_strip_test();

    const u8* out = g_arenas[readback].map + t.at.offset;
    for (u32 y = 0; y < t.h; ++y)
        for (u32 x = 0; x < t.w; ++x) {
            u32 got;
            memcpy(&got, out + y * t.row_pitch + x * sizeof got, sizeof got);
            if (got != clear.u[0] + 2) {
                log("%s UAV (%u,%u): got %u, expected %u", mode, x, y, got, clear.u[0] + 2);
                die("draw UAV readback mismatch", image.id);
            }
        }
    printf("Vulkan draw UAV barrier regression passed (%s)\n", mode);
}

void test_upload_barriers(u32 upload, u32 readback, const auto& expect) {
    constexpr Pixel data[] = {{255, 0, 0, 255}, {0, 255, 0, 255}, {0, 0, 255, 255}};
    constexpr Pixel want[] = {data[2], data[1], {255, 255, 0, 255}};
    for (u32 id = 1; id <= 3; ++id) create_target(id, 1, 1);
    send_cmd(color(3, want[2]), Op::ClearTarget);

    TransferCmd t{};
    t.w = t.h = t.d = 1;
    t.row_pitch = t.slice_pitch = sizeof(Pixel);
    t.at = {upload, 0};
    memcpy(g_arenas[upload].map, data, sizeof data);
    trace_barriers = BarrierTrace::Fragment;
    for (u32 id : {1u, 2u, 1u}) {
        t.image = id;
        send_cmd(t, Op::ImageUpload);
        t.at.offset += t.slice_pitch;
    }
    trace_barriers = BarrierTrace::Off;
    expect("UUFU");  // Initialization already synchronized. Order the rewrite of image 1.

    t.at = {readback, 0};
    memset(g_arenas[readback].map, 0xA5, sizeof want);
    for (u32 id = 1; id <= 3; ++id) {
        t.image = id;
        send_cmd(t, Op::ImageReadback);
        t.at.offset += t.slice_pitch;
        send_cmd(ObjectCmd{{}, id}, Op::DestroyView);
        send_cmd(ObjectCmd{{}, id}, Op::DestroyImage);
    }
    expect("[]RRR");  // Image 3's clear stayed pending until readback.
    submit_and_wait();
    if (memcmp(g_arenas[readback].map, want, sizeof want)) die("image upload pixel mismatch");
}

void test_buffer_copies(u32 upload, u32 readback, const auto& expect) {
    begin_strip_test(upload);
    constexpr u32 src = 2, dst = 3, alias = 4, base = 4096;
    constexpr u32 data[] = {1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12};
    constexpr u32 want[] = {
        3, 4, 5, 6,                 // First snapshot
        1, 2, 1, 2, 3, 4, 11, 12,  // Original writes after both partial overwrites
        2, 3, 4, 5,                 // Independent write through the moved alias
        1, 2, 3, 4,                 // Second snapshot
        5, 6, 7, 8,                 // New batch after the topology change
    };
    u8* out = g_arenas[readback].map + base;
    memcpy(g_arenas[upload].map + base, data, sizeof data);
    memset(out, 0xA5, sizeof want);
    send_cmd(BufferCmd{{}, src, sizeof data, {upload, base}}, Op::CreateBuffer);
    send_cmd(BufferCmd{{}, dst, sizeof want, {readback, base}}, Op::CreateBuffer);
    auto put = [&](u32 to, u32 offset, u32 from) {
        send_cmd(CopyBufferCmd{{}, to, 0, offset, 0, 16, 0, {upload, base + from}}, Op::CopyBuffer);
    };

    TargetsCmd targets{};
    targets.target[0] = 1;
    send_cmd(targets, Op::Targets);
    draw_strip(kStripSide);
    expect("[D");
    trace_barriers = BarrierTrace::Fragment;
    send_cmd(CopyBufferCmd{{}, dst, src, 16, 0, 16}, Op::CopyBuffer);
    expect("]FT");  // The first copy must still leave the pass and synchronize.
    send_cmd(CopyBufferCmd{{}, dst, src, 32, 16, 16}, Op::CopyBuffer);
    expect("T");

    // These commands preserve the batch. The moved alias starts 16 bytes into dst.
    send_cmd(Command{}, Op::Pad);
    send_cmd(ObjectCmd{{}, src}, Op::DestroyBuffer);
    send_cmd(BufferCmd{{}, alias, sizeof want - 16, {readback, base}}, Op::CreateBuffer);
    send_cmd(BufferCmd{{}, alias, sizeof want - 16, {readback, base + 16}}, Op::MoveBuffer);
    put(alias, 32, 4);  // Shared upload reads, adjacent writes [32,48) and [48,64).
    expect("T");

    // Offsets below are relative to dst. Both snapshots must survive the overwrites.
    send_cmd(CopyBufferCmd{{}, dst, alias, 0, 8, 16}, Op::CopyBuffer);
    expect("FT");  // RAW: [24,40) spans two earlier writes, neither the last copy.
    send_cmd(CopyBufferCmd{{}, dst, dst, 64, 16, 16}, Op::CopyBuffer);
    expect("T");   // [16,32) shares reads and just touches the write at [0,16).
    put(dst, 32, 32);
    expect("FT");  // WAR: [32,48) overlaps only the first snapshot's read.
    put(alias, 8, 0);
    expect("FT");  // WAW: [24,40) replaces half of [32,48).

    send_cmd(ObjectCmd{{}, 4}, Op::Topology);  // End the batch without issuing GPU work.
    put(dst, 80, 16);
    expect("FT");
    trace_barriers = BarrierTrace::Off;
    for (u32 id : {alias, dst}) send_cmd(ObjectCmd{{}, id}, Op::DestroyBuffer);
    end_strip_test();
    expect("");
    for (u32 i = 0; i < std::size(want); ++i) {
        u32 got;
        memcpy(&got, out + i * sizeof got, sizeof got);
        if (got != want[i]) {
            log("Buffer copy word %u: got %u, expected %u", i, got, want[i]);
            die("buffer copy mismatch", i);
        }
    }
    printf("Vulkan buffer copy regression passed (%s)\n", g_old ? "render pass" : "dynamic rendering");
}

void test_occlusion_queries(u32 upload, u32 readback, const auto& expect) {
    const char* mode = g_old ? "render pass" : "dynamic rendering";
    if (!g_can.occlusionQueryPrecise) {
        printf("Skipping precise Vulkan occlusion queries (%s): unsupported\n", mode);
        return;
    }
    log("Testing Vulkan occlusion queries (%s)", mode);
    constexpr u32 side = kStripSide;
    begin_strip_test(upload);
    TargetsCmd targets{};
    targets.target[0] = 1;
    send_cmd(targets, Op::Targets);

    auto result = [readback](u32 id) { return Place{readback, id * 256}; };
    auto begin_query = [&](u32 id, const char* expected = "") {
        send_cmd(QueryCmd{{}, id, u32(QueryType::Occlusion), {}}, Op::BeginQuery);
        expect(expected);
    };
    auto end_query = [&](u32 id) {
        const Place at = result(id);
        // Even a zero result must be written by the completion thread.
        memset(g_arenas[at.arena].map + at.offset, 0xA5, sizeof(QueryResult));
        send_cmd(QueryCmd{{}, id, u32(QueryType::Occlusion), at}, Op::EndQuery);
    };

    // Only a draw starts counting. Ending one query and beginning the next
    // must leave the original pass open.
    begin_query(1);
    draw_strip(side);
    expect("[BD");
    end_query(1);
    expect("E");
    begin_query(2);
    draw_strip(4);
    expect("BD");
    end_query(2);
    expect("E");

    // Changing targets ends the Vulkan query before the pass. The D3D query
    // resumes in a new slot on the next draw, without another BeginQuery.
    begin_query(3);
    draw_strip(2);
    expect("BD");
    send_cmd(TargetsCmd{}, Op::Targets);
    expect("E]");
    send_cmd(targets, Op::Targets);
    expect("");
    draw_strip(3);
    expect("[BD");
    end_query(3);
    expect("E");

    begin_query(4);
    end_query(4);
    expect("");

    // Starting a query while detached closes the old pass. Counting starts
    // with the first draw, even when there are no attachments.
    send_cmd(TargetsCmd{}, Op::Targets);
    expect("");
    begin_query(5, "]");
    draw_strip(6);
    expect("[BD");
    end_query(5);
    expect("E");
    end_strip_test();
    expect("]");
    constexpr u32 samples[] = {side * side, 4 * side, (2 + 3) * side, 0, 6 * side};
    for (u32 id = 1; id <= std::size(samples); ++id) {
        const Place at = result(id);
        const auto* out = reinterpret_cast<const QueryResult*>(g_arenas[at.arena].map + at.offset);
        const u64 got = out->value[0];
        if (got != samples[id - 1]) {
            log("%s query %u: got %llu samples, expected %u", mode, id, static_cast<unsigned long long>(got), samples[id - 1]);
            die("occlusion readback mismatch", id);
        }
    }
    printf("Vulkan occlusion query regression passed (%s)\n", mode);
}

void test_uniform_windows(u32 upload, u32 readback) {
    begin_strip_test(upload);
    // Read cb0[1] from a declaration of three rows. The resource and the
    // window can independently end before that row, or just after it.
    constexpr u32 code[] = {0x50, 17, 0x100086A, 0x4000059, 0x208E46, 0, 3, 0x3000065, 0x1020F2, 0,
                            0x6000036, 0x1020F2, 0, 0x208E46, 0, 1, 0x100003E};
    struct Program : ShaderCmd { u32 words_in[18]; } shader{};
    shader.id = 3, shader.words = std::size(code);
    memcpy(shader.words_in, code, sizeof code);
    send_cmd(shader, Op::CreateShader);
    send_cmd(ObjectCmd{{}, shader.id, 0}, Op::Shader);
    TargetsCmd targets{};
    targets.target[0] = 1;
    send_cmd(targets, Op::Targets);
    constexpr float rows[][4] = {{1, 1, 1, 1}, {1, 0, 0, 1}, {0, 1, 0, 1}, {0, 0, 1, 1}};
    memcpy(g_arenas[upload].map + 2048, rows, sizeof rows);
    send_cmd(BufferCmd{{}, 2, sizeof rows, {upload, 1024}, 4, 0}, Op::CreateBuffer);
    send_cmd(BufferCmd{{}, 3, 16, {upload, 1024}, 4, 0}, Op::CreateBuffer);
    send_cmd(CopyBufferCmd{{}, 2, 0, 0, 0, sizeof rows, 0, {upload, 2048}}, Op::CopyBuffer);
    auto column = [](u32 x, u32 parts, u32 id, u32 first, u32 bytes) {
        struct Window : BindCmd { u32 id, first, bytes, pad; } k{};
        k.count = 1, k.parts = parts, k.id = id, k.first = first, k.bytes = bytes;
        send_cmd(k, Op::Constants);
        draw_strip(1, x);
    };
    column(0, 0, 2, 0, 0);
    column(1, 2, 2, 0, 16);
    std::string copies;
    command_trace = &copies;
    column(2, 2, 2, 0, 32);
    for (u32 i = 0; i < 32; ++i) draw_strip(1, 2);
    if (std::count(copies.begin(), copies.end(), 'T') != 1) die("repeated uniform copies");
    copies.clear();
    send_cmd(CopyBufferCmd{{}, 2, 0, 16, 0, 16, 0, {upload, 2080}}, Op::CopyBuffer);
    column(7, 2, 2, 0, 32);
    command_trace = nullptr;
    if (std::count(copies.begin(), copies.end(), 'T') != 2) die("missing uniform refresh");
    column(3, 1, 2, 16, 0);
    column(4, 0, 3, 0, 0);
    column(5, 2, 2, 32, ~0u);
    column(6, 2, 2, ~0u, 32);
    TransferCmd t{};
    t.image = 1, t.at = {readback, 32768};
    t.w = t.h = kStripSide, t.d = 1;
    t.row_pitch = t.w * 4, t.slice_pitch = t.row_pitch * t.h;
    send_cmd(t, Op::ImageReadback);
    for (u32 id : {2u, 3u}) send_cmd(ObjectCmd{{}, id}, Op::DestroyBuffer);
    send_cmd(ObjectCmd{{}, shader.id}, Op::DestroyShader);
    end_strip_test();
    constexpr Pixel red{255, 0, 0, 255}, green{0, 255, 0, 255}, blue{0, 0, 255, 255};
    constexpr Pixel want[] = {red, {}, red, green, {}, blue, {}, green};
    for (u32 y = 0; y < t.h; ++y)
        for (u32 x = 0; x < t.w; ++x) {
            const u8* pixel = g_arenas[readback].map + t.at.offset + y * t.row_pitch + x * 4;
            if (memcmp(pixel, want[x].data(), 4)) die("uniform window mismatch", x);
        }
    printf("Vulkan uniform window regression passed (%s)\n", g_old ? "render pass" : "dynamic rendering");
}

void test_draws(u32 upload, u32 readback) {
    // Dynamic rendering uses device entry points loaded by the server.
    static const auto begin_dynamic = vkCmdBeginRendering;
    static const auto end_dynamic = vkCmdEndRendering;
    if (!g_old) {
        vkCmdBeginRendering = [](VkCommandBuffer cmd, const VkRenderingInfo* info) {
            trace_command('[', begin_dynamic)(cmd, info);
        };
        vkCmdEndRendering = [](VkCommandBuffer cmd) { trace_command(']', end_dynamic)(cmd); };
    }
    std::string trace;
    command_trace = &trace;
    auto expect = [&](const char* expected, u32 line = __builtin_LINE()) {
        if (trace != expected) {
            log("%s commands at line %u: got '%s', expected '%s'", g_old ? "render pass" : "dynamic rendering", line, trace.c_str(), expected);
            die("Vulkan command order mismatch");
        }
        trace.clear();
    };
    test_attachment_clears(upload, readback, expect);
    test_target_changes(upload, readback, expect);
    test_render_barriers(upload, {readback, g_old ? 98304u : 65536u}, g_arenas[readback].map, expect);
    test_draw_uav_barriers(upload, readback, expect);
    test_upload_barriers(upload, readback, expect);
    test_buffer_copies(upload, readback, expect);
    test_occlusion_queries(upload, readback, expect);
    command_trace = nullptr;
    test_framebuffer_cache(upload);
    test_lazy_texture_upload(upload, readback);
    test_depth_transitions(upload, readback, trace, expect);
    test_texture_load(upload, readback);
    test_uniform_windows(upload, readback);
    vkCmdBeginRendering = begin_dynamic;
    vkCmdEndRendering = end_dynamic;
}

}  // namespace

// Keep the allocation thread's end open but leave its request queued until the watcher exits.
static bool test_watch_disconnect() {
    int sockets[2], ready[2];
    if (socketpair(AF_UNIX, SOCK_SEQPACKET | SOCK_CLOEXEC, 0, sockets)) return false;
    if (pipe2(ready, O_CLOEXEC)) {
        close(sockets[0]);
        close(sockets[1]);
        return false;
    }
    const pid_t child = fork();
    if (child == 0) {
        close(sockets[0]);
        close(ready[0]);
        alarm(2);
        if (TEMP_FAILURE_RETRY(write(ready[1], "!", 1)) != 1) _exit(2);
        watch_disconnect(sockets[1]);
        _exit(2);
    }
    close(ready[1]);
    bool ok = false;
    if (child > 0) {
        const ArenaRequest request{Upload, 0, 65536};
        char marker;
        // Start the short check for premature exit (pipe hangup) only once the child is ready.
        pollfd alive{ready[0], POLLIN, 0};
        const bool pending = TEMP_FAILURE_RETRY(read(ready[0], &marker, 1)) == 1 &&
                             TEMP_FAILURE_RETRY(send(sockets[0], &request, sizeof request, MSG_NOSIGNAL)) == sizeof request &&
                             TEMP_FAILURE_RETRY(poll(&alive, 1, 20)) == 0;
        const bool disconnected = shutdown(sockets[0], SHUT_RDWR) == 0;
        int status = 0;
        const pid_t pid = TEMP_FAILURE_RETRY(waitpid(child, &status, 0));
        ArenaRequest got{};
        ok = pending && disconnected && pid == child && WIFEXITED(status) && WEXITSTATUS(status) == 0 &&
             TEMP_FAILURE_RETRY(recv(sockets[1], &got, sizeof got, MSG_DONTWAIT)) == sizeof got &&
             !memcmp(&got, &request, sizeof got);
    }
    close(ready[0]);
    close(sockets[0]);
    close(sockets[1]);
    return ok;
}

// Run before initializing Vulkan on the parent. A timeout terminates the GPU
// process, so observe its shared header as a client waiting on completed would.
static bool test_fence_timeout() {
    void* page = mmap(nullptr, kHeader, PROT_READ | PROT_WRITE, MAP_SHARED | MAP_ANONYMOUS, -1, 0);
    if (page == MAP_FAILED) return false;
    auto* header = new (page) Header{};
    header->waiting = 1;
    const pid_t child = fork();
    if (child == 0) {
        alarm(10);
        g_header = header;
        g_probe = true;
        init_device();
        VkFenceCreateInfo info{VK_STRUCTURE_TYPE_FENCE_CREATE_INFO};
        VkFence fence{};
        VK(vkCreateFence(g_dev, &info, nullptr, &fence));
        g_probe = false;
        wait_for_submission(fence, 50'000'000ull);
        _exit(2);
    }
    bool ok = false;
    if (child > 0) {
        const timespec limit{12, 0};
        long woke = syscall(SYS_futex, &header->completed, FUTEX_WAIT, 0, &limit, nullptr, 0);
        const bool notified = woke == 0 || (woke == -1 && errno == EAGAIN);
        int status = 0;
        pid_t pid;
        do { pid = waitpid(child, &status, 0); } while (pid < 0 && errno == EINTR);
        ok = notified && pid == child && WIFEXITED(status) && WEXITSTATUS(status) == 1 &&
             header->lost && header->ready && header->completed == 1;
    }
    munmap(page, kHeader);
    return ok;
}

int main() {
    if (!test_watch_disconnect()) return fputs("socket disconnect regression failed\n", stderr), 1;
    puts("Socket disconnect with queued request passed");
    if (!test_fence_timeout()) return fputs("fence timeout regression failed\n", stderr), 1;
    puts("Fence timeout and device loss wakeup passed");
    static Header header;
    g_header = &header;
    g_probe = true;
    if (setenv("POCKETNT_GPU_LACKS", "bc,rgtc,rgb32,d24", 1)) die("cannot force format fallbacks", errno);
    init_device();
    if (format_of(kBC1).decode != 1 || format_of(kBC3).decode != 3 || format_of(kBC5).decode != 5) die("CPU decoding not active");
    test_image_memory();
    test_retire_idle();
    begin();
    const u32 upload = arena(Upload, 3 << 20), readback = arena(Readback, 6 << 20);
    test_upload(kBC5, 36, 20, upload, readback, true);
    test_upload(kBC1, 513, 511, upload, readback, true);
    test_upload(kBC3, 513, 511, upload, readback, true);
    test_upload(kBC1, 1028, 1024, upload, readback, false);  // mip 0 alone decodes to over 4 MiB
    test_upload(kBC5, 2044, 1024, upload, readback, false);  // mip 0 fits, mip 1 crosses the 4 MiB boundary
    puts("BC1/BC3/BC5 Vulkan upload regression passed");
    test_padded_rgb32(upload, readback);
    test_depth_upload(upload, readback);
    test_draws(upload, readback);
    if (!g_old) {
        g_old = true;
        test_draws(upload, readback);
        g_old = false;
    }
    fflush(stdout);
    _exit(0);  // like --probe, leave the detached completion thread to process exit
}
