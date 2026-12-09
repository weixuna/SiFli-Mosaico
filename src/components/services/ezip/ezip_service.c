/*
 * Dynamic EZIP loading and SF32LB57 hardware EZIP decoding service.
 *
 * Ported from SiFli-SDK example/multimedia/lvgl/ezip without LVGL dependency so
 * it coexists cleanly with PocketJS + EPIC:
 *   - Mounts the 4 MiB Flash ELMFAT partition (FS_REGION @0x148E0000) to `/`
 *   - Owns a 320 KiB non-cacheable PSRAM2 pool (within the 452 KiB PSRAM2 headroom)
 *   - Dynamically loads/unloads `.ezip` files from `/` or `/sdcard`
 *   - Decodes `.ezip` bitstreams directly via SF32LB57 HAL_EZIP (AHB output)
 */
#include "ezip_service.h"

#include <rtdevice.h>
#include <rtthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "bf0_hal.h"
#include "bf0_hal_ezip.h"
#include "drv_flash.h"
#include "mem_section.h"

#ifdef RT_USING_DFS
#include <dfs_fs.h>
#include <dfs_posix.h>
#endif

#define EZIP_PSRAM_POOL_BYTES (320u * 1024u)
#define EZIP_DECODE_TIMEOUT_MS 500u
#define EZIP_FS_ROOT "root"
#define EZIP_SDCARD_DEV "sd0"
#define EZIP_SDCARD_MOUNT "/sdcard"

/* Non-cacheable PSRAM2 window (0x62000000..0x62400000, MPU override active). */
#define PSRAM2_NC_START 0x62000000u
#define PSRAM2_NC_END 0x63000000u

/* Map into `.RW_PSRAM2` (non-cacheable PSRAM2, 452 KiB headroom) using the
 * linker script's `frambuf` section name. */
L2_NON_RET_BSS_SECT_BEGIN(frambuf)
L2_NON_RET_BSS_SECT(frambuf,
                    ALIGN(64) static uint8_t g_ezip_psram_pool[EZIP_PSRAM_POOL_BYTES]);
L2_NON_RET_BSS_SECT_END

static struct rt_memheap g_ezip_psram_heap;
static bool g_psram_heap_ready;

#ifdef HAL_EZIP_MODULE_ENABLED
static EZIP_HandleTypeDef g_ezip_handle;
static struct rt_semaphore g_ezip_done;
static struct rt_semaphore g_ezip_hw_sem;
static bool g_ezip_hw_ready;

/* Strong overrides for PocketJS epic.c weak hooks so EZIP->EPIC streaming and
 * standalone ezip_service_decode_to_buf() safely share hwp_ezip across threads. */
void pocket_ezip_hw_lock(void);
void pocket_ezip_hw_unlock(void);

void pocket_ezip_hw_lock(void) {
  if (g_ezip_hw_ready)
    rt_sem_take(&g_ezip_hw_sem, RT_WAITING_FOREVER);
}

void pocket_ezip_hw_unlock(void) {
  if (g_ezip_hw_ready)
    rt_sem_release(&g_ezip_hw_sem);
}

void EZIP_IRQHandler(void);
void EZIP_IRQHandler(void) {
  rt_interrupt_enter();
  HAL_EZIP_IRQHandler(&g_ezip_handle);
  rt_interrupt_leave();
}

static void ezip_cplt_cb(EZIP_HandleTypeDef *ezip) {
  (void)ezip;
  rt_sem_release(&g_ezip_done);
}
#endif /* HAL_EZIP_MODULE_ENABLED */

static bool addr_is_noncacheable(const void *ptr) {
  const uintptr_t a = (uintptr_t)ptr;
  return a >= PSRAM2_NC_START && a < PSRAM2_NC_END;
}

static uint32_t dcache_align_down(uintptr_t addr) {
  return (uint32_t)(addr & ~31u);
}

static int32_t dcache_align_len(uintptr_t addr, uint32_t len) {
  const uintptr_t start = addr & ~31u;
  const uintptr_t end = (addr + len + 31u) & ~31u;
  return (int32_t)(end - start);
}

