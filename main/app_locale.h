#pragma once

// Compile-time firmware UI locale selected via CMake option PASSPORT_LOCALE
// ("zh-CN" default, or "zh-TW" for Taiwan Traditional Chinese).
#ifndef PASSPORT_LOCALE_ZH_TW
#define PASSPORT_LOCALE_ZH_TW 0
#endif

#if PASSPORT_LOCALE_ZH_TW
#define PASSPORT_LOCALE_CODE "zh-TW"
#define PASSPORT_TR(sc, tc) tc
#else
#define PASSPORT_LOCALE_CODE "zh-CN"
#define PASSPORT_TR(sc, tc) sc
#endif
