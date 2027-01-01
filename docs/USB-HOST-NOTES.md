# USB host notes: Pico W (RP2040) + TinyUSB as host for a Sound Blaster

Study notes, written before the firmware. Nothing here was run on hardware.

Sources and how to read the references:

- `tusb/…` = TinyUSB source tree, version **0.22.0** (`tusb/src/tusb_option.h:13-15`), checkout of
  2027-01-01. Paths are relative to the TinyUSB repository root; `file:line` refers to that checkout.
- `sdk/…` = pico-sdk 2.1.1 (`src/rp2_common/...`), the version studied; the firmware is built with 2.3.1.
  The SDK bundles an older TinyUSB; everything below needs 0.22.0 or later, so the build must set `PICO_TINYUSB_PATH` to a newer tree
  (`sdk/src/rp2_common/tinyusb/CMakeLists.txt:1-8`).
- G8 facts come from `PROTOCOL.md` in this folder.

Each statement is marked **[source]** (read in the code), **[inferred]** (follows from the code but
was not observed), or **[unknown]**.

---

## 1. Will the HID host open the control interface, and what goes on the wire?

### 1.1 Opening an IN-only vendor HID interface

- The HID host driver claims every interface whose class is HID. It does not look at subclass or
  protocol. **[source]** `tusb/src/class/hid/hid_host.c:501-506`
- The interface needs a free slot in the driver's table of `CFG_TUH_HID` entries. With no free slot the
  open fails and the interface is simply left without a driver; enumeration continues.
  **[source]** `hid_host.c:538-539`, `tusb/src/host/usbh.c:2736-2803`
- The G8 exposes two HID interfaces (consumer control and the vendor channel). The consumer-control
  interface comes first in the descriptor, so it takes instance 0 and the vendor channel instance 1.
  `CFG_TUH_HID` must therefore be **at least 2**; use 4 to leave room for other models and a hub.
  **[inferred]** from the slot logic above.
- An interface without an OUT endpoint is accepted: `ep_out` stays 0 and only `tuh_hid_send_report()`
  is refused. **[source]** `hid_host.c:415-417`, `551-557`
- The IN endpoint is opened only when its `wMaxPacketSize` is not larger than
  `CFG_TUH_HID_EPIN_BUFSIZE` (default 64). The G8's 64-byte endpoint fits exactly. A model with a
  larger IN endpoint would be mounted *without* an IN pipe (no replies). **[source]** `hid_host.c:551-557`,
  `tusb/src/class/hid/hid_host.h:21-22`
- For protocol "none" the driver sends SET_IDLE(0) (result ignored), does **not** send SET_PROTOCOL,
  then reads the HID report descriptor into the shared enumeration buffer if it fits
  (`report_desc_len <= CFG_TUH_ENUMERATION_BUFSIZE`), then calls
  `tuh_hid_mount_cb(daddr, idx, desc, len)`; `desc` is NULL if the read failed or did not fit.
  **[source]** `hid_host.c:597-695`
- `tuh_hid_itf_get_info()` returns the interface number for an instance. **[source]** `hid_host.c:159-179`

**Design consequence.** Do not pick the control channel by interface number or instance index. Pick the
HID instance whose report descriptor starts with a vendor usage page (`06 01 FF` on the G8) and whose
input report is 64 bytes, then ask TinyUSB for its interface number and use that as `wIndex`. On the G8
at high speed that number is 4; on the Pico (full speed) the device may present a different descriptor
set, see section 7.

### 1.2 `tuh_hid_set_report()` byte for byte

`tuh_hid_set_report(daddr, idx, report_id = 0, report_type = 2 (output), buf, 64)` builds:

| field | value | where |
|---|---|---|
| bmRequestType | 0x21 (host to device, class, interface) | `hid_host.c:312-339` |
| bRequest | 0x09 SET_REPORT | same |
| wValue | `(report_type << 8) | report_id` = 0x0200 | same |
| wIndex | interface number of that instance | same |
| wLength | 64 | same |

That is exactly the transfer the three G8 projects send. **[source]**

Two properties matter:

1. The data pointer is **not copied**. The buffer must stay valid and unchanged until the completion
   callback runs. **[source]** `hid_host.c:312-339`, `usbh.c:1153-1209`
