#pragma once

#include <stdint.h>
#include <stdbool.h>
#include <stddef.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef struct gif_decoder_t gif_decoder_t;

gif_decoder_t *gif_decoder_open(const uint8_t *data, size_t size);
void gif_decoder_close(gif_decoder_t *gif);

/**
 * Decode the next frame onto the internal RGB565 big-endian canvas.
 * Loops automatically when reaching the GIF trailer (';').
 *
 * @return 1 on new frame decoded, -1 on parse/memory error.
 */
int gif_decoder_next_frame(gif_decoder_t *gif);

uint16_t gif_decoder_width(const gif_decoder_t *gif);
uint16_t gif_decoder_height(const gif_decoder_t *gif);
uint32_t gif_decoder_delay_ms(const gif_decoder_t *gif);
const uint8_t *gif_decoder_canvas_rgb565_be(const gif_decoder_t *gif);

#ifdef __cplusplus
}
#endif
