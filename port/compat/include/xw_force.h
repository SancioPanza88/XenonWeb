// XenonWeb compat: included before every OrbisWeb source (-include). What the PS4's x86-64 compiler
// had that the Xbox 360's PowerPC one doesn't.
#pragma once

// a store fence before the display reads the frame: on PowerPC a full barrier
#define __builtin_ia32_sfence() __sync_synchronize()
#define XENONWEB 1
