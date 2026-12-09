#include "gif_decoder.h"

#include <string.h>
#include <os/mem.h>

#define LZW_MAXBITS     12
#define LZW_TABLE_SIZE  (1 << LZW_MAXBITS)
#define LZW_CACHE_SIZE  (LZW_TABLE_SIZE * 4)

#ifndef MIN
#define MIN(a, b) ((a) < (b) ? (a) : (b))
#endif

typedef struct {
    int size;
    uint8_t colors[256 * 3];
} gif_palette_t;

typedef struct {
    uint16_t delay;
    uint8_t tindex;
    uint8_t disposal;
    uint8_t input;
    uint8_t transparency;
} gif_gce_t;

struct gif_decoder_t {
    const uint8_t *data;
    size_t data_len;
    size_t pos;
    size_t anim_start;
    uint16_t width;
    uint16_t height;
    uint16_t fx, fy, fw, fh;
    uint8_t bgindex;
    bool has_prev_frame;
    gif_gce_t gce;
    gif_palette_t gct;
    gif_palette_t lct;
    gif_palette_t *palette;
    uint8_t *canvas_rgb565_be; /* width * height * 2 */
    uint8_t *frame_indices;    /* width * height */
    uint8_t *lzw_cache;        /* LZW_CACHE_SIZE */
};

static inline void rgb888_to_rgb565_be(uint8_t r, uint8_t g, uint8_t b, uint8_t *out)
{
    uint16_t c = (uint16_t)(((r & 0xF8U) << 8) | ((g & 0xFCU) << 3) | ((b & 0xF8U) >> 3));
    out[0] = (uint8_t)(c >> 8);
    out[1] = (uint8_t)(c & 0xFF);
}

static bool gif_read(gif_decoder_t *gif, void *buf, size_t len)
{
    if (gif->pos + len > gif->data_len) {
        return false;
    }
    memcpy(buf, gif->data + gif->pos, len);
    gif->pos += len;
    return true;
}

static bool gif_read_u16(gif_decoder_t *gif, uint16_t *out)
{
    uint8_t b[2];
    if (!gif_read(gif, b, 2)) {
        return false;
    }
    *out = (uint16_t)b[0] | ((uint16_t)b[1] << 8);
    return true;
}

static bool gif_seek_cur(gif_decoder_t *gif, size_t offset)
{
    if (gif->pos + offset > gif->data_len) {
        return false;
    }
    gif->pos += offset;
    return true;
}

static void discard_sub_blocks(gif_decoder_t *gif)
{
    uint8_t size = 0;
    do {
        if (!gif_read(gif, &size, 1)) {
            return;
        }
        if (!gif_seek_cur(gif, size)) {
            return;
        }
    } while (size != 0);
}

static void read_ext(gif_decoder_t *gif)
{
    uint8_t label = 0;
    if (!gif_read(gif, &label, 1)) {
        return;
    }
    if (label == 0xF9) {
        uint8_t blk_size = 0;
        uint8_t rdit = 0;
        if (!gif_read(gif, &blk_size, 1) || blk_size != 4) {
            discard_sub_blocks(gif);
            return;
        }
        if (!gif_read(gif, &rdit, 1)) {
            return;
        }
        gif->gce.disposal     = (rdit >> 2) & 0x03;
        gif->gce.input        = (rdit >> 1) & 0x01;
        gif->gce.transparency = rdit & 0x01;
        if (!gif_read_u16(gif, &gif->gce.delay)) {
            return;
        }
        if (!gif_read(gif, &gif->gce.tindex, 1)) {
            return;
        }
        gif_seek_cur(gif, 1); /* block terminator */
    } else if (label == 0x01) {
        gif_seek_cur(gif, 13);
        discard_sub_blocks(gif);
    } else if (label == 0xFF) {
        gif_seek_cur(gif, 12);
        discard_sub_blocks(gif);
    } else {
        discard_sub_blocks(gif);
    }
}