2. Completion arrives in `tuh_hid_set_report_complete_cb(daddr, idx, report_id, report_type, len)`
   with `len == wLength` on success and `len == 0` for *every* failure. STALL, bus failure and timeout
   cannot be told apart. **[source]** `hid_host.c:299-310`

**Design consequence.** Send the SET_REPORT with `tuh_control_xfer()` and an own callback instead of
`tuh_hid_set_report()`. The setup packet is the same five fields; the callback then sees
`XFER_RESULT_SUCCESS / FAILED / STALLED / TIMEOUT`. A STALL on this device is a meaningful signal
(the G8 has been seen stalling every write after a bad command, until power was removed; see
`PROTOCOL.md` "Dangerous frames"), so it must be visible in the log.

### 1.3 Replies

- IN reports are not requested automatically. The application calls `tuh_hid_receive_report()` once in
  the mount callback and again from every `tuh_hid_report_received_cb()`. **[source]** `hid_host.c:381-395`, `471`
- On a failed IN transfer `tuh_hid_report_failed_cb()` is called; the default implementation re-arms
  unless the result was STALLED or ABORTED. **[source]** `hid_host.c:69-78` (new in 0.22.0,
  `tusb/docs/changelog/0.22.0.md:54`)
- On RP2040 an interrupt IN endpoint is polled in software on the single shared hardware endpoint
  ("EPX") every `bInterval` frames; a NAK simply means "nothing now". **[source]**
  `tusb/src/portable/raspberrypi/rp2040/hcd_rp2040.c:909-936`, `1338-1352`
- A control transfer and the interrupt poll share EPX and are time-sliced at frame boundaries.
  A reply therefore arrives one or more milliseconds after the command, never "immediately".
  **[source]** `hcd_rp2040.c:1353-1395`

### 1.4 Completion, STALL, and a transfer that never completes

- Only one control transfer runs at a time for the whole host. Every request is queued and started by
  the host task. The queue holds `CFG_TUH_CONTROL_PENDING_QUEUE_SZ` entries (2 without hub support,
  4 with). `tuh_control_xfer()` returns false when the device is not connected or the queue is full.
  **[source]** `usbh.c:24-29`, `1153-1263`; `tusb/src/host/usbh.h:285-292`
- STALL ends the transfer with `XFER_RESULT_STALLED`. **[source]** `usbh.c:1265-1356`
- A failed stage is **retried up to 3 times from the SETUP stage** before `XFER_RESULT_FAILED` is
  reported (`USBH_CONTROL_RETRY_MAX`). **[source]** `usbh.c:41`, `1285-1294`.
  A command can therefore reach the device more than once. Every G8 command sets an absolute value, so
  a repeat is harmless; a future "toggle" style command would not be.
- There is a watchdog: a control transfer older than `CFG_TUH_CONTROL_TIMEOUT_MS` (default **5000 ms**)
  is aborted and completed with `XFER_RESULT_TIMEOUT`. It is evaluated inside the host task, so it only
  works while `tuh_task()` keeps being called. **[source]** `tusb/src/tusb_option.h:859-864`,
  `usbh.c:1001-1024`, `1466-1478` (new in 0.22.0, `changelog/0.22.0.md:53`, `152`)
- On RP2040 the controller reports "no answer" as RX timeout; three in a row fail the transfer.
  **[source]** `hcd_rp2040.c:975-1004`

**Design consequence.** Set `CFG_TUH_CONTROL_TIMEOUT_MS` to about 1000 for this product (a healthy G8
answers in milliseconds). Keep one command in flight, with its own buffer, and advance a queue from the
completion callback. Do not rely on the TinyUSB pending queue for depth.

---

## 2. Sizes

