// The Pico's flash behind the two interfaces of the core.
#pragma once
#include "image.h"
#include "store.h"

const sb_flash *flash_settings(void);
const img_flash *flash_images(void);
