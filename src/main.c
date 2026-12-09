/*
 * PocketJS composition for the Mosaico watch (SF32LB57EY, 480x480 AMOLED).
 *
 * The program owns display, EPIC, input and the guest:
 *   - CONFIG_BSP_USING_EPIC must be off (platforms/sifli owns EPIC_IRQHandler)
 *   - CONFIG_BSP_USING_LCD_FRAMEBUFFER and LVGL must be off
 *   - framebuffers live in PSRAM2 through L2_NON_RET_BSS_SECT("frambuf")
 *   - the shared Rust/QuickJS heap lives in cached PSRAM1 through hooks.c
 */
#include <rtdevice.h>
#include <rtthread.h>
#include <string.h>

#include "board_power.h"
#include "mem_section.h"
#include "pocket/sifli.h"
#include "pocket_profile.h"
#include "pocket_quickjs_abi.h"

#define FRAMEBUFFER_COUNT 3u
#define FRAMEBUFFER_PIXELS ((size_t)POCKET_PROFILE_WIDTH * (size_t)POCKET_PROFILE_HEIGHT)
/* Pad to 64 bytes so every row of every buffer starts aligned. */
#define FRAMEBUFFER_STRIDE (((FRAMEBUFFER_PIXELS + 31u) / 32u) * 32u)

/* Shared pocket_host_* heap: 2.25 MiB in cached PSRAM1 (POCKETJS_HEAP_KB=2304).
 * RUNTIME_HEAP_LIMIT is a logical cap (must exceed pocketjs_app_size so package
 * admission succeeds as new images are added; allocates zero extra PSRAM). */
#define RUNTIME_HEAP_LIMIT (4096u * 1024u)
#define GUEST_HEAP_LIMIT (1792u * 1024u)
#define PROACTIVE_GC_BYTES (1792u * 1024u)
#define GUEST_STACK_LIMIT (96u * 1024u)
#define TICK_STACK_BYTES (128u * 1024u)

extern const uint8_t pocketjs_app_data[];
extern const uint32_t pocketjs_app_size;
extern const uint8_t pocketjs_epic_data[];
extern const uint32_t pocketjs_epic_size;

/* .RW_PSRAM2 is the non-cacheable 4 MiB PSRAM2 window at 0x62000000. EPIC
 * and the LCD DMA read these buffers directly; POCKETJS_MPU_OVERRIDE marks
 * the window non-cacheable before the first write. */
L2_NON_RET_BSS_SECT_BEGIN(frambuf)
L2_NON_RET_BSS_SECT(frambuf,
                    ALIGN(64) static uint16_t
                        g_framebuffer_storage[FRAMEBUFFER_COUNT][FRAMEBUFFER_STRIDE]);
L2_NON_RET_BSS_SECT_END

static uint16_t *const g_framebuffers[FRAMEBUFFER_COUNT] = {
    g_framebuffer_storage[0],
    g_framebuffer_storage[1],
    g_framebuffer_storage[2],
};

/* Keep the EZIP-compressed native texture table (~61 KiB for 27 images; 256 KiB
 * holds ~100+ EZIP textures) in PSRAM2 for full-speed EZIP->EPIC streaming. */
#define EPIC_TABLE_BYTES (256u * 1024u)
L2_NON_RET_BSS_SECT(frambuf, ALIGN(64) static uint8_t g_epic_table[EPIC_TABLE_BYTES]);

static pocket_sifli_package g_package;

/* The Mosaico panel is mounted 180 degrees from the CO5300 MADCTL setup in
 * the SDK's H0214 init. drv_lcd.rotate flips set_window/draw_rect_async and
 * the touch driver flips its coordinates; both must be applied after the
 * devices are open and before the first frame. */
static void board_display_rotate_180(void) {
  rt_device_t lcd = rt_device_find("lcd");
  if (lcd != RT_NULL)
    (void)rt_device_control(lcd, RTGRAPHIC_CTRL_ROTATE_180, NULL);
  else
    rt_kprintf("[PocketJS] lcd device missing for rotation\n");

  rt_device_t touch = rt_device_find("touch");
  if (touch != RT_NULL) {
    struct rt_device_rect_info rect = {0, 0, POCKET_PROFILE_WIDTH, POCKET_PROFILE_HEIGHT};
    (void)rt_device_control(touch, RTGRAPHIC_CTRL_ROTATE_180, &rect);
  }
}