| setting | default | needed | what happens when too small |
|---|---|---|---|
| `CFG_TUH_ENUMERATION_BUFSIZE` | 256 (`tusb_option.h:849-850`) | see below | **Enumeration fails.** The stack logs "Configuration wTotalLength … exceeds CFG_TUH_ENUMERATION_BUFSIZE" and gives up on the device (`usbh.c:2621-2627`). The HID report descriptor is also read into this buffer (`hid_host.c:597-683`). |
| `CFG_TUH_HID` | 0 (`tusb_option.h:1015`) | 4 | Extra HID interfaces get no driver; the control channel may be the one left out (`hid_host.c:538-539`). |
| `CFG_TUH_HID_EPIN_BUFSIZE` | 64 (`hid_host.h:21-22`) | 64 | IN endpoint not opened, no replies (`hid_host.c:551-557`). |
| `CFG_TUH_INTERFACE_MAX` | 8 (`usbh.c:36-37`) | 16 | An interface number at or above the limit makes driver binding fail and the whole enumeration fails (`tusb/src/tusb.c:323-348`). |
| `CFG_TUH_ENDPOINT_MAX` | 16 (`tusb/src/host/hcd.h:25-26`) | 16 | Same failure for an endpoint number at or above the limit. |
| `CFG_TUH_DEVICE_MAX` | 1 (`tusb_option.h:845-846`) | 1 (2 with hub) | Second device not enumerated. |
| `CFG_TUH_HUB` | 0 (`tusb_option.h:929-930`) | 1 recommended | A hub between Pico and device is ignored; nothing behind it appears. |
| `CFG_TUH_CONTROL_TIMEOUT_MS` | 5000 | 1000 | n/a |
| `CFG_TUH_ENUM_ATTEMPT_MAX` | 2 (`tusb_option.h:867-871`) | 2 | n/a |
| RP2040 endpoint pool | `USB_MAX_ENDPOINTS` = 16 (`hcd_rp2040.c:43`) | fixed | `hcd_edpt_open` fails its assertion when the pool is empty (`hcd_rp2040.c:1257-1266`). |

**Enumeration buffer.** A Linux capture tool has been seen requesting 617 bytes of configuration
descriptor from a G8 at high speed (GPL project notes, `HANDOFF.md:687-688`), so the UAC2 configuration
is plausibly 617 bytes. **[inferred]** The full-speed configuration is unknown. Use **1024** and keep the
value a multiple of 64 (`usbh.c:273-274`). The RP2040 has 264 kB of RAM; 1 kB is nothing.

The weak hook `tuh_enum_descriptor_configuration_cb(daddr, cfg_index, desc)` receives the complete
configuration descriptor before drivers are bound (`usbh.c:67`, `2655`). Use it to log `wTotalLength`
and a hex dump; it is the cheapest way to learn what the device really presents to a full-speed host.
When the descriptor is too large the hook is never reached, so the "exceeds" condition must also be
visible: build with `CFG_TUSB_DEBUG >= 1` during bring-up, or log "attached but not mounted after 3 s".

`TU_ASSERT` failures do not halt on a Cortex-M0+ (`tusb/src/common/tusb_verify.h:58-77`); the function
just returns false. A silent "nothing happens" is the normal failure shape, hence the logging above.

---

## 3. Connect, disconnect, re-enumeration

### 3.1 What the stack does

- Attach and detach are raised from the controller interrupt (`HOST_CONN_DIS`) and handled in the host
  task. **[source]** `hcd_rp2040.c:952-966`
- After attach: 150 ms debounce, port reset step (see 3.3), 50 ms recovery, then descriptors, address,
  configuration. **[source]** `usbh.c:2146-2160`, `2222-2345`
- A failed enumeration request is sent again after 100 ms, up to 3 tries; then the attempt is restarted
  (`CFG_TUH_ENUM_ATTEMPT_MAX`); then the root port is re-posted up to 3 times
  (`USBH_ENUM_ROOT_RETRY_MAX`). After that the stack gives up until the next attach event.
  **[source]** `usbh.c:42`, `2156-2160`, `2953-2980`
- On detach every open endpoint of the device is closed, pending control transfers fail first, then
  `tuh_hid_umount_cb()` and `tuh_umount_cb()` run. **[source]** `usbh.c:2016-2040`, `2094-2108`;
  `hid_host.c:485-496`; `changelog/0.22.0.md:154`
- A device that stalls SET_CONFIGURATION is re-enumerated. **[source]** `usbh.c:2391-2397`

### 3.2 The cases asked about