void *ezip_psram_malloc(uint32_t size) {
  if (!g_psram_heap_ready || size == 0u)
    return NULL;
  return rt_memheap_alloc(&g_ezip_psram_heap, size);
}

void ezip_psram_free(void *ptr) {
  if (ptr != NULL && g_psram_heap_ready)
    rt_memheap_free(ptr);
}

static int ezip_fs_mount(void) {
#if defined(RT_USING_DFS) && defined(RT_USING_DFS_ELMFAT) && defined(FS_REGION_START_ADDR)
  register_mtd_device(FS_REGION_START_ADDR, FS_REGION_SIZE, EZIP_FS_ROOT);
  if (dfs_mount(EZIP_FS_ROOT, "/", "elm", 0, 0) == 0) {
    rt_kprintf("[ezip.fs] mounted flash '%s' (0x%08x, %u KiB) at /\n", EZIP_FS_ROOT,
               (unsigned)FS_REGION_START_ADDR, (unsigned)(FS_REGION_SIZE / 1024u));
  } else {
    rt_kprintf("[ezip.fs] mount failed, formatting ELMFAT on '%s'...\n", EZIP_FS_ROOT);
    if (dfs_mkfs("elm", EZIP_FS_ROOT) == 0 && dfs_mount(EZIP_FS_ROOT, "/", "elm", 0, 0) == 0) {
      rt_kprintf("[ezip.fs] formatted and mounted '%s' at /\n", EZIP_FS_ROOT);
    } else {
      rt_kprintf("[ezip.fs] failed to mount flash filesystem\n");
    }
  }
#else
  rt_kprintf("[ezip.fs] DFS/ELMFAT or FS_REGION not enabled\n");
#endif
  return RT_EOK;
}
INIT_ENV_EXPORT(ezip_fs_mount);

int ezip_mount_sdcard(void) {
#if defined(RT_USING_DFS) && defined(RT_USING_DFS_ELMFAT)
  rt_device_t msd = rt_device_find(EZIP_SDCARD_DEV);
  if (msd == RT_NULL) {
    rt_kprintf("[ezip.fs] sd card device '%s' not found\n", EZIP_SDCARD_DEV);
    return -1;
  }
  (void)mkdir(EZIP_SDCARD_MOUNT, 0777);
  if (dfs_mount(EZIP_SDCARD_DEV, EZIP_SDCARD_MOUNT, "elm", 0, 0) != 0) {
    rt_kprintf("[ezip.fs] mount '%s' to %s failed\n", EZIP_SDCARD_DEV, EZIP_SDCARD_MOUNT);
    return -2;
  }
  rt_kprintf("[ezip.fs] mounted '%s' to %s\n", EZIP_SDCARD_DEV, EZIP_SDCARD_MOUNT);
  return 0;
#else
  return -1;
#endif
}

static int ezip_service_init(void) {
  if (!g_psram_heap_ready) {
    rt_memheap_init(&g_ezip_psram_heap, "ezip_psram", g_ezip_psram_pool,
                    sizeof(g_ezip_psram_pool));
    g_psram_heap_ready = true;
  }

#ifdef HAL_EZIP_MODULE_ENABLED
  if (!g_ezip_hw_ready) {
    rt_sem_init(&g_ezip_done, "ezip_done", 0, RT_IPC_FLAG_FIFO);
    rt_sem_init(&g_ezip_hw_sem, "ezip_hw", 1, RT_IPC_FLAG_PRIO);

    HAL_NVIC_SetPriority(EZIP_IRQn, 3, 0);
    HAL_NVIC_EnableIRQ(EZIP_IRQn);

    memset(&g_ezip_handle, 0, sizeof(g_ezip_handle));
    g_ezip_handle.Instance = EZIP;
    g_ezip_handle.CpltCallback = ezip_cplt_cb;
    if (HAL_EZIP_Init(&g_ezip_handle) == HAL_OK) {
      g_ezip_hw_ready = true;
      rt_kprintf("[ezip] HAL_EZIP ready, psram2 pool=%u KiB\n",
                 (unsigned)(sizeof(g_ezip_psram_pool) / 1024u));
    } else {
      rt_kprintf("[ezip] HAL_EZIP_Init failed\n");
    }
  }
#else
  rt_kprintf("[ezip] HAL_EZIP_MODULE_ENABLED is off\n");
#endif
  return RT_EOK;
}
INIT_APP_EXPORT(ezip_service_init);

