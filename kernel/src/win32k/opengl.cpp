#ifdef __OHOS__
#include "opengl.hpp"

#include <linux/memfd.h>
#include <sys/mman.h>
#include <sys/socket.h>
#include <sys/syscall.h>
#include <sys/time.h>
#include <unistd.h>

#include <cerrno>
#include <cstddef>
#include <cstring>
#include <mutex>

#include "../log.hpp"
#include "../spawn.hpp"
#include "../vm.hpp"
#include "draw.hpp"
#include "window.hpp"

namespace pn::win32k {
namespace {
std::mutex render_lock;
int renderer = -1;
void* transfer = MAP_FAILED;
int transfer_fd = -1;
u64 buffer_map_base = 0;
bool renderer_lost = false;

void disconnect()
{
    if (renderer >= 0) close(renderer);
    renderer = -1;
    if (transfer != MAP_FAILED) munmap(transfer, pntgl::kTransferMappingBytes);
    transfer = MAP_FAILED;
    if (transfer_fd >= 0) close(transfer_fd);
    transfer_fd = -1;
}

bool connect()
{
    const int mem = static_cast<int>(syscall(SYS_memfd_create, "pntgl", MFD_CLOEXEC));
    if (mem < 0) return false;
    int sockets[2]{-1, -1};
    bool ready = ftruncate(mem, pntgl::kBufferMapFileOffset + pntgl::kBufferMapBytes) == 0;
    if (ready)
        transfer = mmap(nullptr, pntgl::kTransferMappingBytes, PROT_READ | PROT_WRITE, MAP_SHARED, mem, 0);
    ready = ready && transfer != MAP_FAILED && socketpair(AF_UNIX, SOCK_SEQPACKET | SOCK_CLOEXEC, 0, sockets) == 0;
    if (ready) {
        const timeval timeout{12, 0};
        renderer = sockets[0];
        ready = setsockopt(renderer, SOL_SOCKET, SO_RCVTIMEO, &timeout, sizeof(timeout)) == 0 &&
                setsockopt(renderer, SOL_SOCKET, SO_SNDTIMEO, &timeout, sizeof(timeout)) == 0 &&
                spawn_zink({sockets[1], mem, log_fd()}) > 0;
        close(sockets[1]);
    }
    transfer_fd = mem;
    if (!ready) disconnect();
    return ready;
}

bool present_window(u64 hdc, u32 width, u32 height)
{
    UserGuard guard;
    auto dc = dc_get(hdc);
    const Window* target = dc ? window(dc->hwnd) : nullptr;
    if (!target || !dc->surface) return false;
    const Rect& client = target->client();
    if (client.empty()) return false;

    // The renderer filled the transfer mapping with bottom-up BGRA pixels.
    // Borrow it for this blit while render_lock keeps the next request out.
    Bitmap frame;
    frame.width = width;
    frame.height = height;
    frame.dib_bits = reinterpret_cast<u64>(transfer);
    frame.dib_stride = width * sizeof(u32);
    frame.bottom_up = true;
    put_frame(*dc, Rect{0, 0, client.width(), client.height()}, frame, Rect{0, 0, frame.width, frame.height}, false);

    static bool logged = false;
    if (!logged) {
        logged = true;
        PN_INFO("[opengl] Win32k presented a shared readback to a window (%u x %u)", width, height);
    }
    return true;
}

bool copy_pixel_rows(AddressSpace& vm, u64 output, u32 size)
{
    auto* pixels = static_cast<u8*>(transfer);
    pntgl::PixelRows rows{};
    std::memcpy(&rows, pixels + pntgl::kTransferBytes, sizeof(rows));
    if (!rows.row_bytes || rows.row_bytes > pntgl::kMaxSide * 16 ||
        !rows.rows || rows.rows > pntgl::kMaxSide || !rows.images || rows.images > pntgl::kMaxSide) return false;
    const u64 dense_image = u64{rows.row_bytes} * rows.rows;
    const u64 end = u64{rows.offset} + u64{rows.image_stride} * (rows.images - 1) +
                    u64{rows.row_stride} * (rows.rows - 1) + rows.row_bytes;
    if (dense_image * rows.images != size || end > pntgl::kTransferBytes ||
        !output || output > UINT64_MAX - end) return false;
    output += rows.offset;
    if ((rows.rows == 1 || rows.row_stride == rows.row_bytes) &&
        (rows.images == 1 || rows.image_stride == dense_image))
        return vm.copy_guest(output, pixels, size, true) == size;
    for (u32 image = 0; image < rows.images; ++image) {
        const u64 destination = output + u64{image} * rows.image_stride;
        for (u32 row = 0; row < rows.rows; ++row) {
            if (vm.copy_guest(destination + u64{row} * rows.row_stride, pixels,
                              rows.row_bytes, true) != rows.row_bytes) return false;
            pixels += rows.row_bytes;
        }
    }
    return true;
}
}

NTSTATUS opengl_escape(u64 packet, u32 size)
{
    auto& vm = AddressSpace::get();
    pntgl::Escape call{};
    const bool legacy = size == sizeof(pntgl::LegacyEscape);
    if ((!legacy && size != sizeof(call)) || !vm.writable(packet, size)) return st::INVALID_PARAMETER;
    if (legacy) {
        pntgl::LegacyEscape previous{};
        if (vm.copy_guest(packet, &previous, size, false) != size) return st::INVALID_PARAMETER;
        const auto& command = previous.request;
        call.magic = previous.magic;
        call.flags = previous.flags;
        call.request = {command.op, command.context, command.input_size, command.output_capacity};
        std::memcpy(call.request.args, command.args, sizeof(command.args));
        call.input = previous.input;
        call.output = previous.output;
    } else if (vm.copy_guest(packet, &call, size, false) != size) {
        return st::INVALID_PARAMETER;
    }
    if (call.magic != pntgl::kMagic || (call.flags & ~pntgl::kLowAddress) || call.request.input_size > pntgl::kTransferBytes ||
        call.request.output_capacity > pntgl::kTransferBytes) return st::INVALID_PARAMETER;
    auto request = call.request;
    const bool window_present = request.op == pntgl::Op::PresentWindow;
    const bool packed = request.op == pntgl::Op::GetTexImage || request.op == pntgl::Op::ReadPixelsPacked;
    const bool map_buffer = request.op == pntgl::Op::MapBufferRange || request.op == pntgl::Op::MapBuffer;
    const bool map_pointer = map_buffer || request.op == pntgl::Op::GetBufferPointerv;
    if (window_present) {
        const auto width = request.args[2], height = request.args[3];
        if (!width || !height || width > pntgl::kMaxSide || height > pntgl::kMaxSide ||
            request.input_size || request.output_capacity) return st::INVALID_PARAMETER;
        request = {pntgl::Op::Present, request.context, 0, width * height * 4};
    }
    if (packed) {
        if (request.input_size || request.output_capacity) return st::INVALID_PARAMETER;
        // Only a bound OpenGL pack buffer interprets this as an offset.
        request.args[6] = static_cast<u32>(call.output);
        request.args[7] = static_cast<u32>(call.output >> 32);
        request.output_capacity = pntgl::kTransferBytes;
    }
    if (map_pointer && (request.input_size || request.output_capacity != sizeof(u64))) return st::INVALID_PARAMETER;
    if (!window_present && !packed && request.output_capacity && !vm.writable(call.output, request.output_capacity))
        return st::ACCESS_VIOLATION;

    std::lock_guard guard(render_lock);
    if (renderer_lost || (renderer < 0 && (request.op != pntgl::Op::Create || !connect()))) return st::NOT_SUPPORTED;
    if (map_buffer && !buffer_map_base) {
        const u64 mask = (call.flags & pntgl::kLowAddress) ? UINT32_MAX : 0;
        const auto status = vm.map_view(buffer_map_base, pntgl::kBufferMapBytes, MEM_MAPPED, PAGE_READWRITE,
                                       transfer_fd, pntgl::kBufferMapFileOffset, true, nullptr, mask);
        if (!nt_success(status)) return status;
        close(transfer_fd);
        transfer_fd = -1;
    }
    if (request.input_size && vm.copy_guest(call.input, transfer, request.input_size, false) != request.input_size)
        return st::ACCESS_VIOLATION;

    ssize_t count;
    do count = send(renderer, &request, sizeof(request), MSG_NOSIGNAL);
    while (count < 0 && errno == EINTR);
    if (count == sizeof(request)) {
        do count = recv(renderer, &call.reply, sizeof(call.reply), MSG_TRUNC);
        while (count < 0 && errno == EINTR);
    } else {
        count = -1;
    }
    if (count != sizeof(call.reply) || call.reply.output_size > request.output_capacity) {
        renderer_lost = true;
        disconnect();
        return st::UNSUCCESSFUL;
    }
    if (window_present) {
        const auto& a = call.request.args;
        const u64 hdc = (u64(a[1]) << 32) | a[0];
        if (!call.reply.ok || call.reply.output_size != request.output_capacity ||
            !present_window(hdc, a[2], a[3])) return st::UNSUCCESSFUL;
        call.reply.output_size = 0;
    } else if (packed) {
        if (call.reply.output_size && !copy_pixel_rows(vm, call.output, call.reply.output_size))
            return st::ACCESS_VIOLATION;
    } else if (map_pointer && call.reply.output_size) {
        const u32 offset = call.reply.value;
        if (call.reply.output_size != sizeof(u64) || offset > pntgl::kBufferMapBytes || (offset && !buffer_map_base))
            return st::INVALID_PARAMETER;
        u64 pointer = offset ? buffer_map_base + offset - 1 : 0;
        if (vm.copy_guest(call.output, &pointer, sizeof(pointer), true) != sizeof(pointer)) return st::ACCESS_VIOLATION;
    } else if (call.reply.output_size &&
               vm.copy_guest(call.output, transfer, call.reply.output_size, true) != call.reply.output_size) {
        return st::ACCESS_VIOLATION;
    }
    const auto reply_offset = legacy ? offsetof(pntgl::LegacyEscape, reply) : offsetof(pntgl::Escape, reply);
    return vm.copy_guest(packet + reply_offset, &call.reply, sizeof(call.reply), true) == sizeof(call.reply)
        ? st::SUCCESS : st::ACCESS_VIOLATION;
}
}
#endif