#if defined(POCKETJS_INPUT_KEYS)
/* sf32lb57ey_mosaicox_n16r8-qspi: KEY1 = PA34, active high. */
static const pocket_sifli_key g_keys[] = {
    {.pin = 34, .buttons = POCKET_BUTTON_UP, .active_high = true},
};
#endif

typedef struct {
  pocket_sifli_epic *epic;
  pocket_render_sifli_epic *renderer;
  pocket_sifli_display *display;
  pocket_sifli_touch *touch;
#if defined(POCKETJS_INPUT_KEYS)
  pocket_sifli_keys *keys;
#endif
  pocket_sifli_guest *guest;
  pocket_runtime *runtime;
} app_state;

static void app_release(app_state *state) {
  if (state->runtime != NULL) {
    pocket_runtime_destroy(state->runtime);
    state->runtime = NULL;
  }
  if (state->guest != NULL) {
    pocket_sifli_guest_destroy(state->guest);
    state->guest = NULL;
  }
  if (state->display != NULL) {
    pocket_sifli_display_destroy(state->display);
    state->display = NULL;
  }
  if (state->renderer != NULL) {
    pocket_render_sifli_epic_destroy(state->renderer);
    state->renderer = NULL;
  }
  if (state->epic != NULL) {
    pocket_sifli_epic_destroy(state->epic);
    state->epic = NULL;
  }
#if defined(POCKETJS_INPUT_KEYS)
  if (state->keys != NULL) {
    pocket_sifli_keys_destroy(state->keys);
    state->keys = NULL;
  }
#endif
  if (state->touch != NULL) {
    pocket_sifli_touch_destroy(state->touch);
    state->touch = NULL;
  }
}

