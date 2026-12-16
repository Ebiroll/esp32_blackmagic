# Blackmagic Probe for ARM running on esp32 hardware

Based on the ESP8266 Black Magic port, with SWD and JTAG support.

It provides a wifi based, debug probe for ARM i.e. ST32L1 cortex processors
https://github.com/markrages/blackmagic/tree/a1d5386ce43189f0ac23300bea9b4d9f26869ffb/src/platforms/esp8266


# Changes
 I merged JTAG support for riscv-esp32c3 however this is not tested.



 If you connect an STM32 board and put it in boot mode, then you might be able to query some information 
 with uart_scan.

 You need to connect the UART pins


# Merges latest from black magic main repo
Dec 2026, upstream https://codeberg.org/blackmagic-debug/blackmagic v2.1.0-51-g235d2c34,
with the ESP32-C3 target from the upstream `feature/esp32-c3-support` branch merged in.

The upstream sources are laid out as an ESP-IDF component:

| upstream                                         | here           |
|--------------------------------------------------|----------------|
| `src/*.c`, `src/include/*.h`                     | `main/`        |
| `src/platforms/common/{jtagtap,swdptap}.c, swo.h`| `main/`        |
| `src/target/**`                                  | `main/target/` |

Upstream files are copied unmodified. Everything ESP32 specific is in
`main/main.c`, `main/platform.[ch]`, `main/gdb_if.c`, `main/swo_uart.c`,
`main/usb.h`, `main/version.h` and `main/stm32flash/`.

To merge a newer upstream version
```
git clone https://codeberg.org/blackmagic-debug/blackmagic.git /tmp/blackmagic
git -C /tmp/blackmagic merge origin/feature/esp32-c3-support   # until it is on main
scripts/sync_upstream.sh /tmp/blackmagic
```

Changes to upstream files are kept in `patches/` and applied by the script. When a patch no
longer applies, check whether upstream has the change now and delete the patch.

RTT is not enabled, it needs a platform backend (`rtt_if.h`) that this port does not have yet.

`sdkconfig.defaults` builds with `-Os` and the "single app large" partition table.
If you have an old `sdkconfig.*` file, delete it so these defaults are picked up.

# Platform IO
The latest changes are tested with ESP32-C3

I also managed to build with an esp32-S3

Then I had to preform a workaround, by setting board to
board = esp32s3-qio

If you have problems, Use Platform, Run Menuconfig
Here you can change settings,
Component config → ESP System Settings ,  Initialize Task Watchdog Timer on startup
Dsiable the watchdog or find a way to prevent it from triggereing.

# Building