static uint16_t get_key(gif_decoder_t *gif, int key_size, uint8_t *sub_len, uint8_t *shift, uint8_t *byte)
{
    int bits_read = 0;
    int frag_size = 0;
    uint16_t key = 0;

    for (bits_read = 0; bits_read < key_size; bits_read += frag_size) {
        int rpad = (*shift + bits_read) % 8;
        if (rpad == 0) {
            if (*sub_len == 0) {
                if (!gif_read(gif, sub_len, 1) || *sub_len == 0) {
                    return 0x1000;
                }
            }
            if (!gif_read(gif, byte, 1)) {
                return 0x1000;
            }
            (*sub_len)--;
        }
        frag_size = MIN(key_size - bits_read, 8 - rpad);
        key |= (uint16_t)((*byte) >> rpad) << bits_read;
    }
    key &= (uint16_t)((1U << key_size) - 1U);
    *shift = (uint8_t)((*shift + key_size) % 8);
    return key;
}

static int read_image_data(gif_decoder_t *gif, int interlace)
{
    uint8_t byte = 0;
    if (!gif_read(gif, &byte, 1)) {
        return -1;
    }

    int key_size = (int)byte;
    if (key_size < 2 || key_size > 8) {
        return -1;
    }

    size_t start = gif->pos;
    discard_sub_blocks(gif);
    size_t end = gif->pos;
    gif->pos = start;

    uint16_t clear_code = (uint16_t)(1U << key_size);
    uint16_t stop_code  = (uint16_t)(clear_code + 1U);
    uint16_t new_codes  = (uint16_t)(clear_code + 2U);

    int linesize = gif->width;
    uint8_t *ptr_base = &gif->frame_indices[gif->fy * linesize + gif->fx];
    uint8_t *ptr_row_start = ptr_base;
    uint8_t *ptr = ptr_row_start;

    uint8_t *p_stack  = gif->lzw_cache;
    uint8_t *p_suffix = gif->lzw_cache + LZW_TABLE_SIZE;
    uint16_t *p_prefix = (uint16_t *)(gif->lzw_cache + LZW_TABLE_SIZE * 2);
    uint8_t *sp = p_stack;

    uint8_t sub_len = 0, shift = 0;
    int pass = 0, y = 0;
    int frm_off = 0;
    int frm_size = (int)gif->fw * (int)gif->fh;
    int curr_size = key_size + 1;
    int top_slot = 1 << curr_size;
    int slot = new_codes;
    int first_value = -1;
    int last_key = -1;
    uint16_t key = 0;

    while (frm_off < frm_size) {
        while (sp > p_stack) {
            if (frm_off >= frm_size) {
                gif->pos = end;
                return -1;
            }
            *ptr++ = *(--sp);
            frm_off++;
            if ((ptr - ptr_row_start) == gif->fw) {
                if (interlace) {
                    switch (pass) {
                        case 0:
                        case 1:
                            y += 8;
                            ptr_row_start += linesize * 8;
                            break;
                        case 2:
                            y += 4;
                            ptr_row_start += linesize * 4;
                            break;
                        case 3:
                            y += 2;
                            ptr_row_start += linesize * 2;
                            break;
                        default:
                            break;
                    }
                    while (y >= gif->fh) {
                        y = 4 >> pass;
                        ptr_row_start = ptr_base + linesize * y;
                        pass++;
                    }
                } else {
                    ptr_row_start += linesize;
                }
                ptr = ptr_row_start;
            }
        }

        key = get_key(gif, curr_size, &sub_len, &shift, &byte);
        if (key == stop_code || key >= LZW_TABLE_SIZE) {
            break;
        }
        if (key == clear_code) {
            curr_size = key_size + 1;
            slot = new_codes;
            top_slot = 1 << curr_size;
            first_value = -1;
            last_key = -1;
            sp = p_stack;
            continue;
        }

        uint16_t curr_code = key;
        if (curr_code == (uint16_t)slot && first_value >= 0) {
            if (sp >= p_stack + LZW_TABLE_SIZE) {
                gif->pos = end;
                return -1;
            }
            *sp++ = (uint8_t)first_value;
            curr_code = (uint16_t)last_key;
        } else if (curr_code >= (uint16_t)slot) {
            break;
        }

        while (curr_code >= new_codes) {
            if (sp >= p_stack + LZW_TABLE_SIZE) {
                gif->pos = end;
                return -1;
            }
            *sp++ = p_suffix[curr_code];
            curr_code = p_prefix[curr_code];
        }
        if (sp >= p_stack + LZW_TABLE_SIZE) {
            gif->pos = end;
            return -1;
        }
        *sp++ = (uint8_t)curr_code;

        if (slot < top_slot && last_key >= 0) {
            p_suffix[slot] = (uint8_t)curr_code;
            p_prefix[slot] = (uint16_t)last_key;
            slot++;
        }
        first_value = (int)curr_code;
        last_key = (int)key;
        if (slot >= top_slot && curr_size < LZW_MAXBITS) {
            top_slot <<= 1;
            curr_size++;
        }
    }

    gif->pos = end;
    return 0;
}

