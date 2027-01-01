// ub_port.h - lets the device code build on the RP2350 and in the emulator (host)
//
// The firmware build defines UB_DEVICE=1. The emulator builds rom.c, devices.c and copro.c
// as they are, with its own bus and HAL (emulator/src/core/ultraboost.cpp).
#pragma once

#if defined(UB_DEVICE) && UB_DEVICE
#include "pico.h"
#define UB_FAST(name)  __not_in_flash_func(name)   // run from SRAM (bus core)
#define UB_ALIGNED(n)  __attribute__((aligned(n)))
// Code and data of the SymbOS engine (engine.h): kept in flash, copied when it is wanted into the end of the picture's
// memory. Only that engine may use them
#define UB_ENGINE_SYM  __attribute__((noinline, section(".engine_sym.text")))
#define UB_ENGINE_SYM_DATA __attribute__((section(".engine_sym.data")))
// The row drawers that stay in flash (the normal engine's): one block (ld/default_text_excludes.incl), in this order, so
// that they share the 16K XIP cache with each other: scattered, a row took 5% longer or not as each build fell
#define UB_ROWS(order) __attribute__((noinline, section(".text_rows." #order)))
#define UB_LOW(name) __attribute__((section(".ub_low." name)))   // (the 2.8K under the picture's memory: not cleared at the start)
// The 3D part (engine.h, place_3d): code and data of the 3D commands, in a place of their own in SRAM that can be lent.
// Only commands copro.c's is_quick does not call light, and what calls place_3d() first, may use them
#define UB_3D(name) __attribute__((section(".ub_3d.text." #name))) name
#define UB_3D_DATA  __attribute__((section(".ub_3d.data")))    // (starts as 0, whatever it says)
// and the OPL4's (place_opl4): its chip's code and data
#define UB_OPL4(name) __attribute__((section(".ub_opl4.text." #name))) name
#define UB_OPL4_DATA  __attribute__((section(".ub_opl4.data")))
#else
#define UB_FAST(name)  name
#define UB_ALIGNED(n)
#define UB_ENGINE_SYM
#define UB_ENGINE_SYM_DATA
#define UB_ROWS(order)
#define UB_LOW(name)
#define UB_3D(name) name
#define UB_OPL4(name) name
#if defined(_WIN32) && defined(__GNUC__)
#define UB_3D_DATA    __attribute__((section(".ub3d$m")))      // (pages of their own: engine.c makes them no one's while they are lent)
#define UB_OPL4_DATA  __attribute__((section(".ubopl$m")))
#else
#define UB_3D_DATA
#define UB_OPL4_DATA
#endif
#endif

#ifdef __cplusplus
#define UB_EXTERN_C_BEGIN extern "C" {
#define UB_EXTERN_C_END   }
#else
#define UB_EXTERN_C_BEGIN
#define UB_EXTERN_C_END
#endif