static int app_configure(app_state *state) {
  /* 1. Allocator shared by the Rust runtime and QuickJS. */
  if (pocket_sifli_heap_init() != POCKET_STATUS_OK) {
    rt_kprintf("[PocketJS] pocket_sifli_heap_init failed\n");
    return -1;
  }

  g_package.data = pocketjs_app_data;
  g_package.size = (size_t)pocketjs_app_size;

  /* 2. EPIC executor and DrawList renderer. The executor and display must
   * receive the same framebuffer array in the same order. */
  pocket_sifli_epic_config epic_config = {
      .struct_size = sizeof(epic_config),
      .framebuffers = g_framebuffers,
      .framebuffer_count = FRAMEBUFFER_COUNT,
      .width = POCKET_PROFILE_WIDTH,
      .height = POCKET_PROFILE_HEIGHT,
  };
  if (pocket_sifli_epic_create(&epic_config, &state->epic) != POCKET_STATUS_OK) {
    rt_kprintf("[PocketJS] pocket_sifli_epic_create failed\n");
    return -1;
  }

  if ((size_t)pocketjs_epic_size > sizeof(g_epic_table)) {
    rt_kprintf("[PocketJS] epic table too large: %u > %u\n",
               (unsigned)pocketjs_epic_size, (unsigned)sizeof(g_epic_table));
    return -1;
  }
  memcpy(g_epic_table, pocketjs_epic_data, (size_t)pocketjs_epic_size);
  pocket_epic_config renderer_config = {
      .struct_size = sizeof(renderer_config),
      .scale = 1,
      .native_textures = g_epic_table,
      .native_texture_bytes = (size_t)pocketjs_epic_size,
      .max_textures = POCKETJS_EPIC_MAX_TEXTURES,
  };
  state->renderer =
      pocket_render_sifli_epic_create(&renderer_config, pocket_sifli_epic_ops(state->epic));
  if (state->renderer == NULL) {
    rt_kprintf("[PocketJS] pocket_render_sifli_epic_create failed\n");
    return -1;
  }

  /* 3. Display: the panel has its own GRAM, so a framebuffer is free once
   * its transfer completes. With POCKETJS_EPIC_QUEUE the transfer starts
   * behind the frame's rendering. */
  pocket_sifli_display_config display_config = {
      .struct_size = sizeof(display_config),
      .device = "lcd",
      .framebuffers = g_framebuffers,
      .framebuffer_count = FRAMEBUFFER_COUNT,
      .width = POCKET_PROFILE_WIDTH,
      .height = POCKET_PROFILE_HEIGHT,
      .brightness = 100,
      .wait_timeout_ms = 2000,
      .panel_memory = true,
      .epic = state->epic,
  };
  state->display = pocket_sifli_display_create(&display_config);
  if (state->display == NULL) {
    rt_kprintf("[PocketJS] pocket_sifli_display_create failed\n");
    return -1;
  }

  /* 4. CST9220 touch on I2C1 ("touch"). */
  pocket_sifli_touch_config touch_config = {
      .struct_size = sizeof(touch_config),
      .device = "touch",
      .scale = 1,
      .logical_width = POCKET_PROFILE_WIDTH,
      .logical_height = POCKET_PROFILE_HEIGHT,
  };
  state->touch = pocket_sifli_touch_create(&touch_config);
  if (state->touch == NULL) {
    rt_kprintf("[PocketJS] pocket_sifli_touch_create failed\n");
    return -1;
  }

  board_display_rotate_180();

#if defined(POCKETJS_INPUT_KEYS)
  rt_pin_mode(g_keys[0].pin, PIN_MODE_INPUT);
  pocket_sifli_keys_config keys_config = {
      .struct_size = sizeof(keys_config),
      .keys = g_keys,
      .key_count = sizeof(g_keys) / sizeof(g_keys[0]),
      .debounce_ms = 20,
  };
  state->keys = pocket_sifli_keys_create(&keys_config);
  if (state->keys == NULL) {
    rt_kprintf("[PocketJS] pocket_sifli_keys_create failed\n");
    return -1;
  }
#endif

  /* 5. QuickJS guest. Its heap is carved from the shared pocket_host heap. */
  pocket_sifli_guest_config guest_config = {
      .struct_size = sizeof(guest_config),
      .heap_limit = GUEST_HEAP_LIMIT,
      .stack_limit = GUEST_STACK_LIMIT,
      .engine_abi = POCKET_QUICKJS_ENGINE_ABI_SIFLI_QUICKJS_2025_09_13,
  };
  state->guest = pocket_sifli_guest_create(&guest_config);
  if (state->guest == NULL) {
    rt_kprintf("[PocketJS] pocket_sifli_guest_create failed\n");
    return -1;
  }

  /* 6. Runtime. The profile facts come from `pocket host export`. */
  pocket_runtime_config runtime_config = {
      .struct_size = sizeof(runtime_config),
      .host_abi = pocket_profile.host_abi,
      .tick_hz = pocket_profile.tick_hz,
      .heap_limit = RUNTIME_HEAP_LIMIT,
      .frame_buffer_budget = FRAMEBUFFER_COUNT * FRAMEBUFFER_PIXELS * 2u,
      .profile = pocket_profile.facts,
  };
  memcpy(runtime_config.profile_hash, pocket_profile.profile_hash,
         sizeof(runtime_config.profile_hash));
  state->runtime = pocket_runtime_create(&runtime_config);
  if (state->runtime == NULL) {
    rt_kprintf("[PocketJS] pocket_runtime_create failed\n");
    return -1;
  }
  /* Keep decoded package textures resident across boot/home transitions to
   * avoid re-decoding stalls while capping growth. */
  if (pocket_runtime_set_texture_budget(state->runtime, 1024u * 1024u) != POCKET_STATUS_OK) {
    rt_kprintf("[PocketJS] set_texture_budget failed\n");
    return -1;
  }

  const pocket_renderer_id renderer_id =
      pocket_runtime_add_renderer(state->runtime, pocket_render_sifli_epic_vtable(),
                                  state->renderer);
  if (renderer_id == POCKET_RENDERER_INVALID ||
      pocket_runtime_add_display(state->runtime, pocket_sifli_display_vtable(), state->display,
                                 renderer_id) != POCKET_STATUS_OK ||
      pocket_runtime_add_input_source(state->runtime, pocket_sifli_touch_vtable(),
                                      state->touch) != POCKET_STATUS_OK ||
      pocket_runtime_set_package_source(state->runtime, pocket_sifli_package_vtable(),
                                        &g_package) != POCKET_STATUS_OK ||
      pocket_runtime_set_guest(state->runtime, pocket_sifli_guest_vtable(),
                               state->guest) != POCKET_STATUS_OK) {
    rt_kprintf("[PocketJS] runtime registration failed\n");
    return -1;
  }
#if defined(POCKETJS_INPUT_KEYS)
  if (pocket_runtime_add_input_source(state->runtime, pocket_sifli_keys_vtable(),
                                      state->keys) != POCKET_STATUS_OK) {
    rt_kprintf("[PocketJS] key input registration failed\n");
    return -1;
  }
#endif

  const rt_tick_t boot_started = rt_tick_get();
  rt_kprintf("[PocketJS] boot start\n");
  if (pocket_runtime_boot(state->runtime) != POCKET_STATUS_OK) {
    rt_kprintf("[PocketJS] boot failed: %s\n", pocket_sifli_guest_error(state->guest));
    return -1;
  }
  rt_kprintf("[PocketJS] boot done in %u ms\n",
             (unsigned)((rt_tick_get() - boot_started) * 1000u / RT_TICK_PER_SECOND));

  pocket_sifli_guest_gc(state->guest);

  pocket_sifli_heap_stats heap = {0};
  pocket_sifli_heap_stats_get(&heap);
  rt_kprintf("[PocketJS] heap used=%u/%u max=%u\n", (unsigned)heap.used,
             (unsigned)heap.total, (unsigned)heap.max_used);
  return 0;
}