static void render_frame_to_canvas(gif_decoder_t *gif)
{
    for (uint16_t j = 0; j < gif->fh; j++) {
        uint32_t row_off = (uint32_t)(gif->fy + j) * gif->width + gif->fx;
        for (uint16_t k = 0; k < gif->fw; k++) {
            uint8_t index = gif->frame_indices[row_off + k];
            if (!gif->gce.transparency || index != gif->gce.tindex) {
                const uint8_t *c = &gif->palette->colors[(uint32_t)index * 3U];
                rgb888_to_rgb565_be(c[0], c[1], c[2], &gif->canvas_rgb565_be[(row_off + k) * 2U]);
            }
        }
    }
}

static void dispose_prev_frame(gif_decoder_t *gif)
{
    if (!gif->has_prev_frame) {
        return;
    }
    if (gif->gce.disposal == 2) {
        const uint8_t *bg = &gif->gct.colors[(uint32_t)gif->bgindex * 3U];
        uint8_t bg565[2];
        rgb888_to_rgb565_be(bg[0], bg[1], bg[2], bg565);

        for (uint16_t j = 0; j < gif->fh; j++) {
            uint32_t row_off = (uint32_t)(gif->fy + j) * gif->width + gif->fx;
            for (uint16_t k = 0; k < gif->fw; k++) {
                gif->canvas_rgb565_be[(row_off + k) * 2U + 0] = bg565[0];
                gif->canvas_rgb565_be[(row_off + k) * 2U + 1] = bg565[1];
            }
        }
    }
}

