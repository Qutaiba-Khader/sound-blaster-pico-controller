// One loop on one core: USB, Wi-Fi with the web server, and the core. Nothing in it waits.
#include <stdio.h>

#include "flash.h"
#include "hardware/structs/ioqspi.h"
#include "hardware/structs/sio.h"
#include "hardware/sync.h"
#include "hardware/watchdog.h"
#include "net.h"
#include "pico/stdlib.h"
#include "usb.h"
#include "web.h"

#define CRASHES_MAGIC 0x5b0c0000u
enum { CRASHES_SAFE = 3, STABLE_MS = 600000, BUTTON_MS = 5000, LOOP_WATCHDOG_MS = 8000 };

// The recorder lives at the top of the RAM, which neither the bootloader nor the start-up code touches (CMakeLists.txt).
extern uint8_t __recorder_start[];
#define RECORDER ((sb_record *)__recorder_start)
_Static_assert(sizeof(sb_record) <= RECORDER_SIZE, "the recorder does not fit");

static sb_app app;

// The BOOTSEL button pulls the flash's chip select low; it can only be looked at while nothing uses the flash.
static bool __no_inline_not_in_flash_func(button)(void) {
  uint32_t irq = save_and_disable_interrupts();
  hw_write_masked(&ioqspi_hw->io[1].ctrl, GPIO_OVERRIDE_LOW << IO_QSPI_GPIO_QSPI_SS_CTRL_OEOVER_LSB, IO_QSPI_GPIO_QSPI_SS_CTRL_OEOVER_BITS);
  for (volatile int i = 0; i < 1000; i++) {}
  bool pressed = !(sio_hw->gpio_hi_in & 1u << 1);
  hw_write_masked(&ioqspi_hw->io[1].ctrl, GPIO_OVERRIDE_NORMAL << IO_QSPI_GPIO_QSPI_SS_CTRL_OEOVER_LSB, IO_QSPI_GPIO_QSPI_SS_CTRL_OEOVER_BITS);
  restore_interrupts(irq);
  return pressed;
}

static void check_button(uint32_t now) {
  static uint32_t looked_at, since;
  static bool held, done;
  if (now - looked_at < 100) return;
  looked_at = now;
  bool pressed = button();
  if (pressed && !held) since = now, done = false;
  held = pressed;
  if (!held || done || now - since < BUTTON_MS) return;
  done = true;
  wifi_button(&app.wifi, now);
}

// Slow = hotspot, fast = joining, two short flashes = online but no card, steady = all is well.
static void led(uint32_t now) {
  static int shown = -1;
  bool on;
  if (app.wifi.state == WIFI_JOINING) on = now / 125 & 1;
  else if (app.wifi.ap_on) on = now / 700 & 1;
  else if (app.ctl.state != CARD_READY && app.ctl.state != CARD_SWITCHING && app.ctl.state != CARD_STARTING) on = now % 2000 < 100 || (now % 2000 >= 250 && now % 2000 < 350);
  else on = true;
  if (on == shown) return;
  shown = on;
  net_led(on);
}

static void restart(void) {
  watchdog_hw->scratch[0] = CRASHES_MAGIC;  // asked for: not a crash
  watchdog_hw->scratch[1] = 0;
  watchdog_reboot(0, 0, 0);
  while (true) tight_loop_contents();
}

int main(void) {
  watchdog_enable(LOOP_WATCHDOG_MS, true);
  stdio_init_all();
  printf("\nsound-blaster-pico-controller %s\n", FIRMWARE_VERSION);

  uint32_t crashes = (watchdog_hw->scratch[0] & 0xffff0000u) == CRASHES_MAGIC ? watchdog_hw->scratch[0] & 0xffff : 0;
  bool warm = (watchdog_hw->scratch[0] & 0xffff0000u) == CRASHES_MAGIC;
  if (warm && watchdog_hw->scratch[1] == CRASHES_MAGIC) crashes++;  // it was running and nobody asked for this start
  watchdog_hw->scratch[0] = CRASHES_MAGIC | (crashes & 0xffff);
  watchdog_hw->scratch[1] = CRASHES_MAGIC;

  rec_init(RECORDER, warm);
  uint32_t now = to_ms_since_boot(get_absolute_time());
  rec_note(RECORDER, now, "start, firmware " FIRMWARE_VERSION);
  app_init(&app, usb_port(), flash_settings(), flash_images(), RECORDER, now);
  app.build = FIRMWARE_VERSION;
  app.safe = crashes >= CRASHES_SAFE;

  // The page first: it must work whatever the card does.
  if (!net_start(&app) || !web_start(&app)) {
    printf("the radio does not start\n");
    while (true) tight_loop_contents();  // the watchdog starts us again
  }
  if (app.safe) rec_note(RECORDER, now, "three crashes in a row: USB stays off");
  else usb_start(&app);

  while (true) {
    now = to_ms_since_boot(get_absolute_time());
    watchdog_update();
    if (!app.safe) usb_poll(now);
    net_poll(now);
    app_tick(&app, now);
    check_button(now);
    led(now);
    if (now > STABLE_MS && !app.safe) watchdog_hw->scratch[0] = CRASHES_MAGIC;
    if (app.restart && (int32_t)(now - app.restart_at) >= 0) restart();
  }
}
