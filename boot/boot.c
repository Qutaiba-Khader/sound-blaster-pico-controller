// The bootloader: 16 KB at the start of the flash, running from RAM. All decisions are in core/image.c.
#include "flash.h"
#include "hardware/structs/nvic.h"
#include "hardware/structs/scb.h"
#include "hardware/structs/systick.h"
#include "hardware/watchdog.h"
#include "pico/bootrom.h"
#include "pico/stdlib.h"

static void __attribute__((noreturn)) start(uint32_t vectors) {
  const uint32_t *v = (const uint32_t *)vectors;
  systick_hw->csr = 0;
  nvic_hw->icer = 0xffffffff;
  nvic_hw->icpr = 0xffffffff;
  scb_hw->vtor = vectors;
  __asm volatile("msr msp, %0\n bx %1\n" : : "r"(v[0]), "r"(v[1]));
  __builtin_unreachable();
}

int main(void) {
  // An application that never gets going must come back here: it has eight seconds to take the watchdog over.
  watchdog_enable(8000, true);
  if (img_boot(flash_images())) {
    watchdog_update();
    start(XIP_BASE + IMG_APP + IMG_HEADER);
  }
  hw_clear_bits(&watchdog_hw->ctrl, WATCHDOG_CTRL_ENABLE_BITS);
  reset_usb_boot(0, 0);
}