/* The UI runs on a static 128 KiB stack in cached PSRAM1. The stock runner
 * thread allocates 24 KiB from the 148 KiB internal heap, and the showreel's
 * first frame overflows it (STKOF). A PSRAM stack keeps the large frame
 * budgets without competing with the sensor threads for internal SRAM. */
L2_CACHE_NON_RET_BSS_SECT(tickstack) ALIGN(64) static uint8_t g_tick_stack[TICK_STACK_BYTES];
static struct rt_thread g_tick_thread;

static void tick_thread_entry(void *argument) {
  app_state *state = argument;
  if (app_configure(state) != 0) {
    app_release(state);
    rt_kprintf("[PocketJS] startup failed\n");
    return;
  }
  rt_kprintf("[PocketJS] running %ux%u at %u Hz\n", (unsigned)POCKET_PROFILE_WIDTH,
             (unsigned)POCKET_PROFILE_HEIGHT, (unsigned)pocket_profile.tick_hz);

  pocket_runtime_timing timing = {.struct_size = sizeof(timing)};
  uint32_t hz = pocket_profile.tick_hz;
  if (pocket_runtime_get_timing(state->runtime, &timing) == POCKET_STATUS_OK &&
      timing.cadence_hz != 0U)
    hz = timing.cadence_hz;
  rt_tick_t next = rt_tick_get();
  uint32_t tick_rem = 0;
  rt_tick_t log_at = next;
  uint32_t frames = 0, max_ms = 0, max_adv_ms = 0, max_pres_ms = 0;
  uint32_t sum_adv_ms = 0, sum_pres_ms = 0;
  size_t gc_trigger = PROACTIVE_GC_BYTES;
  for (;;) {
    tick_rem += RT_TICK_PER_SECOND;
    const rt_tick_t step = tick_rem / hz;
    tick_rem %= hz;
    next += step;
    const rt_tick_t before_wait = rt_tick_get();
    if ((rt_int32_t)(next - before_wait) > 0)
      rt_thread_delay((rt_uint32_t)(next - before_wait));
    else if ((rt_int32_t)(before_wait - next) > (rt_int32_t)(RT_TICK_PER_SECOND / 20u))
      next = before_wait;
    const rt_tick_t started = rt_tick_get();
    int32_t result = pocket_runtime_advance(state->runtime);
    const rt_tick_t after_adv = rt_tick_get();
    if (result == POCKET_STATUS_OK)
      result = pocket_runtime_present(state->runtime);
    const rt_tick_t after_pres = rt_tick_get();
    const uint32_t adv_ms = (uint32_t)(after_adv - started);
    const uint32_t pres_ms = (uint32_t)(after_pres - after_adv);
    const uint32_t elapsed = adv_ms + pres_ms;
    sum_adv_ms += adv_ms;
    sum_pres_ms += pres_ms;
    if (adv_ms > max_adv_ms)
      max_adv_ms = adv_ms;
    if (pres_ms > max_pres_ms)
      max_pres_ms = pres_ms;
    if (elapsed > max_ms)
      max_ms = elapsed;
    ++frames;
    if (result != POCKET_STATUS_OK) {
      pocket_sifli_heap_stats fail_heap = {0};
      pocket_sifli_heap_stats_get(&fail_heap);
      rt_kprintf("[PocketJS] tick failed: %d guest=%s heap=%uk/%uk\n", (int)result,
                 pocket_sifli_guest_error(state->guest),
                 (unsigned)(fail_heap.used / 1024u), (unsigned)(fail_heap.total / 1024u));
      break;
    }
    pocket_sifli_heap_stats heap_now = {0};
    pocket_sifli_heap_stats_get(&heap_now);
    if (heap_now.used >= gc_trigger) {
      const rt_tick_t gc_started = rt_tick_get();
      pocket_sifli_guest_gc(state->guest);
      const uint32_t gc_ms =
          (uint32_t)((rt_tick_get() - gc_started) * 1000u / RT_TICK_PER_SECOND);
      pocket_sifli_heap_stats heap_after = {0};
      pocket_sifli_heap_stats_get(&heap_after);
      rt_kprintf("[PocketJS] gc %uk->%uk (%ums)\n",
                 (unsigned)(heap_now.used / 1024u),
                 (unsigned)(heap_after.used / 1024u), (unsigned)gc_ms);
      size_t next_trigger = heap_after.used + 256u * 1024u;
      const size_t ceiling =
          heap_after.total > 384u * 1024u ? heap_after.total - 384u * 1024u : heap_after.total;
      if (next_trigger < PROACTIVE_GC_BYTES)
        next_trigger = PROACTIVE_GC_BYTES;
      if (next_trigger > ceiling)
        next_trigger = ceiling;
      gc_trigger = next_trigger;
    }
    const rt_tick_t now = rt_tick_get();
    if ((uint32_t)(now - log_at) * 1000u >= 5000u * RT_TICK_PER_SECOND) {
      const uint32_t elapsed_ms = (uint32_t)((now - log_at) * 1000u / RT_TICK_PER_SECOND);
      pocket_sifli_heap_stats heap = {0};
      pocket_sifli_heap_stats_get(&heap);
      pocket_sifli_epic_profile epic = {.struct_size = sizeof(epic)};
      pocket_sifli_epic_profile_get(state->epic, &epic, true);
      rt_kprintf(
          "[PocketJS] fps=%u max=%ums (adv=%u/%u pres=%u/%u) heap=%uk/%uk epic tx=%u rej=%u sw=%u tex=%u sub=%uk wait=%uk\n",
          elapsed_ms != 0u ? frames * 1000u / elapsed_ms : 0u, (unsigned)max_ms,
          frames != 0u ? (unsigned)(sum_adv_ms / frames) : 0u, (unsigned)max_adv_ms,
          frames != 0u ? (unsigned)(sum_pres_ms / frames) : 0u, (unsigned)max_pres_ms,
          (unsigned)(heap.used / 1024u), (unsigned)(heap.total / 1024u),
          (unsigned)epic.transactions, (unsigned)epic.rejected,
          (unsigned)epic.engine_switches, (unsigned)epic.textures,
          (unsigned)(epic.submit_cycles / 1000u),
          (unsigned)(epic.wait_cycles / 1000u));
      frames = 0;
      max_ms = 0;
      max_adv_ms = 0;
      max_pres_ms = 0;
      sum_adv_ms = 0;
      sum_pres_ms = 0;
      log_at = now;
    }
  }
}

