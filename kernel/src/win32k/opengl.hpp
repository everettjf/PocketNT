#pragma once

#include "../../../driver/wgl/protocol.hpp"
#include "../nt.hpp"

namespace pn::win32k {
NTSTATUS opengl_escape(u64 packet, u32 size);
}
