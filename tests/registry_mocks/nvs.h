#pragma once
#include <cstdint>
using nvs_handle_t = int;
constexpr int NVS_READONLY = 0, NVS_READWRITE = 1;
inline uint32_t saved_mask=0, staged_mask=0;
inline bool fail_commit=false;
inline int nvs_open(const char *, int, nvs_handle_t *out){*out=1;return 0;}
inline int nvs_get_u32(int,const char *,uint32_t *out){*out=saved_mask;return 0;}
inline int nvs_set_u32(int,const char *,uint32_t value){staged_mask=value;return 0;}
inline int nvs_commit(int){if(fail_commit)return -1;saved_mask=staged_mask;return 0;}
inline void nvs_close(int){}