int main(void) {
  static app_state state;
  rt_kprintf("[PocketJS] app=%u bytes epic=%u bytes\n", (unsigned)pocketjs_app_size,
             (unsigned)pocketjs_epic_size);

  /* TCA9555 rails and the LCD reset pulse. The LCD device is opened by
   * pocket_sifli_display_create() after this, so the panel is powered and
   * out of reset before its CO5300 init runs. */
  if (board_power_init() != 0)
    rt_kprintf("[PocketJS] board_power_init failed\n");

  /* Run app_configure (including QuickJS boot) and the tick loop on the
   * 128 KiB PSRAM1 stack so main() only needs an 8 KiB internal SRAM stack.
   * Priority 14 sits below lcd_task (12) and epic (13) so EPIC and LCD QSPI
   * DMA preempt immediately to launch queued hardware work in parallel with
   * CPU mask building and QuickJS advance(). */
  if (rt_thread_init(&g_tick_thread, "pocketjs", tick_thread_entry, &state,
                     g_tick_stack, sizeof(g_tick_stack), 14, 10) != RT_EOK) {
    rt_kprintf("[PocketJS] tick thread init failed\n");
    return -1;
  }
  rt_thread_startup(&g_tick_thread);

  for (;;)
    rt_thread_mdelay(5000);
}