With ESP-IDF 5.5 (see https://docs.espressif.com/projects/esp-idf/en/latest/esp32c3/get-started/)
```
idf.py set-target esp32c3     # or esp32s3
idf.py menuconfig             # optional, "Black Magic Probe" menu
idf.py build flash monitor
```
or with PlatformIO, `pio run -e esp32-c3-devkitm-1 -t upload`.

Every push builds the firmware with GitHub Actions (`.github/workflows/build.yml`).
The firmware is attached to the run as artifacts (`firmware-esp32c3`, `firmware-esp32s3`,
`firmware-platformio-esp32c3`). Pushing a tag starting with `v` also publishes the files
as a GitHub release. The `-merged.bin` file is a complete image:
```
esptool.py --chip esp32c3 write_flash 0x0 blackmagic-esp32c3-merged.bin
```

# Flashing

Every build has a `merged.bin`: bootloader, partition table and firmware in one file,
written at offset `0x0`.

* GitHub: Actions run -> artifact `firmware-esp32c3-devkitc-02` (or `-devkitm-1`, `-esp32s3`),
  or a release. File `blackmagic-<board>-merged.bin`.
* PlatformIO: `.pio/build/<env>/firmware-merged.bin`

## From a Chromebook

Chrome can talk to the board's USB serial port directly, nothing to install:

1. Connect the board's USB port (on the DevKitC-02 the micro-USB next to the CP210x chip).
2. Open https://espressif.github.io/esptool-js/ in Chrome, baud rate 460800, click **Connect**
   and pick the board's serial port. If it doesn't connect, hold **Boot**, press **Reset**,
   release **Boot** and try again.
3. Flash address `0x0`, choose `blackmagic-<board>-merged.bin`, click **Program**.
4. Press **Reset**. For the WiFi questions, use the **Console** part of the same page
   (115200 baud), or https://googlechromelabs.github.io/serial-terminal/

Alternatively in the Linux container (Settings -> Developers -> Linux, then share the USB device
with Linux): `pip install esptool` and
`esptool.py --chip esp32c3 write_flash 0x0 blackmagic-esp32c3-devkitc-02-merged.bin`.

# Pins

## ESP-WROVER-KIT with ESP-WROOM-32

Build with `pio run -e esp32-wrover-kit`. Add `-t upload -t monitor` to flash and
open the console on `/dev/ttyUSB1` at 115200 baud. The environment assumes 4 MB
flash and uses the classic ESP32 without PSRAM.

Connect the external target to the GPIO labels on the main I/O header
([JP1 on v4.1](https://docs.espressif.com/projects/esp-dev-kits/en/latest/esp32/esp-wrover-kit/user_guide.html#main-i-o-connector-jp1)).
Use 3.3 V logic and a common ground. Leave the camera and microSD slot empty.
Keep the UART jumpers installed. For an existing build, check the pin values in
menuconfig because a saved sdkconfig overrides the new defaults.

| Target signal | Probe pin | FT2232 channel via JTAG jumper |
|---|---|---|
| SWCLK / TCK | GPIO13 | ADBUS0 |
| TDI | GPIO12 | ADBUS1 |
| TDO | GPIO15 | ADBUS2 |
| SWDIO / TMS | GPIO14 | ADBUS3 |
| SWO (NRZ UART) | GPIO34 | |
| nRESET (sense only) | GPIO35 | |
| GND | GND | |

Leave GPIO23 (UART1 TX) unconnected for trace. If the target shares TDO and SWO,
use GPIO15 for JTAG or GPIO34 for SWD with trace.

At startup the WROVER-KIT preset releases the probe, UART bridge and RGB LED
pins with internal pulls disabled. The probe initializes its debug outputs
after Wi-Fi connects. Brownout protection stays enabled.

For normal JTAG debugging, disconnect the FT2232 JTAG jumpers, wire the four
signals in the table to the matching target pins and run `monitor jtag_scan`.
JTAG uses the same clock limit as SWD. The JTAG protocol code is unchanged.
The hardware tests below covered SWD only.

### Capturing SWD in PulseView

For SWD capture, link only TCK and TMS on the JTAG jumper block (JP8 on v3).
Keep FTDI channel A input-only and close OpenOCD before linking the pins.
Leave TDI disconnected for SWD. A high level on GPIO12 during reset can
select 1.8 V flash power and prevent boot. Start a 1 MS/s capture in PulseView,
run `monitor swd_scan` and zoom to the clock burst on ADBUS0. The WROVER-KIT preset
starts with a 100 kHz clock limit. Use a faster sampling rate for faster clocks.

Use `monitor frequency` to query the SWD/JTAG limit, or set it with
`monitor frequency 100k`, `monitor frequency 500000` or `monitor frequency 1M`.
The limit lasts until reboot. Each half-period rounds up to whole CPU cycles.
GPIO writes, interrupts and other work reduce the actual frequency. The
reported value is the configured ceiling. Requests below 10 kHz are clamped
to 10 kHz and zero leaves the setting unchanged.

With a 160 MHz ESP-WROOM-32 and an nRF52832 target, `monitor swd_scan`,
`attach 1` and a read of the part ID succeeded at limits of 100 kHz,
500 kHz and 1 MHz. PulseView at 1 MS/s showed the following SWCLK timings
within uninterrupted bursts.

| Configured limit | Measured period | Measured SWCLK |
|---|---|---|
| 50 kHz | 22 µs (one cycle) | 45.5 kHz |
| 50 kHz | ~215 µs (ten cycles) | 46.5 kHz |
| 100 kHz | 12 µs (one cycle) | 83.3 kHz |

For a better estimate, place the cursors ten full periods apart, from one
rising edge to the eleventh. PulseView shows the reciprocal of the whole
interval, so multiply its 4.65 kHz reading by ten to get 46.5 kHz.

During activation, the sigrok SWD decoder may show `W APc` followed by
`ERROR` before the next `LINERESET`. Parts of the JTAG-to-dormant sequence
(`0x33bbbbba`) resemble SWD requests. The probe sends another line reset
as part of SWD activation. Check the subsequent IDCODE read and scan result.
On the nRF52832 the probe read DPIDR `0x2ba01477` and found the Cortex-M4
and Nordic access port. Investigate errors that persist after activation.

### Testing the FT2232 capture pins

To check the capture path without a target, disconnect target TDI and TDO
and leave the microSD slot empty. With FTDI A in input-only mode, link TDI
and TDO on JP8 after boot. Start capturing and run `monitor test_pins` in GDB.
Expect about 2 seconds of square waves on GPIO12 (ADBUS1, 10 Hz) and GPIO15
(ADBUS2, 5 Hz). The test temporarily drives TDO, then restores it to input.
Remove the TDI link before reset. This test leaves SWCLK and SWDIO alone.

## ESP32-C3

Set in menuconfig, "Black Magic Probe" -> "Board" and "Debug pins". Presets:

| Signal                 | ESP32-C3-DevKitM-1 | ESP32-C3-DevKitC-02 |
|------------------------|--------------------|---------------------|
| SWDIO / TMS            | GPIO8              | GPIO6               |
| SWCLK / TCK            | GPIO10             | GPIO7               |
| TDI                    | GPIO5              | GPIO4               |
| TDO                    | GPIO9              | GPIO5               |
| SWO (UART RX)          | GPIO6              | GPIO3               |
| SWO dummy TX           | GPIO4              | GPIO2               |
| UART bridge TX / RX    | GPIO0 / GPIO1      | GPIO0 / GPIO1       |

On the DevKitC-02, GPIO8 drives the RGB LED and GPIO9 is the Boot button, so they are not used.
With PlatformIO use the `esp32-c3-devkitc-02` environment; with ESP-IDF
`idf.py -D SDKCONFIG_DEFAULTS="sdkconfig.defaults;configs/esp32-c3-devkitc-02.defaults" build`.
Always connect GND between the probe and the target.

# Debugging a Radxa ROCK 5B (RK3588)

The ARMv8-A (AArch64) support from upstream is built in (upstream only has it in BMDA, the
host-side application). The RK3588's Cortex-A55 cores are known upstream; this port adds the
Cortex-A76 identifiers (`patches/0002-adi-cortex-Add-Cortex-A76-identifiers.patch`). The A76 part
is untested, `monitor swd_scan` with `monitor debug` output shows what was found.

The RK3588 has its SWD port on the microSD card pins, used when no card is inserted:

| microSD pin | RK3588 function | DevKitC-02 | DevKitM-1 |
|-------------|-----------------|------------|-----------|
| 1 (DAT2)    | SWCLK (TCK_M0)  | GPIO7      | GPIO10    |
| 2 (CD/DAT3) | SWDIO (TMS_M0)  | GPIO6      | GPIO8     |
| 6 (VSS)     | GND             | GND        | GND       |

A microSD breakout board in the slot makes this easy. Don't connect the probe's 3V3 to the
SD card's VDD.

* Boot from eMMC or NVMe, not from an SD card.
* The bootloader must leave `force_jtag` on (some RK3588 U-Boot builds turn it off).
* Once Linux uses the SD controller the pins are taken. Disable the `sdmmc` node in the device
  tree, or switch the pins back to SWD (from OpenCCA's RK3588 notes):
  ```
  devmem 0xFD58C318 32 0x40004000   # SYS_GRF SOC_CON6: force_jtag
  devmem 0xFD5F8098 32 0xFF005500   # BUS_IOC GPIO4D IOMUX: SD pins to SWD
  ```

Then, with `gdb-multiarch`:
```
(gdb) target extended-remote <probe-ip>:2345
(gdb) monitor swd_scan
(gdb) attach 1
```
Scanning halts each core it finds, so a running Linux stops until you continue or detach.

# Debugging a Raspberry Pi 4 (BCM2711)

The BCM2711 has JTAG only, no SWD. Its four Cortex-A72 cores have ARMv8.0-A debug, which upstream's
component table did not list; `patches/0003-adi-cortex-Add-Cortex-A72-identifiers.patch` adds them.
Patches 0004-0013 fix upstream bugs in AArch64 debugging that showed up on the Pi 4:

| Patch | Fixes |
|-------|-------|
| 0004 | register block size (corrupt `g` reply) |
| 0005 | 32-bit stack pointer move, registers saved twice per halt, scan leaving cores halted |
| 0006 | 64-bit addresses parsed as 32-bit in the m, M, X and Z packets |
| 0007 | breakpoints and watchpoints only matching at EL0 (never in a kernel) |
| 0008 | endless loops when the core does not answer (probe hang, watchdog messages) |
| 0009 | GDB's `break` writing a BRK into the target (it crashes a kernel); now a hardware breakpoint |
| 0010 | pc taken as DLR - 4: one instruction executed twice after every halt |
| 0011 | 64-bit register writes (`set $pc = ...`) refused |
| 0012 | memory access mode underrun (bad data, then every access failing), 32-bit write addresses |
| 0013 | memory access failing after a single step (single-step state left set while halted) |

## Wiring: five wires

Only TMS, TCK, TDI, TDO and GND are connected. Leave everything else on the Pi's header free:

* **TRST** (pin 15) is not wired. The probe resets the debug port through TMS instead, but TRST
  must then be *pulled up* on the Pi (see below), or the port stays in reset.
* **RTCK** (pin 16) is not wired; the probe uses a fixed clock.
* **3.3 V** is not wired. Each board is powered from its own USB; joining the 3.3 V rails of two
  powered boards can damage them. The probe does not measure the target voltage, so
  `Target voltage: Unknown` is expected.

| Signal | Pi 4 header pin | Pi GPIO (ALT4) | DevKitC-02 | DevKitM-1 |
|--------|-----------------|----------------|------------|-----------|
| TMS    | 13              | GPIO27         | GPIO6      | GPIO8     |
| TDO    | 18              | GPIO24         | GPIO5      | GPIO9     |
| GND    | 20              |                | GND        | GND       |
| TCK    | 22              | GPIO25         | GPIO7      | GPIO10    |
| TDI    | 37              | GPIO26         | GPIO4      | GPIO5     |

Note that TDI and TDO keep their names from the Pi's side: the probe's TDI output (GPIO4 on the
DevKitC-02) goes to the Pi's TDI input, pin 37.

Where the pins are on the 40-pin header, seen from above with the USB and Ethernet ports at the
bottom, so the header runs along the right-hand edge (pin 1 is the square pad, at the end away
from the USB ports; the even pins are on the board's edge):

```
              odd   even
      3.3V  1  o  o   2  5V
            3  o  o   4  5V
            5  o  o   6  GND
            7  o  o   8
       GND  9  o  o  10
           11  o  o  12
  TMS -->  13  X  o  14  GND
           15  .  o  16          . = TRST (15) and RTCK (16): leave free
      3.3V 17  o  X  18  <-- TDO
           19  o  X  20  <-- GND
           21  o  X  22  <-- TCK
           23  o  o  24
       GND 25  o  o  26
           27  o  o  28
           29  o  o  30  GND
           31  o  o  32
           33  o  o  34  GND
           35  o  o  36
  TDI -->  37  X  o  38
       GND 39  o  o  40
```

Any GND pin works; pin 20 sits next to TDO and TCK.

## Switching the Pi's pins to JTAG

Two things are needed, tested on a Pi 4 under NSK:

1. **`enable_jtag_gpio=1` in `config.txt`.** The firmware then enables the debug port at boot,
   which does more than switch the pins: setting GPIO 22-27 to ALT4 from the running OS without
   this line gives `JTAG device scan failed`.
2. **TRST (GPIO22) pulled up.** `enable_jtag_gpio=1` leaves the pins pulled *down*, and with TRST
   unconnected the debug port then stays in reset (`JTAG device scan failed`). Either
   * add `gpio=22,27=pu` to `config.txt` (pulls TRST and TMS up from boot), or
   * under NSK run `jtag on` after each boot.

```
# config.txt
enable_jtag_gpio=1
gpio=22,27=pu
```

With both in place, NSK's `jtag off` and `jtag on` switch the pins away and back at run time,
and the scan fails and works again accordingly. `jtag show` draws the header in a kitty terminal.

## Debugging

```
(gdb) target extended-remote <probe-ip>:2345
(gdb) monitor jtag_scan
(gdb) file kernel.elf
(gdb) attach 1
```

`jtag_scan` lists four `ARM Cortex-A (ARMv8-A) A72` targets, one per core. Targets 1-4 are
cores 0-3; `attach <n>` halts only that core, the others keep running. The scan halts each core
briefly to identify it and lets it run again.

Use hardware breakpoints (`hbreak`): kernel code is usually in read-only memory. Delete them
before you `detach`. If GDB goes away while a core is running, its breakpoints stay in the
core; the next `jtag_scan` clears them.

# WiFi setup

By default the probe joins an existing network (station mode). On first boot, or when the
saved network can't be reached (5 attempts), it scans and asks on its serial console:
```
Could not connect to WiFi "OldNetwork"

Scanning for WiFi networks...

  #  RSSI  Ch  Security   SSID
  1   -42   6  WPA2       HomeNet
  2   -71  11  WPA2/WPA3  Neighbour

Enter a network number or an SSID, or nothing to scan again.
The saved network is tried again after 60 s without input: 1
Password for "HomeNet" (nothing for an open network): ********
```
Use `idf.py monitor` or `pio device monitor` (115200 baud) to answer. Settings that work are
saved to flash and used until they fail again. Without an answer the saved network is retried,
so a probe without a console reconnects by itself when its network comes back.

From GDB, `monitor wifi` shows the connection and `monitor wifi SSID,password` switches to
another network (saved if it works).

In menuconfig, "Black Magic Probe" has default network settings, the number of attempts and
the prompt timeout. It can also switch the probe to access point mode (the old behaviour:
network `blackmagic`, password `sesam1234`, probe at 192.168.4.1).

# UART bridge

When WiFi is up, a TCP server on port 2346 passes data straight through to and from a UART at
115200 baud, e.g. the target's serial console:
```
nc <probe-ip> 2346
```
| chip     | UART  | TX (to target RX) | RX (from target TX) |
|----------|-------|-------------------|---------------------|
| ESP32-C3 | UART1 | GPIO0             | GPIO1               |
| ESP32-S3 | UART2 | GPIO17            | GPIO18              |

Port, baud rate and pins are in menuconfig. The ESP32-C3 has only two UARTs, so the bridge
shares UART1 with SWO and `uart_scan`: it takes the UART while a client is connected. If SWO
or `uart_scan` is using it, the client gets a "UART is in use" message.

The probe prints its addresses when it is ready:
```
I (3456) blackmagic: GDB: target extended-remote 192.168.1.117:2345
I (3456) blackmagic: UART: nc 192.168.1.117 2346
```

# Using this as  
You can use this software as one click debug, for a platform io project

debug_tool = blackmagic
debug_port = 192.168.4.1:2345   (the probe's address, 192.168.4.1 in access point mode)

Example config 
```
[platformio]
src_dir = Src
include_dir = Inc

[env:blackpill_f411ce]
platform = ststm32
board = blackpill_f411ce

; change microcontroller
board_build.mcu = stm32f411ceu6

; change MCU frequency
board_build.f_cpu = 84000000L
framework =  stm32cube

debug_tool = blackmagic
debug_port = 192.168.4.1:2345
```

# Status

Now it seems to work, I tried a RAK811 target. And the targets found in my arm_test repo
The pins are defined here,
http://docs.rakwireless.com/en/RAK811%20TrackerBoard/Software%20Development/RAK811%20TrackerBoard%20User%20manual%20V1.1.pdf

This is the debug compiled source code I use,
https://github.com/Ebiroll/RAK811_BreakBoard

So
```
GND on ESP32 connects to GND on the RAK board, opposite to the boot pins
PIN 8 on ESP32-C3 connects to SWD_CLK
PIN 10 on ESP32-c3 connects to SWD_TMS
```
Pins are changed in platform.h

```
I (3119) event: sta ip: 192.168.1.117, mask: 255.255.255.0, gw: 192.168.1.1
I (3119) blackmagic: Connected to AP
I (19827) gpio: GPIO[8]| InputEn: 0| OutputEn: 1| OpenDrain: 0| Pullup: 0| Pulldown: 0| Intr:0 
I (19827) gpio: GPIO[10]| InputEn: 0| OutputEn: 1| OpenDrain: 0| Pullup: 0| Pulldown: 0| Intr:0 
```



# Start the debugger,
```
arm-none-eabi-gdb .pioenvs/rak811/firmware.elf

target  extended-remote 192.168.1.125:2345

(gdb) monitor help

(gdb) monitor swdp_scan
Target voltage: not supported
Available Targets:
No. Att Driver
 1      STM32L1x

https://github.com/blacksphere/blackmagic/wiki/Frequently-Asked-Questions

(gdb) attach 1

```

Works like charm.

# Trace SWO

It is possible to use trace swo in UART mode. The pins are set in platform.h.

```
#define PLATFORM_HAS_SWO
#define SWO_ENCODING 2   // UART (NRZ)
#define SWO_PIN 6
// Workaround for driver, and to try STM info polling,
// It also allows you to use the UART from the debugger.
#define SWO_DUMMY_TX_PIN 4
```
    
Note that the debugger needs to be attached in order to get output on the serial device.
Here is an example of how to set up the swo for UART mode trace,
https://github.com/Ebiroll/beer_tracker/blob/master/RAK811-Tracker/src/swo.c
Add this,
```
#define CPU_CORE_FREQUENCY_HZ 16000000 /* CPU core frequency in Hz 32Mhz */
   SWO_Init(0x1, CPU_CORE_FREQUENCY_HZ);
```
However now it is more useful, as extra uart port if you do
```
(gdb) mon swo enable 115200
(gdb) mon uart_send Hello there

The uart data received within 500 ms will be printed in the debugger.
```



Here are some more useful information ow what is possible.
https://github.com/orbcode/orbuculum

https://mcuoneclipse.com/2016/10/17/tutorial-using-single-wire-output-swo-with-arm-cortex-m-and-eclipse/

To start trace , do
```
(gdb) monitor swo enable 115200
```
and to stop it
```
(gdb) monitor swo disable
```
Without a baud rate, upstream's default of 2250000 is used.


# Quicker download
```
arm-none-eabi-gdb .pioenvs/rak811/firmware.elf -ex 'target  extended-remote 192.168.4.1:2345'

(gdb) monitor swdp_scan
(gdb) attach 1
(gdb) load
(gdb) b main
(gdb) c


``` Succesfull boot
ESP-ROM:esp32c3-api1-20210207
Build:Feb  7 2021
rst:0x1 (POWERON),boot:0xd (SPI_FAST_FLASH_BOOT)
SPIWP:0xee
mode:DIO, clock div:1
load:0x3fcd5820,len:0x1704
load:0x403cc710,len:0x968
load:0x403ce710,len:0x2f68
entry 0x403cc710
I (30) boot: ESP-IDF 5.0.2 2nd stage bootloader
I (30) boot: compile time Aug 31 2023 08:03:44
I (30) boot: chip revision: v0.3
I (33) boot.esp32c3: SPI Speed      : 80MHz
I (38) boot.esp32c3: SPI Mode       : DIO
I (43) boot.esp32c3: SPI Flash Size : 4MB
I (47) boot: Enabling RNG early entropy source...
I (53) boot: Partition Table:
I (56) boot: ## Label            Usage          Type ST Offset   Length
I (64) boot:  0 nvs              WiFi data        01 02 00009000 00006000
I (71) boot:  1 phy_init         RF data          01 01 0000f000 00001000
I (79) boot:  2 factory          factory app      00 00 00010000 00100000
I (86) boot: End of partition table
I (90) esp_image: segment 0: paddr=00010020 vaddr=3c0b0020 size=2aa68h (174696) map
I (126) esp_image: segment 1: paddr=0003aa90 vaddr=3fc91600 size=02a40h ( 10816) load
I (129) esp_image: segment 2: paddr=0003d4d8 vaddr=40380000 size=02b40h ( 11072) load
I (134) esp_image: segment 3: paddr=00040020 vaddr=42000020 size=aea44h (715332) map
I (255) esp_image: segment 4: paddr=000eea6c vaddr=40382b40 size=0e9b8h ( 59832) load
I (272) boot: Loaded app from partition at offset 0x10000
I (272) boot: Disabling RNG early entropy source...
I (283) cpu_start: Unicore app
I (284) cpu_start: Pro cpu up.
I (292) cpu_start: Pro cpu start user code
I (292) cpu_start: cpu freq: 160000000 Hz
I (293) cpu_start: Application information:
I (295) cpu_start: Project name:     c3_blackmagic
I (301) cpu_start: App version:      1
I (305) cpu_start: Compile time:     Aug 31 2023 08:03:31
I (311) cpu_start: ELF file SHA256:  000bed43aadaae46...
I (317) cpu_start: ESP-IDF:          5.0.2
I (322) cpu_start: Min chip rev:     v0.3
I (327) cpu_start: Max chip rev:     v0.99 
I (332) cpu_start: Chip rev:         v0.3
I (337) heap_init: Initializing. RAM available for dynamic allocation:
I (344) heap_init: At 3FC98F40 len 000437D0 (269 KiB): DRAM
I (350) heap_init: At 3FCDC710 len 00002950 (10 KiB): STACK/DRAM
I (357) heap_init: At 50000020 len 00001FE0 (7 KiB): RTCRAM
I (364) spi_flash: detected chip: winbond
I (368) spi_flash: flash io: dio
I (372) sleep: Configure to isolate all GPIO pins in sleep state
I (378) sleep: Enable automatic switching of GPIO sleep configuration
I (385) app_start: Starting scheduler on CPU0
I (390) main_task: Started on CPU0
I (390) main_task: Calling app_main()
I (400) pp: pp rom version: 9387209
I (400) net80211: net80211 rom version: 9387209
I (410) wifi:wifi driver task: 3fca1d8c, prio:23, stack:6656, core=0
I (420) wifi:wifi firmware version: b2f1f86
I (420) wifi:wifi certification version: v7.0
I (420) wifi:config NVS flash: enabled
I (420) wifi:config nano formating: disabled
I (420) wifi:Init data frame dynamic rx buffer num: 32
I (430) wifi:Init management frame dynamic rx buffer num: 32
I (430) wifi:Init management short buffer num: 32
I (440) wifi:Init dynamic tx buffer num: 32
I (440) wifi:Init static tx FG buffer num: 2
I (450) wifi:Init static rx buffer size: 1600
I (450) wifi:Init static rx buffer num: 10
I (450) wifi:Init dynamic rx buffer num: 32
I (460) wifi_init: rx ba win: 6
I (460) wifi_init: tcpip mbox: 32
I (470) wifi_init: udp mbox: 6
I (470) wifi_init: tcp mbox: 6
I (470) wifi_init: tcp tx win: 5744
I (480) wifi_init: tcp rx win: 5744
I (480) wifi_init: tcp mss: 1440
I (490) wifi_init: WiFi IRAM OP enabled
I (490) wifi_init: WiFi RX IRAM OP enabled
I (500) phy_init: phy_version 970,1856f88,May 10 2023,17:44:12
I (540) wifi:mode : softAP (7c:df:a1:b4:91:45)
I (540) wifi:Total power save buffer number: 16
I (540) wifi:Init max length of beacon: 752/752
I (540) wifi:Init max length of beacon: 752/752
I (550) esp_netif_lwip: DHCP server started on interface WIFI_AP_DEF with IP: 192.168.4.1
I (560) blackmagic: wifi_init_softap finished. SSID:blackmagic password:sesam1234 channel:7
```


# Broken devkitc-02
I never got it to work, probably due to Chip rev:   v0.2

Update: ESP-IDF's default minimum chip revision for the ESP32-C3 is v0.3. The `esp32-c3-devkitc-02`
build (`configs/esp32-c3-devkitc-02.defaults`) now sets `CONFIG_ESP32C3_REV_MIN_2=y`, so the image is
built for v0.2 chips. Not yet tested on a v0.2 board. The boot log line `chip revision: v0.2`
shows which revision you have.
Disabling Nano did not work
https://github.com/espressif/esp-idf/issues/9631
```
ESP-ROM:esp32c3-20200918
Build:Sep 18 2020
rst:0x3 (RTC_SW_SYS_RST),boot:0xc (SPI_FAST_FLASH_BOOT)
Saved PC:0x400483a0
SPIWP:0xee
mode:DIO, clock div:1
load:0x3fcd5820,len:0x1704
load:0x403cc710,len:0x968
load:0x403ce710,len:0x2f68
entry 0x403cc710
I (34) boot: ESP-IDF 5.0.2 2nd stage bootloader
I (35) boot: compile time Sep 23 2023 01:26:08
I (35) boot: chip revision: v0.2
I (37) boot.esp32c3: SPI Speed      : 80MHz
I (42) boot.esp32c3: SPI Mode       : DIO
I (47) boot.esp32c3: SPI Flash Size : 4MB
I (52) boot: Enabling RNG early entropy source...
I (57) boot: Partition Table:
I (61) boot: ## Label            Usage          Type ST Offset   Length
I (68) boot:  0 nvs              WiFi data        01 02 00009000 00006000
I (75) boot:  1 phy_init         RF data          01 01 0000f000 00001000
I (83) boot:  2 factory          factory app      00 00 00010000 00100000
I (90) boot: End of partition table
I (95) esp_image: segment 0: paddr=00010020 vaddr=3c0b0020 size=27970h (162160) map
I (129) esp_image: segment 1: paddr=00037998 vaddr=3fc91600 size=02a40h ( 10816) load
I (131) esp_image: segment 2: paddr=0003a3e0 vaddr=40380000 size=05c38h ( 23608) load
I (139) esp_image: segment 3: paddr=00040020 vaddr=42000020 size=ad268h (709224) map
I (256) esp_image: segment 4: paddr=000ed290 vaddr=40385c38 size=0b8c0h ( 47296) load
I (271) boot: Loaded app from partition at offset 0x10000
I (271) boot: Disabling RNG early entropy source...
I (282) cpu_start: Unicore app
I (283) cpu_start: Pro cpu up.
I (291) cpu_start: Pro cpu start user code
I (291) cpu_start: cpu freq: 160000000 Hz
I (291) cpu_start: Application information:
I (294) cpu_start: Project name:     esp32_blackmagic
I (300) cpu_start: App version:      a35d2ae-dirty
I (305) cpu_start: Compile time:     Sep 23 2023 01:25:52
I (311) cpu_start: ELF file SHA256:  5c97ecc1d60d5d0c...
I (317) cpu_start: ESP-IDF:          5.0.2
I (322) cpu_start: Min chip rev:     v0.3
I (327) cpu_start: Max chip rev:     v0.99 
I (332) cpu_start: Chip rev:         v0.2
I (337) heap_init: Initializing. RAM available for dynamic allocation:
I (344) heap_init: At 3FC98F40 len 000437D0 (269 KiB): DRAM
I (350) heap_init: At 3FCDC710 len 00002B50 (10 KiB): STACK/DRAM
I (357) heap_init: At 50000020 len 00001FE0 (7 KiB): RTCRAM
I (364) spi_flash: detected chip: generic
I (368) spi_flash: flash io: dio
I (372) sleep: Configure to isolate all GPIO pins in sleep state
I (378) sleep: Enable automatic switching of GPIO sleep configuration
I (385) app_start: Starting scheduler on CPU0
I (390) main_task: Started on CPU0
I (390) main_task: Calling app_main()
I (400) blackmagic: Soft AP mode
I (400) pp: pp rom version: 8459080
I (410) net80211: net80211 rom version: 8459080
I (420) wifi:wifi driver task: 3fca1bc0, prio:23, stack:6656, core=0
I (420) wifi:wifi firmware version: b2f1f86
I (420) wifi:wifi certification version: v7.0
I (420) wifi:config NVS flash: enabled
I (420) wifi:config nano formating: disabled
I (430) wifi:Init data frame dynamic rx buffer num: 32
I (430) wifi:Init management frame dynamic rx buffer num: 32
I (440) wifi:Init management short buffer num: 32
I (440) wifi:Init dynamic tx buffer num: 32
I (450) wifi:Init static tx FG buffer num: 2
I (450) wifi:Init static rx buffer size: 1600
I (460) wifi:Init static rx buffer num: 10
I (460) wifi:Init dynamic rx buffer num: 32
I (460) wifi_init: rx ba win: 6
I (470) wifi_init: tcpip mbox: 32
I (470) wifi_init: udp mbox: 6
I (470) wifi_init: tcp mbox: 6
I (480) wifi_init: tcp tx win: 5744
I (480) wifi_init: tcp rx win: 5744
I (490) wifi_init: tcp mss: 1440
I (490) wifi_init: WiFi IRAM OP enabled
I (490) wifi_init: WiFi RX IRAM OP enabled
I (500) phy_init: phy_version 970,1856f88,May 10 2023,17:44:12
W (510) phy_init: failed to load RF calibration data (0x1102), falling back to full calibration
Guru Meditation Error: Core  0 panic'ed (Illegal instruction). Exception was unhandled.

Core  0 register dump:
MEPC    : 0x40001be4  RA      : 0x4209e29c  SP      : 0x3fca1a10  GP      : 0x3fc91e00  
TP      : 0x3fc7aa58  T0      : 0x40057fa6  T1      : 0x0000000f  T2      : 0xffffffff  
S0/FP   : 0x3fc988e4  S1      : 0x3fc99000  A0      : 0x3fc928c8  A1      : 0x00000000  
A2      : 0x00000000  A3      : 0x3fca1a90  A4      : 0x00000042  A5      : 0x00000001  
A6      : 0x00000000  A7      : 0x0000000a  S2      : 0x3fc99000  S3      : 0x00000002  
S4      : 0x3fca7308  S5      : 0x3c0d3524  S6      : 0x00000002  S7      : 0x3fce0000  
S8      : 0x3ff1b000  S9      : 0x3fce0000  S10     : 0x3fcdf8d4  S11     : 0x00000000  
T3      : 0x00000000  T4      : 0x00000000  T5      : 0x00006369  T6      : 0x67616d6b  
MSTATUS : 0x00000081  MTVEC   : 0x40380001  MCAUSE  : 0x00000002  MTVAL   : 0x00000000  
MHARTID : 0x00000000  

Stack memory:
3fca1a10: 0x52520002 0x484c4c50 0x4648484c 0x4446464a 0x00000000 0x00000000 0x00000000 0x00000000
3fca1a30: 0x00000000 0x00000000 0x00000000 0x00000000 0x00000000 0x00000000 0x00000000 0x00000000
3fca1a50: 0x00000000 0x00000000 0x00000000 0x00000000 0x00000000 0x00000000 0x00000000 0x00000000
3fca1a70: 0x00000000 0x00000000 0x00000000 0x00000000 0x00000000 0x00000000 0x00000000 0x00000000
3fca1a90: 0x00000042 0x3fce0000 0x3fce0000 0x00000002 0x00001102 0x3c0d3524 0x3fca7308 0x420a8a20
3fca1ab0: 0x00000000 0xffffffff 0x76a1df7c 0x4038cc05 0x00000001 0x3fc96000 0x3fce0000 0x3fc967e4
3fca1ad0: 0x00000001 0x3fc96000 0x3fce0000 0x420a8bfe 0x00000001 0x3fc96000 0x00000000 0x42073770
3fca1af0: 0x3fc967e4 0xffffffff 0x00000000 0x00000001 0x3fc967e4 0x00000002 0x00000000 0x4207404c
3fca1b10: 0x3fc967e4 0x00000000 0x3fc98520 0x3ff1b594 0x3fc967e4 0xffffffff 0x3fca72ec 0x420725a4
3fca1b30: 0x00000000 0x3fcdf918 0x3fce0000 0x4003fe8a 0x00000000 0x00000000 0x00000006 0x3fca72ec
3fca1b50: 0x00000000 0x00000000 0x00000000 0x00000000 0x00000000 0x00000000 0x00000000 0x00000000
3fca1b70: 0x00000000 0x00000000 0x00000000 0x4038a622 0x00000000 0x00000000 0x00000000 0x00000000
3fca1b90: 0x00000000 0x00000000 0x00000000 0x00000000 0x00000000 0xa5a5a5a5 0xa5a5a5a5 0xa5a5a5a5
3fca1bb0: 0xa5a5a5a5 0xa5a5a5a5 0xa5a5a5a5 0x00000154 0x3fca14c0 0x3fc98f54 0x3fc95100 0x3fc95100
3fca1bd0: 0x3fca1bc0 0x3fc950f8 0x00000002 0x3fc9faf8 0x3fc9faf8 0x3fca1bc0 0x00000000 0x00000017
3fca1bf0: 0x3fca01bc 0x69666977 0x40b5e300 0x70ee1973 0x000ef421 0x00000000 0x3fca1bb0 0x00000017
3fca1c10: 0x00000001 0x00000000 0x00000000 0x00000000 0x3fc99940 0x3fc999a8 0x3fc99a10 0x00000000
3fca1c30: 0x00000000 0x00000001 0x00000000 0x00000000 0x00000000 0x4208e6d8 0x00000000 0x00000000
3fca1c50: 0x00000000 0x00000000 0x00000000 0x00000000 0x00000000 0x00000000 0x00000000 0x00000000
3fca1c70: 0x00000000 0x00000000 0x00000000 0x00000000 0x00000000 0x00000000 0x00000000 0x00000000
3fca1c90: 0x00000000 0x00000000 0x00000000 0x00000000 0x00000000 0x00000000 0x00000000 0x00000000
3fca1cb0: 0x00000000 0x00000000 0x00000000 0x00000000 0x00000000 0x00000000 0x00000000 0x00000000
3fca1cd0: 0x00000000 0x00000000 0x00000000 0x00000000 0x00000000 0x00000000 0x00000000 0x00000000
3fca1cf0: 0x00000000 0x00000000 0x00000000 0x00000000 0x00000000 0x00000000 0x00000000 0x00000000
3fca1d10: 0x3f000000 0x00000054 0x3fca1d18 0x3fca1d18 0x3fca1d18 0x3fca1d18 0x00000000 0x3fca1d30
3fca1d30: 0xffffffff 0x3fca1d30 0x3fca1d30 0x00000000 0x3fca1d44 0xffffffff 0x3fca1d44 0x3fca1d44
3fca1d50: 0x00000000 0x00000001 0x00000000 0x7500ffff 0x00000000 0xb33fffff 0x00000000 0x00000bfc
3fca1d70: 0x6f6d706f 0x00006564 0x2e617473 0x64697373 0x00000000 0x2e617473 0x68747561 0x65646f6d
3fca1d90: 0x00010000 0x00000000 0x00000004 0x00000002 0x3fc96c8c 0x2e617473 0x64697373 0x00000000
3fca1db0: 0x2e617473 0x68747561 0x65646f6d 0x00000000 0x2e617473 0x00240701 0x00000000 0x00000000
3fca1dd0: 0x00000000 0x3fc96c90 0x2e617473 0x68747561 0x65646f6d 0x00000000 0x2e617473 0x64777370
3fca1df0: 0x00000000 0x2e617473 0x00010002 0x00000000 0x00000009 0x00000000 0x3fc96cba 0x2e617473



Rebooting...
ESP-ROM:esp32c3-20200918
Build:Sep 18 2020
rst:0x3 (RTC_SW_SYS_RST),boot:0xc (SPI_FAST_FLASH_BOOT)
Saved PC:0x400483a0
SPIWP:0xee
mode:DIO, clock div:1
load:0x3fcd5820,len:0x1874
load:0x403cc710,len:0xb34
load:0x403ce710,len:0x305c
entry 0x403cc710
␛[0;32mI (34) boot: ESP-IDF 5.0.2 2nd stage bootloader␛[0m
␛[0;32mI (35) boot: compile time Sep 23 2023 01:36:38␛[0m
␛[0;32mI (35) boot: chip revision: v0.2␛[0m
␛[0;32mI (37) qio_mode: Enabling default flash chip QIO␛[0m
␛[0;32mI (43) boot.esp32c3: SPI Speed      : 80MHz␛[0m
␛[0;32mI (48) boot.esp32c3: SPI Mode       : QIO␛[0m
␛[0;32mI (52) boot.esp32c3: SPI Flash Size : 4MB␛[0m
␛[0;32mI (57) boot: Enabling RNG early entropy source...␛[0m
␛[0;32mI (62) boot: Partition Table:␛[0m
␛[0;32mI (66) boot: ## Label            Usage          Type ST Offset   Length␛[0m
␛[0;32mI (73) boot:  0 nvs              WiFi data        01 02 00009000 00006000␛[0m
␛[0;32mI (81) boot:  1 phy_init         RF data          01 01 0000f000 00001000␛[0m
␛[0;32mI (88) boot:  2 factory          factory app      00 00 00010000 00100000␛[0m
␛[0;32mI (96) boot: End of partition table␛[0m
␛[0;32mI (100) esp_image: segment 0: paddr=00010020 vaddr=3c0b0020 size=27970h (162160) map␛[0m
␛[0;32mI (131) esp_image: segment 1: paddr=00037998 vaddr=3fc91600 size=02a40h ( 10816) load␛[0m
␛[0;32mI (133) esp_image: segment 2: paddr=0003a3e0 vaddr=40380000 size=05c38h ( 23608) load␛[0m
␛[0;32mI (141) esp_image: segment 3: paddr=00040020 vaddr=42000020 size=ad268h (709224) map␛[0m
␛[0;32mI (245) esp_image: segment 4: paddr=000ed290 vaddr=40385c38 size=0b8c0h ( 47296) load␛[0m
␛[0;32mI (258) boot: Loaded app from partition at offset 0x10000␛[0m
␛[0;32mI (258) boot: Disabling RNG early entropy source...␛[0m
␛[0;32mI (270) cpu_start: Unicore app␛[0m
␛[0;32mI (270) cpu_start: Pro cpu up.␛[0m
␛[0;32mI (278) cpu_start: Pro cpu start user code␛[0m
␛[0;32mI (278) cpu_start: cpu freq: 160000000 Hz␛[0m
␛[0;32mI (278) cpu_start: Application information:␛[0m
␛[0;32mI (281) cpu_start: Project name:     esp32_blackmagic␛[0m
␛[0;32mI (287) cpu_start: App version:      a35d2ae-dirty␛[0m
␛[0;32mI (293) cpu_start: Compile time:     Sep 23 2023 01:36:22␛[0m
␛[0;32mI (299) cpu_start: ELF file SHA256:  216438bb39bcf38f...␛[0m
␛[0;32mI (305) cpu_start: ESP-IDF:          5.0.2␛[0m
␛[0;32mI (309) cpu_start: Min chip rev:     v0.3␛[0m
␛[0;32mI (314) cpu_start: Max chip rev:     v0.99 ␛[0m
␛[0;32mI (319) cpu_start: Chip rev:         v0.2␛[0m
␛[0;32mI (324) heap_init: Initializing. RAM available for dynamic allocation:␛[0m
␛[0;32mI (331) heap_init: At 3FC98F40 len 000437D0 (269 KiB): DRAM␛[0m
␛[0;32mI (337) heap_init: At 3FCDC710 len 00002B50 (10 KiB): STACK/DRAM␛[0m
␛[0;32mI (344) heap_init: At 50000020 len 00001FE0 (7 KiB): RTCRAM␛[0m
␛[0;32mI (351) spi_flash: detected chip: generic␛[0m
␛[0;32mI (355) spi_flash: flash io: qio␛[0m
␛[0;32mI (359) sleep: Configure to isolate all GPIO pins in sleep state␛[0m
␛[0;32mI (365) sleep: Enable automatic switching of GPIO sleep configuration␛[0m
␛[0;32mI (373) app_start: Starting scheduler on CPU0␛[0m
␛[0;32mI (378) main_task: Started on CPU0␛[0m
␛[0;32mI (378) main_task: Calling app_main()␛[0m
␛[0;32mI (388) blackmagic: Soft AP mode␛[0m
␛[0;32mI (388) pp: pp rom version: 8459080␛[0m
␛[0;32mI (388) net80211: net80211 rom version: 8459080␛[0m
I (408) wifi:wifi driver task: 3fca1bc0, prio:23, stack:6656, core=0
I (408) wifi:wifi firmware version: b2f1f86
I (408) wifi:wifi certification version: v7.0
I (408) wifi:config NVS flash: enabled
I (408) wifi:config nano formating: disabled
I (418) wifi:Init data frame dynamic rx buffer num: 32
I (418) wifi:Init management frame dynamic rx buffer num: 32
I (428) wifi:Init management short buffer num: 32
I (428) wifi:Init dynamic tx buffer num: 32
I (438) wifi:Init static tx FG buffer num: 2
I (438) wifi:Init static rx buffer size: 1600
I (448) wifi:Init static rx buffer num: 10
I (448) wifi:Init dynamic rx buffer num: 32
␛[0;32mI (448) wifi_init: rx ba win: 6␛[0m
␛[0;32mI (458) wifi_init: tcpip mbox: 32␛[0m
␛[0;32mI (458) wifi_init: udp mbox: 6␛[0m
␛[0;32mI (458) wifi_init: tcp mbox: 6␛[0m
␛[0;32mI (468) wifi_init: tcp tx win: 5744␛[0m
␛[0;32mI (468) wifi_init: tcp rx win: 5744␛[0m
␛[0;32mI (478) wifi_init: tcp mss: 1440␛[0m
␛[0;32mI (478) wifi_init: WiFi IRAM OP enabled␛[0m
␛[0;32mI (478) wifi_init: WiFi RX IRAM OP enabled␛[0m
␛[0;32mI (488) phy_init: phy_version 970,1856f88,May 10 2023,17:44:12␛[0m
␛[0;33mW (498) phy_init: failed to load RF calibration data (0x1102), falling back to full calibration␛[0m
Guru Meditation Error: Core  0 panic'ed (Illegal instruction). Exception was unhandled.

```


# C3 schematics for test of JTAG
![C# Schematics](c3-schematics.png)
