/*
 * MSH shell commands for dynamic EZIP loading and SF32LB57 hardware decoding.
 *
 * Commands:
 *   ezip_ls [dir]                 list files on Flash FS (/) or /sdcard
 *   ezip_info <path>              inspect .ezip header and compression stats
 *   ezip_load <path> [sram|psram] dynamically load & hardware-decode .ezip
 *   ezip_unload                   unload active dynamic .ezip buffer
 *   ezip_mount_sd                 mount SD card to /sdcard
 *   ezip_bench                    benchmark /card_hero.ezip and /cam.ezip
 */
#include <rtthread.h>
#include <stdio.h>
#include <string.h>

#ifdef RT_USING_DFS
#include <dfs_posix.h>
#endif

#include "components/services/ezip/ezip_service.h"

static ezip_dsc_t g_active_dsc;
static bool g_has_active_dsc;

static uint32_t fnv1a_32(const uint8_t *buf, uint32_t len) {
  uint32_t h = 2166136261u;
  for (uint32_t i = 0; i < len; ++i) {
    h ^= buf[i];
    h *= 16777619u;
  }
  return h;
}

static int cmd_ezip_ls(int argc, char **argv) {
#ifdef RT_USING_DFS
  const char *dir_path = (argc >= 2) ? argv[1] : "/";
  DIR *dir = opendir(dir_path);
  if (dir == NULL) {
    rt_kprintf("[ezip] opendir failed: %s\n", dir_path);
    return -1;
  }
  rt_kprintf("[ezip] listing %s:\n", dir_path);
  struct dirent *ent;
  while ((ent = readdir(dir)) != NULL) {
    char full[128];
    struct stat st;
    rt_snprintf(full, sizeof(full), "%s/%s",
                strcmp(dir_path, "/") == 0 ? "" : dir_path, ent->d_name);
    if (stat(full, &st) == 0) {
      rt_kprintf("  %-24s %8u B\n", ent->d_name, (unsigned)st.st_size);
    } else {
      rt_kprintf("  %s\n", ent->d_name);
    }
  }
  closedir(dir);
  return 0;
#else
  (void)argc;
  (void)argv;
  rt_kprintf("[ezip] DFS not enabled\n");
  return -1;
#endif
}
MSH_CMD_EXPORT_ALIAS(cmd_ezip_ls, ezip_ls, List files in Flash FS: ezip_ls [dir]);

static int cmd_ezip_info(int argc, char **argv) {
  if (argc < 2) {
    rt_kprintf("Usage: ezip_info <path>\n");
    return -1;
  }
  ezip_dsc_t dsc;
  if (ezip_load_file(&dsc, argv[1], true) != 0)
    return -1;

  const uint32_t raw_bytes = (uint32_t)dsc.width * dsc.height * dsc.bpp;
  const uint32_t ratio_x10 = dsc.data_size != 0u ? (raw_bytes * 10u) / dsc.data_size : 0u;
  rt_kprintf("[ezip] %s: %ux%u %s (%u B/px), ezip=%u B, raw=%u B (%u.%ux)\n", argv[1],
             (unsigned)dsc.width, (unsigned)dsc.height, ezip_color_type_name(dsc.color_type),
             (unsigned)dsc.bpp, (unsigned)dsc.data_size, (unsigned)raw_bytes,
             (unsigned)(ratio_x10 / 10u), (unsigned)(ratio_x10 % 10u));
  ezip_unload(&dsc);
  return 0;
}
MSH_CMD_EXPORT_ALIAS(cmd_ezip_info, ezip_info, Inspect .ezip file header: ezip_info <path>);

