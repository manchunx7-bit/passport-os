#pragma once
#include "picture_fit.h"
#include "src/draw/lv_image_decoder_private.h"
#include "src/libs/tjpgd/tjpgd.h"
#include <cstring>
#include <new>

namespace muse_view {
// Keep one MCU stripe plus its preceding row for interpolation across stripes.
struct Reader {
    JDEC jd{};
    alignas(4) uint8_t work[4096];
    uint16_t rows[17][240], line[240];
    lv_draw_buf_t band{};
    const lv_image_dsc_t *source = nullptr;
    size_t cursor = 0;
    int first = 0, next = 0;
    static size_t read(JDEC *decoder, uint8_t *dst, size_t count) {
        auto &self = *static_cast<Reader *>(decoder->device);
        count = std::min(count, size_t(self.source->data_size) - self.cursor);
        if (dst) memcpy(dst, self.source->data + self.cursor, count);
        self.cursor += count;
        return count;
    }
    bool restart() {
        first = next = cursor = 0;
        return jd_prepare(&jd, read, work, sizeof work, this) == JDR_OK &&
               jd.width == source->header.w && jd.height == source->header.h &&
               jd.width <= 240 && jd.height <= 320 && jd.msx && jd.msy && jd.msy <= 2;
    }
    bool stripe() {
        first = next;
        next = std::min<int>(jd.height, first + jd.msy * 8);
        for (int x = 0; x < jd.width; x += jd.msx * 8) {
            if (jd.nrst && jd.rst++ == jd.nrst) {
                if (jd_restart(&jd, jd.rsc++) != JDR_OK) return false;
                jd.rst = 1;
            }
            if (jd_mcu_load(&jd) != JDR_OK || jd_mcu_output(&jd, nullptr, x, first) != JDR_OK)
                return false;
            auto *bgr = static_cast<uint8_t *>(jd.workbuf);
            int end = std::min<int>(jd.width, x + jd.msx * 8);
            for (int y = first; y < next; ++y) {
                auto *dst = rows[y % 17];
                for (int i = x; i < end; ++i, bgr += 3)
                    dst[i] = ((bgr[2] & 248) << 8) | ((bgr[1] & 252) << 3) | (bgr[0] >> 3);
            }
        }
        return true;
    }
    bool draw(int y, const Fit &fit) {
        int sy = Fit::position(y, source->header.h, fit.h);
        int a = sy >> 8, b = std::min(a+1, int(source->header.h)-1);
        if ((!next || a < first-1) && !restart()) return false;
        while (next <= b) if (!stripe()) { next = 0; return false; }
        for (int x = 0; x < fit.w; ++x) {
            int sx = Fit::position(x, jd.width, fit.w);
            int i = sx >> 8, j = std::min(i+1, int(jd.width)-1);
            auto sample = [&](int r) {
                return Fit::mix(rows[r%17][i], rows[r%17][j], sx & 255);
            };
            line[x] = Fit::mix(sample(a), sample(b), sy & 255);
        }
        return true;
    }
};

// Only this descriptor is intercepted. Other LVGL images retain their decoder.
inline Reader *reader;
inline lv_image_decoder_t *decoder;
inline lv_result_t info(lv_image_decoder_t *, lv_image_decoder_dsc_t *d, lv_image_header_t *h) {
    if (!reader || !reader->source || d->src != reader->source) return LV_RESULT_INVALID;
    Fit f(reader->source->header.w, reader->source->header.h);
    *h = reader->source->header;
    h->w = f.w;
    h->h = f.h;
    h->cf = LV_COLOR_FORMAT_RGB565;
    h->stride = 2*f.w;
    return LV_RESULT_OK;
}
inline lv_result_t area(lv_image_decoder_t *, lv_image_decoder_dsc_t *d,
                        const lv_area_t *clip, lv_area_t *out) {
    int y = out->y1 == LV_COORD_MIN ? std::max<int>(0,clip->y1) : out->y1+1;
    Fit f(reader->source->header.w, reader->source->header.h);
    if (y > clip->y2 || y >= f.h || !reader->draw(y,f)) return LV_RESULT_INVALID;
    *out = {0,y,f.w-1,y};
    reader->band.header = d->header;
    reader->band.header.h = 1;
    reader->band.header.stride = 2*f.w;
    reader->band.data_size = 2*f.w;
    reader->band.data = reinterpret_cast<uint8_t *>(reader->line);
    d->decoded = &reader->band;
    return LV_RESULT_OK;
}
inline void detach() {
    if (decoder) lv_image_decoder_delete(decoder);
    decoder = nullptr;
    delete reader;
    reader = nullptr;
}
inline bool attach(const lv_image_dsc_t *src) {
    if (src->header.w == 240 || src->header.h == 320) {
        detach();
        return true;
    }
    if (!reader) {
        reader = new (std::nothrow) Reader;
        if (!reader) return false;
        decoder = lv_image_decoder_create();
        if (!decoder) { detach(); return false; }
        lv_image_decoder_set_info_cb(decoder,info);
        lv_image_decoder_set_open_cb(decoder,[](lv_image_decoder_t *,lv_image_decoder_dsc_t *d) {
            return reader && d->src == reader->source ? LV_RESULT_OK : LV_RESULT_INVALID;
        });
        lv_image_decoder_set_get_area_cb(decoder,area);
    }
    reader->source = src;
    reader->next = 0;
    return true;
}
}