gif_decoder_t *gif_decoder_open(const uint8_t *data, size_t size)
{
    if (!data || size < 14) {
        return NULL;
    }
    if (memcmp(data, "GIF", 3) != 0) {
        return NULL;
    }
    if (memcmp(data + 3, "89a", 3) != 0 && memcmp(data + 3, "87a", 3) != 0) {
        return NULL;
    }

    gif_decoder_t *gif = (gif_decoder_t *)os_zalloc(sizeof(gif_decoder_t));
    if (!gif) {
        return NULL;
    }
    gif->data = data;
    gif->data_len = size;
    gif->pos = 6;

    uint8_t fdsz = 0, aspect = 0;
    if (!gif_read_u16(gif, &gif->width) ||
        !gif_read_u16(gif, &gif->height) ||
        !gif_read(gif, &fdsz, 1) ||
        !gif_read(gif, &gif->bgindex, 1) ||
        !gif_read(gif, &aspect, 1)) {
        os_free(gif);
        return NULL;
    }

    if (gif->width == 0 || gif->height == 0 || !(fdsz & 0x80)) {
        os_free(gif);
        return NULL;
    }

    gif->gct.size = 1 << ((fdsz & 0x07) + 1);
    if (!gif_read(gif, gif->gct.colors, (size_t)gif->gct.size * 3U)) {
        os_free(gif);
        return NULL;
    }
    gif->palette = &gif->gct;

    size_t px_cnt = (size_t)gif->width * (size_t)gif->height;
    gif->canvas_rgb565_be = (uint8_t *)os_malloc(px_cnt * 2U);
    gif->frame_indices    = (uint8_t *)os_zalloc(px_cnt);
    gif->lzw_cache        = (uint8_t *)os_malloc(LZW_CACHE_SIZE);
    if (!gif->canvas_rgb565_be || !gif->frame_indices || !gif->lzw_cache) {
        gif_decoder_close(gif);
        return NULL;
    }

    const uint8_t *bg = &gif->gct.colors[(uint32_t)gif->bgindex * 3U];
    uint8_t bg565[2];
    rgb888_to_rgb565_be(bg[0], bg[1], bg[2], bg565);
    for (size_t i = 0; i < px_cnt; i++) {
        gif->canvas_rgb565_be[i * 2U + 0] = bg565[0];
        gif->canvas_rgb565_be[i * 2U + 1] = bg565[1];
    }

    gif->anim_start = gif->pos;
    return gif;
}

void gif_decoder_close(gif_decoder_t *gif)
{
    if (!gif) {
        return;
    }
    if (gif->canvas_rgb565_be) {
        os_free(gif->canvas_rgb565_be);
    }
    if (gif->frame_indices) {
        os_free(gif->frame_indices);
    }
    if (gif->lzw_cache) {
        os_free(gif->lzw_cache);
    }
    os_free(gif);
}

int gif_decoder_next_frame(gif_decoder_t *gif)
{
    if (!gif) {
        return -1;
    }

    dispose_prev_frame(gif);

    uint8_t sep = 0;
    for (;;) {
        if (!gif_read(gif, &sep, 1)) {
            return -1;
        }
        if (sep == ',') {
            break;
        } else if (sep == ';') {
            gif->pos = gif->anim_start;
            gif->has_prev_frame = false;
        } else if (sep == '!') {
            read_ext(gif);
        } else {
            return -1;
        }
    }

    if (!gif_read_u16(gif, &gif->fx) ||
        !gif_read_u16(gif, &gif->fy) ||
        !gif_read_u16(gif, &gif->fw) ||
        !gif_read_u16(gif, &gif->fh)) {
        return -1;
    }

    if ((uint32_t)gif->fx + gif->fw > gif->width || (uint32_t)gif->fy + gif->fh > gif->height) {
        return -1;
    }

    uint8_t fisrz = 0;
    if (!gif_read(gif, &fisrz, 1)) {
        return -1;
    }
    int interlace = (fisrz & 0x40) ? 1 : 0;
    if (fisrz & 0x80) {
        gif->lct.size = 1 << ((fisrz & 0x07) + 1);
        if (!gif_read(gif, gif->lct.colors, (size_t)gif->lct.size * 3U)) {
            return -1;
        }
        gif->palette = &gif->lct;
    } else {
        gif->palette = &gif->gct;
    }

    if (read_image_data(gif, interlace) != 0) {
        return -1;
    }

    render_frame_to_canvas(gif);
    gif->has_prev_frame = true;
    return 1;
}

uint16_t gif_decoder_width(const gif_decoder_t *gif)
{
    return gif ? gif->width : 0;
}

uint16_t gif_decoder_height(const gif_decoder_t *gif)
{
    return gif ? gif->height : 0;
}

uint32_t gif_decoder_delay_ms(const gif_decoder_t *gif)
{
    if (!gif || gif->gce.delay == 0) {
        return 80U;
    }
    return (uint32_t)gif->gce.delay * 10U;
}

const uint8_t *gif_decoder_canvas_rgb565_be(const gif_decoder_t *gif)
{
    return gif ? gif->canvas_rgb565_be : NULL;
}