const char *ezip_color_type_name(uint8_t color_type) {
  switch (color_type) {
  case 0:
    return "GRAYSCALE";
  case 2:
    return "RGB888";
  case 3:
    return "INDEX8";
  case 4:
    return "GRAY_ALPHA";
  case 6:
    return "ARGB8888";
  case 8:
    return "RGB565";
  case 12:
    return "ARGB8565";
  default:
    return "UNKNOWN";
  }
}

static uint8_t bpp_for_color_type(uint8_t color_type) {
  switch (color_type) {
  case 0:
  case 3:
    return 1;
  case 4:
  case 8:
    return 2;
  case 2:
  case 12:
    return 3;
  case 6:
    return 4;
  default:
    return 2;
  }
}

int ezip_parse_info(ezip_dsc_t *dsc) {
  if (dsc == NULL || dsc->data == NULL || dsc->data_size < 12u)
    return -1;
  /* EZIP stream header (after the 4-byte LVGL header):
   *   data[4] low nibble = EZIP color_type (8=RGB565, 12=ARGB8565, 6=ARGB8888)
   *   data[8..9]         = big-endian width
   *   data[10..11]       = big-endian height
   */
  dsc->color_type = (uint8_t)(dsc->data[4] & 0x0Fu);
  dsc->bpp = bpp_for_color_type(dsc->color_type);
  const uint16_t stream_w = (uint16_t)(((uint16_t)dsc->data[8] << 8) | dsc->data[9]);
  const uint16_t stream_h = (uint16_t)(((uint16_t)dsc->data[10] << 8) | dsc->data[11]);
  dsc->width = stream_w != 0u ? stream_w : (uint16_t)dsc->header.w;
  dsc->height = stream_h != 0u ? stream_h : (uint16_t)dsc->header.h;
  return (dsc->width > 0u && dsc->height > 0u) ? 0 : -2;
}

int ezip_load_file(ezip_dsc_t *dsc, const char *path, bool use_psram) {
  if (dsc == NULL || path == NULL)
    return -1;
  memset(dsc, 0, sizeof(*dsc));

  FILE *fp = fopen(path, "rb");
  if (fp == NULL) {
    rt_kprintf("[ezip] open failed: %s\n", path);
    return -2;
  }

  if (fread(&dsc->header, sizeof(ezip_img_header_t), 1, fp) != 1) {
    fclose(fp);
    return -3;
  }
  fseek(fp, 0, SEEK_END);
  const long total_len = ftell(fp);
  if (total_len <= (long)sizeof(ezip_img_header_t)) {
    fclose(fp);
    return -4;
  }
  fseek(fp, (long)sizeof(ezip_img_header_t), SEEK_SET);
  dsc->data_size = (uint32_t)(total_len - (long)sizeof(ezip_img_header_t));
  dsc->use_psram = use_psram;

  /* Round allocation up to 4 bytes for EZIP DMA alignment. */
  const uint32_t alloc_size = (dsc->data_size + 3u) & ~3u;
  dsc->data = use_psram ? (uint8_t *)ezip_psram_malloc(alloc_size)
                        : (uint8_t *)rt_malloc(alloc_size);
  if (dsc->data == NULL) {
    rt_kprintf("[ezip] alloc %u B in %s failed\n", (unsigned)alloc_size,
               use_psram ? "psram2" : "sram");
    fclose(fp);
    return -5;
  }

  const size_t nread = fread(dsc->data, 1, dsc->data_size, fp);
  fclose(fp);
  if (nread != dsc->data_size) {
    ezip_unload(dsc);
    return -6;
  }

  if (ezip_parse_info(dsc) != 0) {
    ezip_unload(dsc);
    return -7;
  }
  return 0;
}

void ezip_unload(ezip_dsc_t *dsc) {
  if (dsc == NULL)
    return;
  if (dsc->data != NULL) {
    if (dsc->use_psram)
      ezip_psram_free(dsc->data);
    else
      rt_free(dsc->data);
    dsc->data = NULL;
  }
  dsc->data_size = 0;
  dsc->width = 0;
  dsc->height = 0;
}

