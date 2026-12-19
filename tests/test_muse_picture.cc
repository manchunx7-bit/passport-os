#include "picture_limits.h"
#include "../main/apps/muse/picture_fit.h"
#include <cassert>
#include <cstdio>
#include <vector>

using namespace muse_picture;
int main(int argc, char **argv) {
    using muse_view::Fit;
    assert(Fit(102,128).w==240 && Fit(102,128).h==301);
    assert(Fit(192,108).h==135 && Fit(80,160).w==160);
    for(int x=1;x<=240;++x) for(int y=1;y<=320;++y) {
        Fit f(x,y);
        assert(f.w<=240 && f.h<=320 && (f.w==240 || f.h==320));
        assert(f.w>=x && f.h>=y);
        assert(Fit::position(f.h-1,y,f.h)==(y-1)*256);
    }
    assert(Fit::mix(0,65535,128)==0x8410);
    Address a{};
    assert(a.parse("https://pictures.example/a.jpg?key=1&b=2") && a.tls);
    assert(!strcmp(a.host, "pictures.example") && !strcmp(a.path, "/a.jpg?key=1&b=2"));
    assert(a.parse("http://pictures.example/a.jpg") && !a.tls);
    for (auto bad : {"file:///etc", "http://test", "https://user@x.org/img",
                     "https://x.org:22/img", "http://x.org/\r\nHost: test", "https://x.org/a#b"})
        assert(!a.parse(bad));
    for (auto ip : {0u,0x0a000001u,0x7f000001u,0xa9fea9feu,0xc0a80001u,0xac1fffffu,
                    0x64400000u,0xe1000001u,0xffffffffu}) assert(!public_ip(ip));
    assert(public_ip(0x08080808));
    unsigned w=0, h=0;
    std::vector<uint8_t> v = {
        255,216,255,224,0,16,'J','F','I','F',0,1,1,0,0,1,0,1,0,0,
        255,192,0,11,8,1,64,0,240,1,1,17,0,255,218,0,8,1,1,0,0,63,0,0,255,217
    };
    assert(dimensions(v.data(), v.size(), w, h) && w==240 && h==320);
    auto bare = v;
    bare.erase(bare.begin()+2,bare.begin()+20);
    size_t n = bare.size();
    assert(!normalize(bare.data(),n,n));
    bare.resize(v.size());
    assert(normalize(bare.data(),n,bare.size()) && bare == v);
    assert(normalize(bare.data(),n,bare.size()) && n == v.size());
    for (size_t i=0; i<v.size(); i++) assert(!dimensions(v.data(),i,w,h));
    for (auto [offset,value] : std::vector<std::pair<int,int>>{
        {0,0},{10,1},{21,194},{23,255},{24,12},{26,65},{28,241},{29,2},{35,255}}) {
        auto copy=v;
        copy[offset]=value;
        assert(!dimensions(copy.data(),copy.size(),w,h));
    }
    v.insert(v.end()-2, max_bytes-v.size(),0);
    assert(dimensions(v.data(), v.size(), w, h));
    v.insert(v.end()-2,0);
    assert(!dimensions(v.data(), v.size(), w, h));
    for (int i=1; i<argc; ++i) {
        FILE *f = fopen(argv[i],"rb");
        assert(f);
        size_t n=fread(v.data(),1,v.size(),f);
        fclose(f);
        assert(dimensions(v.data(),n,w,h));
        printf("JPEG %ux%u, %zu bytes\n",w,h,n);
    }
    puts("Muse picture limits passed");
}