| case | expected behaviour | basis |
|---|---|---|
| Unplug | Detach interrupt, unmount callbacks, all state dropped. Firmware must forget the instance, fail the command in flight, and mark device state "unknown". | source, above |
| Re-enumeration 0.1 to 0.6 s after a Direct Mode command | Looks like unplug + plug. The command's ACK usually arrives first. Reports may be cut off. New mount about 1 to 1.5 s later; instance index and device address may differ. Never keep `daddr`/`idx` across a mount. | `PROTOCOL.md`; stack behaviour from source |
| Device already attached when the Pico starts | The controller's line-state machine sees the pull-up after `hcd_init`, waits 100 ms, resets the bus for 50 ms and raises the connect interrupt. | comment with measurements, `hcd_rp2040.c:1182-1190` |
| Device powered later than the Pico | Same path, starting when the pull-up appears. | same |
| Hub in between | Works only with `CFG_TUH_HUB 1` and `CFG_TUH_DEVICE_MAX >= 2`. Hub support received many fixes in 0.22.0 (`changelog/0.22.0.md:153`). Through a hub the G8 still runs at full speed, because the Pico port is full speed. | source; speed is an inference |
| VBUS | The Pico does not switch VBUS. `hcd_init` forces "VBUS present" (`hcd_rp2040.c:1133-1134`). In this product 5 V comes from the charger on the VBUS pin, so the G8 is powered whenever the charger is, independent of the firmware. The firmware cannot power-cycle the G8. | source + wiring |

In this wiring the G8 and the Pico share one supply, so "device attached at power-up" is the normal
case and must be the first thing tested on hardware.

### 3.3 Port reset on RP2040 is a no-op

`hcd_port_reset()` and `hcd_port_reset_end()` are empty on RP2040. The controller resets the bus by
itself on attach; a reset of a device that is already attached is not implemented (marked TODO in the
source, with the reason: the known method drops the connection for about 150 ms).
**[source]** `hcd_rp2040.c:1182-1194`

Consequences:

- `tuh_rhport_reset_bus()` (`usbh.c:585-593`) only calls those two functions, so on RP2040 it does
  **nothing on the wire**. Do not build recovery on it.
- The stack's own enumeration retries re-send requests but cannot reset the device either.

### 3.4 Recovery that can be relied on

Ordered from mild to strong:

1. **Wait.** After a Direct Mode command, or after any unmount, allow up to 5 s for a new mount before
   doing anything.
2. **Re-initialise the host controller:** `tuh_deinit(0)` followed by `tuh_init(0)`.
   `tuh_deinit` removes all devices first (their unmount callbacks run), disables the interrupt, and
   `hcd_deinit` puts the USB controller block through a hardware reset. **[source]** `usbh.c:743-768`,
   `hcd_rp2040.c:1162-1180`. It must not be called from inside a TinyUSB callback: it checks
   `task_depth == 0` and returns false otherwise (`usbh.c:745`). Call it from the main loop.
   After `tuh_init` the line-state machine runs again and resets the bus, as at power-up.
   **[inferred]**: the source supports each step, and 0.22.0 lists "remove devices before hcd_deinit"
   and "fix No spinlocks are available on re-init" as fixes (`changelog/0.22.0.md:155`, `225`), but
   nobody has shown this sequence against a G8. Treat it as the planned recovery and verify on hardware.
3. **Watchdog reboot** of the Pico when step 2 does not produce a mount within, say, 10 s, limited to a
   few tries with back-off. The G8 keeps its settings, so a reboot costs only the Wi-Fi reconnect.
