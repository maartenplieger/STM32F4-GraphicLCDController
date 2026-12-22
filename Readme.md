# STM32F4 Graphic LCD Controller #

**8 gray levels on a monochrome LCD.** The panel can only switch a pixel on or off; this firmware switches every pixel
quickly enough, and in the right pattern, that the eye sees 8 shades (frame rate control).

It turns an STM32F407 board into a controller for a 320x240 STN graphic LCD **without its own controller**
(a "controllerless" panel with only FLM / LP / CP and a 4-bit data bus), with a switchable backlight. The STM32 refreshes
the panel itself (bit-banged on GPIOD from a timer interrupt); a host sends complete frames over SPI and does not have to
do any timing. The [smartmeterdisplay](https://github.com/maartenplieger/smartmeterdisplay) project uses it with a
Raspberry Pi as the host.

Keywords: controllerless LCD, raw STN / FSTN panel, 320x240 monochrome graphic LCD, grayscale, greyscale, frame rate
control (FRC), FLM (FRAME), LP (LOAD, CL1), CP (CL2), D0-D3, 1/240 duty, STM32F4, Raspberry Pi, SPI. Panels of this kind
use column and row driver chips such as the NT7086, without a controller such as the SED1335, RA8835 or S1D13700 in
between; one of them is the Newhaven NHD-320240WG-ATMI-TZ# (see [docs/wiring.md](docs/wiring.md)).

Pages of smartmeterdisplay on the finished display (8 gray levels, backlight on):

<img src="docs/photos/demo-radar.jpg" width="400" alt="Rain radar page on the real display"> <img src="docs/photos/demo-beessies.jpg" width="400" alt="Beessies page on the real display">

<img src="docs/photos/demo-gas.jpg" width="400" alt="Gas usage page on the real display"> <img src="docs/photos/demo-power.jpg" width="400" alt="Power usage page on the real display">

## Wiring ##

![Raspberry Pi to STM32 wiring](docs/pi-stm32.svg)

![STM32 to LCD wiring](docs/stm32-lcd.svg)

Pin tables, the boot modes and the wiring of a replacement panel (Newhaven NHD-320240WG-ATMI-TZ#) are in
[docs/wiring.md](docs/wiring.md). The board used here:

<img src="docs/photos/stm32-board-top.jpg" width="300"> <img src="docs/photos/stm32-board-bottom-wiring.jpg" width="300">

## SPI protocol (host side) ##

* SPI mode 0, slave, MSB first, 8 bits. Chip select is not used. 8 MHz works reliably on jumper wires from a Raspberry Pi;
  32 MHz lost bytes.
* One frame is **28801 bytes**: 3 bit planes of 9600 bytes (320x240 / 8), then 1 backlight byte (0 = off, anything else = on).
  Any chunk size is fine, but keep the gaps between chunks below about 30 ms.
* Within a plane: row by row, 40 bytes per row, the most significant bit is the left-most pixel.
* The planes hold the gray level 0..7 (0 = background, 7 = darkest) as a **binary number**: plane 0 = bit 2, plane 1 = bit 1,
  plane 2 = bit 0. Invert the levels on the host if the picture is negative.

```python
import numpy as np, spidev
spi = spidev.SpiDev(); spi.open(0, 0); spi.max_speed_hz = 8000000; spi.mode = 0

def send(levels, backlight=True):             # levels: uint8 array of 240 rows x 320 columns, values 0..7
    planes = [np.packbits((levels >> bit) & 1, axis=1).reshape(-1) for bit in (2, 1, 0)]
    frame = np.concatenate(planes + [np.array([255 if backlight else 0], np.uint8)])
    for i in range(0, len(frame), 1024):
        spi.xfer2(frame[i:i + 1024].tolist())
```

A complete driver (reset and boot pins, timing) is `smartmeter/lcd_stm32.py` in smartmeterdisplay.

### Frame synchronisation ###

The SPI slave has no frame sync: the DMA buffer is circular and exactly one frame long, so a frame that is cut off halfway
shifts every following picture. The firmware therefore restarts its DMA when a half received frame makes no progress for
about 40 ms, and after about 0.5 s without a frame (it keeps showing the last picture). To be safe, a host can avoid
starting a frame 0.4 - 0.6 s after the previous one (`smartmeter/framing.py` in smartmeterdisplay does that).

## Gray levels ##

**8 levels (default, `make`)**: the line interrupt sends every line in 7 passes; a pixel is lit in a pass if its level is
above the pass' threshold. The thresholds are done in the order 0,5,2,4,1,6,3, which spreads the on-time of every level
over the refresh and reduces flicker. A refresh takes about 30 ms (33 Hz). Tested on the real display.

* `CP_NOPS` (default 16) sets the width of the data clock pulse and with it the refresh rate; 24 gives 25 Hz.
* `CONTRAST_PWM` (default 126 out of 500) is the contrast PWM on PD12. A faster refresh makes the picture lighter, so the
  two go together; another panel may need another value. For 25 Hz: `make EXTRA_DEFS="-DCP_NOPS=24 -DCONTRAST_PWM=110"`.
* `EXTRA_DEFS="-DISR_STATS"` measures the interrupt times (read them with `tools/isr_stats.sh` in smartmeterdisplay).
* 16 levels do not work: 15 passes would refresh at about 8 Hz.

**4 levels (`make GRAY8=0`)**: the original firmware, 3 passes per refresh (40 Hz), contrast PWM 110. Same protocol and
frame size, but the planes are thermometer coded: level n (0..3) sets the bits of planes 0..n-1. Do not mix the two: the
host must send the coding that the flashed firmware expects.

```python
planes = [np.packbits(levels > i, axis=1).reshape(-1) for i in range(3)]   # levels 0..3
```

Binaries in `GraphicLCDController/` (built with arm-gnu-toolchain 13.3): `graphiclcdcontroller.bin` is the 8-level
firmware that runs on the smart meter display. `graphiclcdcontroller-4gray.bin/.hex/.elf` is the 4-level firmware as it
was last tested on the display, built before the 8-level work; the current sources build a slightly different 4-level
binary (same behaviour, not tested on the display). `make GRAY8=0` writes to the `-4gray` names.

## Building ##

The ST peripheral library is not in this repository: search the web for `STM32F4-Discovery_FW_V1.1.0` and unpack it next
to the `GraphicLCDController` folder, or point the Makefile at it with `STM_DIR`.

```
sudo apt install dfu-util gcc-arm-linux-gnueabi binutils-arm-linux-gnueabi gcc-arm-none-eabi gdb-arm-none-eabi binutils-arm-none-eabi
cd GraphicLCDController
make                                             # or: make STM_DIR=/path/to/STM32F4-Discovery_FW_V1.1.0
```

Without sudo: download "arm-gnu-toolchain-13.3.rel1-x86_64-arm-none-eabi.tar.xz" from developer.arm.com, unpack it
anywhere and put its `bin/` directory on the `PATH`.

## Flashing ##

**USB DFU**: start the board with BOOT0=1 and BOOT1=0 (pulse reset), then:

```
make flash-dfu        # dfu-util -a 0 -s 0x08000000:leave -D graphiclcdcontroller.bin
```

Set BOOT0 low again for normal operation; when powering up, the second LED on the STM board should light up.

In WSL the USB device has to be passed through first: install
[usbipd-win](https://github.com/dorssel/usbipd-win), then in an administrator PowerShell `usbipd list`,
`usbipd bind --busid <id>` and `usbipd attach --wsl --busid <id>` (the DFU device is `0483:df11`). `sudo` is needed for
USB access unless a udev rule is set up.

**UART** (when there is no USB link): the built-in bootloader also listens on USART1. Wire the Pi's GPIO14 (TX) to PA10,
GPIO15 (RX) to PA9 and connect the grounds. On the Pi: `sudo apt install stm32flash`, put `enable_uart=1` and
`dtoverlay=miniuart-bt` in `/boot/config.txt` (the bootloader needs even parity, so the PL011 UART) and remove
`console=serial0,115200` from `/boot/cmdline.txt`. Then start the bootloader as above and run
`stm32flash -w graphiclcdcontroller.bin -v /dev/serial0`. `flash_firmware.sh` in smartmeterdisplay does all of this,
driving RESET/BOOT0/BOOT1 from GPIO 17/27/22.

## Files ##

* `main.c`: the line interrupt that refreshes the panel, and the frame resync.
* `spi_dma.h`, `setup_timers.h`, `setup_ports.h`, `rcc_set_frequency.h`, `setPixel.h`: included by `main.c`: the SPI slave
  with DMA into the frame buffer, the timers (line interrupt, contrast PWM), the GPIO ports, the clock (240 MHz, timers at
  120 MHz) and the picture that is shown after a reset.
* `Makefile`, `stm32_flash.ld`, `stm32f4xx_conf.h`, `system_stm32f4xx.c`: build file, and the linker script, library
  configuration and startup code from ST.
* `.gdbinit`: startup commands for gdb (`make debug`, with st-util running), a copy of the
  [original by Ross Wolin](https://github.com/rowol/stm32_discovery_arm_gcc/blob/master/blinky/.gdbinit).

The display needs the PWM on PD12 (TIM4 channel 1) that `setup_timers.h` starts; a build without it shows a blank screen.

## Licence ##

[Apache License 2.0](LICENSE), copyright Maarten Plieger. The files from others keep their own terms: `stm32_flash.ld`
(Atollic), and `stm32f4xx_conf.h` and `system_stm32f4xx.c` (STMicroelectronics).

## Thanks ##

* [Malkavian](https://github.com/Malkavian): this project is based on the
  [blinky](https://github.com/Malkavian/tuts/tree/master/stm/blinky) tutorial.
* [Ross Wolin](https://github.com/rowol), for [this article](http://www.wolinlabs.com/blog/linux.stm32.discovery.gcc.html)
  on building against the standard peripheral library with a makefile on Linux; the
  [makefile](https://github.com/rowol/stm32_discovery_arm_gcc/blob/master/blinky/Makefile) here is based on his.
