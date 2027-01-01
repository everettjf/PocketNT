#pragma once

// AArch64 HarmonyOS ucontext offsets for the native syscall entry.
// trap.cpp checks the layout against the SDK and Win32kCall.
#define PN_CALL_FRAME_SIZE 4608
#define PN_CALL_REGS 184
#define PN_CALL_SP 432
#define PN_CALL_PC 440
#define PN_CALL_PSTATE 448
#define PN_CALL_FPSIMD 464
#define PN_CALL_FPSR 8
#define PN_CALL_VREGS 16

// The per-thread direct-dispatch table is shared by registration and the
// assembly entry. TEB allocations start on a 64 KiB boundary.
#define PN_LEAF_TEB_SHIFT 16
#define PN_LEAF_SLOT_BITS 10
#define PN_LEAF_SLOT_MASK ((1 << PN_LEAF_SLOT_BITS) - 1)
#define PN_LEAF_SLOT_PROBES 8