static int run_load_and_decode(const char *path, bool use_psram, bool keep_loaded) {
  if (g_has_active_dsc) {
    ezip_unload(&g_active_dsc);
    g_has_active_dsc = false;
  }

  ezip_dsc_t dsc;
  const int lr = ezip_load_file(&dsc, path, use_psram);
  if (lr != 0) {
    rt_kprintf("[ezip] load failed (%d): %s\n", lr, path);
    return lr;
  }

  const uint32_t raw_bytes = (uint32_t)dsc.width * dsc.height * dsc.bpp;
  const uint32_t alloc_bytes = (raw_bytes + 3u) & ~3u;
  uint8_t *dst = (uint8_t *)ezip_psram_malloc(alloc_bytes);
  if (dst == NULL) {
    rt_kprintf("[ezip] decode buffer alloc failed (%u B needed in psram2 pool)\n",
               (unsigned)alloc_bytes);
    if (keep_loaded) {
      g_active_dsc = dsc;
      g_has_active_dsc = true;
    } else {
      ezip_unload(&dsc);
    }
    return -2;
  }

  uint32_t us = 0;
  const int dr = ezip_decode_to_buf(&dsc, dst, alloc_bytes, &us);
  if (dr == 0) {
    const uint32_t crc = fnv1a_32(dst, raw_bytes);
    const uint32_t ratio_x10 = dsc.data_size != 0u ? (raw_bytes * 10u) / dsc.data_size : 0u;
    rt_kprintf("[ezip] OK %s (%s): %ux%u %s, %u B -> %u B (%u.%ux) in %u us, fnv32=0x%08x\n",
               path, use_psram ? "psram2" : "sram", (unsigned)dsc.width, (unsigned)dsc.height,
               ezip_color_type_name(dsc.color_type), (unsigned)dsc.data_size, (unsigned)raw_bytes,
               (unsigned)(ratio_x10 / 10u), (unsigned)(ratio_x10 % 10u), (unsigned)us,
               (unsigned)crc);
  } else {
    rt_kprintf("[ezip] decode failed (%d): %s\n", dr, path);
  }

  ezip_psram_free(dst);
  if (keep_loaded && dr == 0) {
    g_active_dsc = dsc;
    g_has_active_dsc = true;
  } else {
    ezip_unload(&dsc);
  }
  return dr;
}

static int cmd_ezip_load(int argc, char **argv) {
  if (argc < 2 || argc > 3) {
    rt_kprintf("Usage: ezip_load <path> [psram|sram]\n");
    return -1;
  }
  bool use_psram = true;
  if (argc == 3) {
    if (strcmp(argv[2], "sram") == 0)
      use_psram = false;
    else if (strcmp(argv[2], "psram") == 0)
      use_psram = true;
    else {
      rt_kprintf("Invalid mem type '%s', use psram or sram\n", argv[2]);
      return -1;
    }
  }
  return run_load_and_decode(argv[1], use_psram, true);
}
MSH_CMD_EXPORT_ALIAS(cmd_ezip_load, ezip_load, Load & HW-decode .ezip: ezip_load <path> [psram|sram]);

static int cmd_ezip_unload(void) {
  if (!g_has_active_dsc) {
    rt_kprintf("[ezip] no active ezip loaded\n");
    return 0;
  }
  ezip_unload(&g_active_dsc);
  g_has_active_dsc = false;
  rt_kprintf("[ezip] unloaded\n");
  return 0;
}
MSH_CMD_EXPORT_ALIAS(cmd_ezip_unload, ezip_unload, Unload active dynamic .ezip buffer);

static int cmd_ezip_mount_sd(void) {
  return ezip_mount_sdcard();
}
MSH_CMD_EXPORT_ALIAS(cmd_ezip_mount_sd, ezip_mount_sd, Mount SD card to /sdcard);

static int cmd_ezip_bench(void) {
  static const char *const kFiles[] = {
      "/card_hero.ezip",
      "/card_token_bg.ezip",
      "/cam.ezip",
      "/vibe.ezip",
      "/settings.ezip",
  };
  int failures = 0;
  for (size_t i = 0; i < sizeof(kFiles) / sizeof(kFiles[0]); ++i) {
    if (run_load_and_decode(kFiles[i], true, false) != 0)
      ++failures;
  }
  rt_kprintf("[ezip] bench complete: %u/%u passed\n",
             (unsigned)(sizeof(kFiles) / sizeof(kFiles[0]) - (size_t)failures),
             (unsigned)(sizeof(kFiles) / sizeof(kFiles[0])));
  return failures;
}
MSH_CMD_EXPORT_ALIAS(cmd_ezip_bench, ezip_bench, Benchmark HW EZIP load & decode on /disk assets);
