#pragma once

#if defined(PASSPORT_LOCALE_ZH_TW) && PASSPORT_LOCALE_ZH_TW
#define MUSE_TR(sc, tc) tc
#else
#define MUSE_TR(sc, tc) sc
#endif