4. **Power removal.** Some G8 fault states were only cleared by removing power for 15 to 30 s
   (`PROTOCOL.md`). The firmware cannot do that; the web page must say so ("unplug the charger for
   30 seconds") when steps 2 and 3 fail or when every write stalls.

Triggers for step 2: attach seen but no mount within 3 s; three command timeouts in a row; an unmount
that is not followed by a mount within 5 s while the connect status bit
(`hcd_port_connect_status`, `hcd_rp2040.c:1196-1199`) still reads connected.

### 3.5 Known RP2040 host problems and their state in 0.22.0

| problem | state |
|---|---|
| RP2040-E4: host writes buffer status to the wrong half in single-buffered mode | Worked around in the port (`rp2040_usb.h:32-33`, `rp2040_usb.c:356-362`, `hcd_rp2040.c:646`). |
| RP2040-E2 / E5 / E15 | Device-mode errata; not relevant to a host-only build (`rp2040_usb.h:29-45`). |
| Hardware interrupt-endpoint poller corrupts transfers on the shared endpoint | Avoided: the port polls interrupt endpoints in software on EPX (`hcd_rp2040.c` header comment and `909-936`). |
| No "stop on NAK" on RP2040 (exists on RP2350) | Replaced by a round-robin switch at start of frame (`hcd_rp2040.c:837-905`). A control transfer that the device NAKs for long shares the bus with the interrupt poll in 1 ms slices. |
| SET_REPORT data stage sent with the wrong data toggle (device disconnects) | Fixed: the data stage always starts with DATA1 (`hcd_rp2040.c:1353-1364`). The source comment describes the failure without this fix; which older releases had it was not checked. Do not use the SDK's bundled 0.18.0 without testing exactly this transfer. |
| RX timeout storms, data-sequence errors leading to a panic | Now retried and failed cleanly (`hcd_rp2040.c:975-1004`, `1024-1060`). |
| Endpoint abort and close races | Reworked in 0.22.0 (`changelog/0.22.0.md:224`). |
| No host suspend/resume | Not implemented (`hcd_rp2040.c:1152`). Not needed here. |
| Remaining `panic()` calls in shared buffer code | `rp2040_usb.c:109`, `127` ("buf_ctrl already available"). A panic halts the Pico; the hardware watchdog must be armed so that it reboots. |

The host side of this port was largely rewritten between 0.18 and 0.22. That is good for correctness
and also means little field history for the new code. **[inferred]** Budget time for a soak test:
1000 commands, 50 Direct Mode toggles, 20 unplug/replug cycles, with Wi-Fi traffic running.

A web search found no public bug report that concerns this device with this host. **[unknown]**

---

## 4. Contexts: who may call what

- All TinyUSB host API calls and all its callbacks belong to **one context: the one that calls
  `tuh_task()`**. Callbacks (`tuh_hid_*_cb`, control completion, mount/unmount) run inside `tuh_task()`.
  **[source]** `tusb/docs/reference/concurrency.rst:16-30`
- The USB interrupt handler is installed on the core that calls `tuh_init()`
  (`irq_add_shared_handler`, `hcd_rp2040.c:1139-1140`). Call `tuh_init()` and `tuh_task()` on the same
  core. **[inferred]**
- The pico OSAL protects the event queue with a critical section, so the interrupt and the task are
  safe against each other (`tusb/src/osal/osal_pico.h:124-161`). That does not make the *API* callable
  from a second core or from an lwIP callback running in interrupt context: the class driver state is
  not locked.
- Blocking (synchronous) control calls must not be made from a TinyUSB callback (`usbh.h:263-292`).
  Use the asynchronous form everywhere.

**Rule for this firmware.** The HTTP side never calls TinyUSB. It puts a request (for example
"apply profile 3") into a small queue owned by the control module and reads state from a snapshot.
Only the USB module, running in the main loop next to `tuh_task()`, talks to TinyUSB.

### 4.1 Wi-Fi (cyw43) and lwIP next to the USB host

What the Wi-Fi driver uses on a Pico W **[source]**, pico-sdk 2.1.1:

| resource | use | reference |
|---|---|---|
| one PIO state machine | SPI to the radio chip | `sdk/src/rp2_common/pico_cyw43_driver/cyw43_bus_pio_spi.c:119` |
| two DMA channels, claimed dynamically | SPI data | same file `:153-155` |
| GPIO interrupt (`IO_IRQ_BANK0`) on the host-wake pin | radio events | `sdk/src/rp2_common/pico_cyw43_driver/cyw43_driver.c:36-58` |
| an alarm and a low-priority software interrupt | background work (threadsafe-background mode only) | `sdk/src/rp2_common/pico_async_context/async_context_threadsafe_background.c` |

The native USB host uses the USB controller, its own interrupt (`USBCTRL_IRQ`) and no PIO, no DMA.
There is **no hardware overlap**. (PIO-USB would overlap; this product uses the native port.)

What does interact:

- **Time.** Each SPI exchange with the radio waits for DMA to finish
  (`cyw43_bus_pio_spi.c:280-281`, `312`). In poll mode that wait happens in the main loop and delays
  `tuh_task()`; in threadsafe-background mode it happens in a low-priority interrupt and delays the
  main loop the same way. The USB timing-critical part (start-of-frame service, interrupt polling,
  transfer completion) lives in the USB interrupt (`hcd_rp2040.c:909-1121`) and is not affected as long
  as the USB interrupt is not held off. USB events just get processed a little later. **[inferred]**
- **Interrupt-off periods.** Writing to flash (saving profiles or Wi-Fi settings) runs with interrupts
  disabled for the duration of a sector erase (tens of milliseconds, worst case a few hundred). During
  that time no interrupt endpoint is polled and no transfer is started. Do flash writes only when no
  command is in flight, and never between a command and its expected reply. **[inferred]**
- **Core assignment.** The cyw43 interrupt must stay on the core that owns its context
  (`cyw43_driver.c:54`, `109`). Simplest correct layout: everything on core 0, one loop:
  `tuh_task_ext(0, false)`; control state machine; `cyw43_arch_poll()` (poll mode). Core 1 stays free
  for the later audio work.
- **Recommended mode:** `pico_cyw43_arch_lwip_poll`. With it lwIP callbacks (the HTTP server) run in the
  main loop, in the same context as the control module, so the queue between them needs no lock.
  With threadsafe-background they run in interrupt context and must only touch the queue under
  `cyw43_arch_lwip_begin/end` or an interrupt-safe queue.
- **Loop latency budget.** Keep every main-loop pass below about 5 ms. `tuh_task` must run often enough
  for the control watchdog (section 1.4) and to re-arm the IN endpoint before the device's next report
  (the G8 sends a status dump every 1.5 to 2.5 s and a burst of three frames plus a dump after
  enumeration).

---

## 5. Later: USB audio OUT (UAC1, isochronous, full speed)

State today:

- TinyUSB 0.22.0 has a **USB Audio host class** (`CFG_TUH_AUDIO`, `tuh_audio_*`), new in this release.
  It supports UAC1 by default and UAC2 when enabled with `CFG_TUH_AUDIO_PROTOCOLS`.
  **[source]** `tusb/src/class/audio/audio_host.h:17-31`, `changelog/0.22.0.md:52`
- Playback is paced by the completion of each isochronous OUT transfer, which submits the next one;
  the application writes PCM into a FIFO with `tuh_audio_write()`.
  **[source]** `tusb/src/class/audio/audio_host.c:78-100`
- Limits that matter for a G8: UAC2 support covers a directly connected clock source only; clock
  selectors are not handled (`tusb/examples/host/audio_host/README.md`, "Limitations"). The G8's UAC2
  topology uses a clock selector (that selector is how Direct Mode shows up, see `PROTOCOL.md`).
  Whether the G8 offers UAC1 at full speed is **[unknown]**.
- RP2040 native host and isochronous: the port has **no dedicated isochronous code path**. The transfer
  type from the endpoint descriptor is written into the shared endpoint's control register
  (`hcd_rp2040.c:222-238`, `1274`) and the transfer is started like any other EPX transfer
  (`hcd_rp2040.c:1353-1395`). There is no per-frame scheduling in the driver. The example's build list
  names the RP2040 family (`tusb/examples/host/audio_host/only.txt`, entry `mcu:RP2040`), so it builds;
  the hardware-in-the-loop notes list the Pico W only as "native host" without naming audio
  (`tusb/docs/reference/hil_boards.md:25-27`). The 0.22.0 release notes mention isochronous host support
  explicitly only for another controller family (`changelog/0.22.0.md:65`).
  **Conclusion: isochronous OUT on the RP2040 native host is compiled in but unproven. [inferred]**
- Structural concern: one shared hardware endpoint carries control transfers, the software-polled
  interrupt endpoint and, later, one isochronous packet every millisecond. A control transfer that is
  being NAKed holds EPX until the next start-of-frame switch. Audio glitches while commands are sent
  are likely unless measured otherwise. **[inferred]**
- Data rate is fine for full speed: 48 kHz, 16-bit stereo is 192 bytes per frame; 24-bit is 288 bytes.

**Module boundary to set up now** so audio can be added without touching control code:

1. `usb_host` (owner of TinyUSB): init/deinit/recovery, mount and unmount, descriptor logging. It is
   the only module that calls `tuh_task()` and the only one that knows device addresses.
2. `sb_transport`: "send one 64-byte frame, get completion; deliver received 64-byte frames". It holds
   the control-interface binding (device address, HID instance, interface number) given to it by
   `usb_host` on mount and cleared on unmount. Pure data in and out; no Sound Blaster knowledge.
3. `sb_protocol` + device profile table: builds and parses frames, knows parameters. No TinyUSB
   includes; this is the part the host-side simulator tests.
4. `sb_control`: command queue, ACK matching, retries, state snapshot, Direct Mode re-enumeration
   handling, profiles.
5. Later `usb_audio`: registers with `usb_host` for the audio interfaces of the same device and owns
   only streaming endpoints and the audio class requests for its own interface.

Rules that keep the boundary intact:

- Interface claiming is per interface. HID interfaces go to the HID driver, audio interfaces to nothing
  today (no driver, harmless) and to the audio driver later.
- **Single control pipe.** Endpoint 0 is shared by both modules and TinyUSB runs one control transfer at
  a time for the whole host. `sb_control` must already tolerate its command waiting behind someone
  else's request (a deadline per command, not an assumption of immediate start).
- **The control module never writes audio-class controls** (volume, clock, selectors), and the future
  audio module never writes vendor HID reports. On the G8 a host that rewrites the clock or input
  selectors knocks the device out of Direct Mode and into a restart loop (`PROTOCOL.md`).
- Enabling `CFG_TUH_AUDIO` later will make the audio driver issue its own requests at mount time
  (it reads volume ranges and, when a stream starts, sets sample rate and the streaming interface).
  That changes mount timing; `sb_control` must key everything on "HID instance mounted", not on
  `tuh_mount_cb` timing.
- Core 1 is reserved for producing audio samples; USB calls stay on core 0.

---

## 6. Power and ports on the G8

From the vendor's quick start guide (model SB1900), in short:

- The unit is USB bus powered, 5 V / 1 A.
- **USB-1 also serves as the power input.** The guide says that when USB-1 is connected to a power
  adapter, USB-2 should be used for audio.
- USB-1 is described for PC/Mac/consoles, USB-2 for consoles/mobile. With two hosts, USB-1 carries
  "game" audio and USB-2 "voice chat" audio.

The wiring ([WIRING.md](WIRING.md)) feeds 5 V from a charger into the Pico's VBUS pin and connects the Pico's USB port to USB-1
through an OTG adapter, so USB-1 carries power and data together, as on a PC. Budget: G8 up to 1 A plus
the Pico W (about 0.1 A with Wi-Fi active); use a 2 A charger and short cables. The Pico W's own VBUS
path has no current limiting and no protection beyond a diode toward VSYS; the G8 current does not pass
through that diode in this wiring (VBUS pin to the USB connector directly). **[source]** the
Pico W datasheet: in USB host mode the board must get 5 V on its VBUS pin.

## 7. What is known about the G8's USB-2 port and about full-speed operation

**USB-2 port: nothing is public.** None of the three open G8 control projects contains a descriptor dump
of USB-2, all three tell the user to connect USB-1, and a web search (January 2027) found no `lsusb`
output, USB id, or description for it. The Linux sound-card name of the USB-1 function ends in "USB-1",
which suggests USB-2 is a second, separately named USB function. Whether it has the vendor HID
interface, which USB id it uses, and whether it is UAC1 or UAC2 are all **[unknown]**.

**Full speed: also unknown.** On a PC the G8 enumerates at high speed and presents a UAC2 audio
function. The Pico's native port is full speed only. A UAC2 device may present a different, smaller
descriptor set at full speed (different interface numbers, possibly UAC1 audio, possibly other packet
sizes), or the same layout. No source shows which. The vendor control interface is low-bandwidth HID and
has no technical reason to disappear, but that is a guess.

Therefore the first firmware milestone is a **descriptor logger**, and the log must contain, per attach:

1. Speed reported by the port; device descriptor (USB version, VID, PID, device release number,
   number of configurations, EP0 size).
2. Manufacturer, product and **length only** of the serial string (do not store or publish the serial).
3. The full configuration descriptor as hex, with `wTotalLength`, plus the "other speed configuration"
   descriptor and the device qualifier if the device returns them (one extra request each; a STALL is a
   valid answer and is logged as such).
4. Per interface: number, alternate setting, class/subclass/protocol, endpoints with address, type,
   `wMaxPacketSize`, `bInterval`.
5. Per HID interface: the complete report descriptor as hex.
6. Which interfaces TinyUSB bound and which it skipped; the chosen control interface and why.
7. Every unsolicited frame received in the first 5 s after mount, with timestamps.
8. Result of the first harmless query (firmware version) with its round-trip time.
9. Every attach, detach, mount, unmount, enumeration failure, control timeout and STALL, with a
   millisecond timestamp.

The log goes to UART and to a ring buffer that the HTTP page can download, because no PC is attached to
the Pico's USB port in this product. The same logger, pointed at USB-2 or at another Sound Blaster
model, produces the data needed for a new device profile.
