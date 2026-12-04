// ub_port.h - lets the device code build on the RP2350 and in the emulator (host)
//
// The firmware build defines UB_DEVICE=1. The emulator builds rom.c, devices.c and copro.c
// as they are, with its own bus and HAL (emulator/src/core/ultraboost.cpp).
#pragma once

#if defined(UB_DEVICE) && UB_DEVICE
#include "pico.h"
#define UB_FAST(name)  __not_in_flash_func(name)   // run from SRAM (bus core)
#define UB_ALIGNED(n)  __attribute__((aligned(n)))
#else
#define UB_FAST(name)  name
#define UB_ALIGNED(n)
#endif

#ifdef __cplusplus
#define UB_EXTERN_C_BEGIN extern "C" {
#define UB_EXTERN_C_END   }
#else
#define UB_EXTERN_C_BEGIN
#define UB_EXTERN_C_END
#endif
