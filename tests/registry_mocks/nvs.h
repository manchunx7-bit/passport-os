#pragma once
#include <cstdint>
#include <cstdio>
#include <cstring>
using nvs_handle_t = int;
constexpr int NVS_READONLY = 0, NVS_READWRITE = 1;
inline uint32_t saved_mask=0, staged_mask=0;
inline uint16_t saved_ver=0, staged_ver=0;
inline char saved_hidden[192]="", staged_hidden[192]="";
inline bool fail_commit=false;
inline int nvs_open(const char *, int, nvs_handle_t *out){*out=1;return 0;}
inline int nvs_get_u32(int,const char *,uint32_t *out){*out=saved_mask;return 0;}
inline int nvs_set_u32(int,const char *,uint32_t value){staged_mask=value;return 0;}
inline int nvs_get_u16(int,const char *,uint16_t *out){*out=saved_ver;return 0;}
inline int nvs_set_u16(int,const char *,uint16_t value){staged_ver=value;return 0;}
inline int nvs_get_str(int,const char *,char *out,size_t *len){
    const size_t need=std::strlen(saved_hidden)+1;
    if(*len<need){*len=need;return -1;}
    std::memcpy(out,saved_hidden,need);*len=need;return 0;
}
inline int nvs_set_str(int,const char *,const char *value){
    std::snprintf(staged_hidden,sizeof(staged_hidden),"%s",value);return 0;
}
inline int nvs_commit(int){
    if(fail_commit)return -1;
    saved_mask=staged_mask;saved_ver=staged_ver;
    std::memcpy(saved_hidden,staged_hidden,sizeof(saved_hidden));
    return 0;
}
inline void nvs_close(int){}
