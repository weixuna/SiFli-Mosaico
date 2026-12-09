#ifndef EZIP_SERVICE_H
#define EZIP_SERVICE_H

#include <stdbool.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/**
 * @brief LVGL v8 compatible 4-byte image header prefix written by ezip_linux
 *        (`-binfile 2 -binext .ezip -lvgl_version 8 -winsize 2048`).
 */
typedef struct {
  uint32_t cf : 5;
  uint32_t always_zero : 3;
  uint32_t reserved : 2;
  uint32_t w : 11;
  uint32_t h : 11;
} ezip_img_header_t;

/**
 * @brief Dynamic EZIP image descriptor (no LVGL dependency).
 */
typedef struct {
  ezip_img_header_t header;
  uint16_t width;
  uint16_t height;
  uint8_t color_type; /* EZIP_EZIPA_COLOR_* (8=RGB565, 12=ARGB8565, 6=ARGB8888, 2=RGB888) */
  uint8_t bpp;        /* Decoded bytes per pixel (1, 2, 3, or 4) */
  bool use_psram;     /* true: allocated from PSRAM2 ezip pool, false: SRAM heap */
  uint32_t data_size; /* Compressed EZIP bitstream length (excluding 4B header) */
  uint8_t *data;      /* 4-byte aligned compressed EZIP bitstream */
} ezip_dsc_t;

/**
 * @brief Allocate/free from the dedicated 320 KiB non-cacheable PSRAM2 EZIP pool.
 */
void *ezip_psram_malloc(uint32_t size);
void ezip_psram_free(void *ptr);

/**
 * @brief Mount SD card (`sd0`) to `/sdcard` on demand.
 * @return 0 on success, negative error code otherwise.
 */
int ezip_mount_sdcard(void);

/**
 * @brief Parse EZIP stream metadata (color type, bpp, width, height) from a
 *        loaded descriptor or raw buffer.
 */
int ezip_parse_info(ezip_dsc_t *dsc);

/**
 * @brief Dynamically load a `.ezip` file from Flash FS (`/`) or `/sdcard` into
 *        PSRAM2 (`use_psram = true`) or SRAM (`use_psram = false`).
 * @return 0 on success, negative error code on failure.
 */
int ezip_load_file(ezip_dsc_t *dsc, const char *path, bool use_psram);

/**
 * @brief Release memory owned by a loaded `ezip_dsc_t`.
 */
void ezip_unload(ezip_dsc_t *dsc);

/**
 * @brief Hardware-decode a loaded `.ezip` descriptor into `dst` via SF32LB57
 *        `HAL_EZIP` (`HAL_EZIP_OUTPUT_AHB`).
 *
 * @param dsc        Loaded EZIP descriptor (input must be 4-byte aligned).
 * @param dst        4-byte aligned output pixel buffer.
 * @param dst_size   Capacity of `dst` in bytes (>= width * height * bpp).
 * @param elapsed_us Optional output for hardware decode duration in microseconds.
 * @return 0 on success, negative error code on failure.
 */
int ezip_decode_to_buf(const ezip_dsc_t *dsc, uint8_t *dst, uint32_t dst_size,
                       uint32_t *elapsed_us);

/**
 * @brief Human-readable name for EZIP color_type.
 */
const char *ezip_color_type_name(uint8_t color_type);

#ifdef __cplusplus
}
#endif

#endif /* EZIP_SERVICE_H */