int ezip_decode_to_buf(const ezip_dsc_t *dsc, uint8_t *dst, uint32_t dst_size,
                       uint32_t *elapsed_us) {
#ifdef HAL_EZIP_MODULE_ENABLED
  if (!g_ezip_hw_ready || dsc == NULL || dsc->data == NULL || dst == NULL)
    return -1;
  if (((uintptr_t)dsc->data & 3u) != 0u || ((uintptr_t)dst & 3u) != 0u) {
    rt_kprintf("[ezip] input/output must be 4-byte aligned\n");
    return -2;
  }
  const uint32_t needed = (uint32_t)dsc->width * (uint32_t)dsc->height * (uint32_t)dsc->bpp;
  if (dst_size < needed) {
    rt_kprintf("[ezip] dst buffer too small: %u < %u\n", (unsigned)dst_size, (unsigned)needed);
    return -3;
  }

  rt_sem_take(&g_ezip_hw_sem, RT_WAITING_FOREVER);

  if (!addr_is_noncacheable(dsc->data)) {
    SCB_CleanDCache_by_Addr((uint32_t *)dcache_align_down((uintptr_t)dsc->data),
                            dcache_align_len((uintptr_t)dsc->data, dsc->data_size));
  }
  if (!addr_is_noncacheable(dst)) {
    SCB_InvalidateDCache_by_Addr((uint32_t *)dcache_align_down((uintptr_t)dst),
                                 dcache_align_len((uintptr_t)dst, needed));
  }

  /* Drain any stale semaphore token before starting interrupt-driven decode. */
  while (rt_sem_trytake(&g_ezip_done) == RT_EOK) {
  }

  EZIP_DecodeConfigTypeDef cfg;
  memset(&cfg, 0, sizeof(cfg));
  cfg.input = dsc->data;
  cfg.output = dst;
  cfg.start_x = 0;
  cfg.start_y = 0;
  cfg.width = (int16_t)dsc->width;
  cfg.height = (int16_t)dsc->height;
  cfg.work_mode = HAL_EZIP_MODE_EZIP;
  cfg.output_mode = HAL_EZIP_OUTPUT_AHB;
  cfg.input_data_size = dsc->data_size;

  const uint32_t cyc_start = HAL_DBG_DWT_GetCycles();
  HAL_StatusTypeDef st = HAL_EZIP_Decode_IT(&g_ezip_handle, &cfg);
  int ret = 0;
  if (st != HAL_OK) {
    rt_kprintf("[ezip] HAL_EZIP_Decode_IT failed: %d\n", (int)st);
    ret = -4;
  } else {
    rt_err_t wait = rt_sem_take(&g_ezip_done, rt_tick_from_millisecond(EZIP_DECODE_TIMEOUT_MS));
    if (wait != RT_EOK) {
      rt_kprintf("[ezip] hardware decode timeout (state=%d err=0x%08x)\n",
                 (int)g_ezip_handle.State, (unsigned)g_ezip_handle.ErrorCode);
      ret = -5;
    } else if (g_ezip_handle.State == HAL_EZIP_STATE_ERROR) {
      rt_kprintf("[ezip] hardware decode error: 0x%08x\n", (unsigned)g_ezip_handle.ErrorCode);
      ret = -6;
    }
  }
  const uint32_t cyc_elapsed = HAL_DBG_DWT_GetCycles() - cyc_start;

  if (ret == 0 && !addr_is_noncacheable(dst)) {
    SCB_InvalidateDCache_by_Addr((uint32_t *)dcache_align_down((uintptr_t)dst),
                                 dcache_align_len((uintptr_t)dst, needed));
  }

  rt_sem_release(&g_ezip_hw_sem);

  if (elapsed_us != NULL) {
    const uint32_t hclk_mhz = HAL_RCC_GetHCLKFreq(CORE_ID_HCPU) / 1000000u;
    *elapsed_us = hclk_mhz != 0u ? (cyc_elapsed / hclk_mhz) : 0u;
  }
  return ret;
#else
  (void)dsc;
  (void)dst;
  (void)dst_size;
  (void)elapsed_us;
  return -1;
#endif
}
