# STM32F4 Graphic LCD Controller #

Firmware that turns an STM32F407 board into a controller for a 320x240 STN graphic LCD **without its own controller**,
with 4 gray levels (3 bit planes) and a switchable backlight. The STM32 refreshes the panel by itself (bit-banged on GPIOD,
driven by a timer interrupt); a host sends complete frames to it over SPI, so the host does not have to do any timing.
It is meant as a reusable "LCD as a peripheral" and is often used together with a Raspberry Pi as the host (the
[smartmeterdisplay](https://github.com/maartenplieger/smartmeterdisplay) project uses it that way).

Demo: the rain radar page of the smartmeterdisplay project on the finished display (4 gray levels, backlight on):

![Radar page on the real display](docs/photos/demo-radar.jpg)

![Raspberry Pi to STM32 wiring](docs/pi-stm32.svg)

![STM32 to LCD wiring](docs/stm32-lcd.svg)

More detail (pin tables, bootloader/flash modes) is in [docs/wiring.md](docs/wiring.md). The board used here:

<img src="docs/photos/stm32-board-top.jpg" width="300"> <img src="docs/photos/stm32-board-bottom-wiring.jpg" width="300">

## SPI protocol (host side) ##

* SPI mode 0, slave, MSB first, 8 bits. Chip select is not used; the firmware does not look at it. 8 MHz works reliably with this firmware on jumper wires
  from a Raspberry Pi; 32 MHz lost bytes.
* One frame is **28801 bytes**: 3 bit planes of 9600 bytes (320x240 / 8) followed by 1 backlight byte (0 = off, anything else = on).
  Send the whole frame in one go (any chunk size is fine, but keep gaps between chunks short, below about 30 ms).
* Within a plane: row by row, 40 bytes per row, the most significant bit is the left-most pixel.
* Gray level n (0 = background .. 3 = darkest) sets the bits of planes 0..n-1: level 1 = plane 0 only, level 2 = planes 0 and 1,
  level 3 = all three. The panel polarity is up to the host (invert the levels if the picture is negative).
* The firmware restarts its DMA when a frame stalls for about 40 ms halfway and after about 0.5 s without a frame (it keeps
  showing the last picture; after that the first 8 pixels of the top-left corner blink as a "no data" marker). Do not start a frame 0.4 - 0.6 s after the previous one on firmware built before the stall fix; see
  "Frame synchronisation" below.

Example (Python, Raspberry Pi):

```python
import numpy as np, spidev
spi = spidev.SpiDev(); spi.open(0, 0); spi.max_speed_hz = 8000000; spi.mode = 0

def send(levels, backlight=True):             # levels: uint8 array of 240 rows x 320 columns, values 0..3
    planes = [np.packbits(levels > i, axis=1).reshape(-1) for i in range(3)]
    frame = np.concatenate(planes + [np.array([255 if backlight else 0], np.uint8)])
    for i in range(0, len(frame), 1024):
        spi.xfer2(frame[i:i + 1024].tolist())
```

A complete driver (reset and boot pins, buttons, timing) is `smartmeter/lcd_stm32.py` in the smartmeterdisplay project.

### Files ###

Here is an overview of the files found in this project:

* .gdbinit: contains startup commands for gdb, the debugger.
  If you don't want to use this file, you will have to enter the last two lines
  every time when you start gdb: `target extended localhost:4242` and `load`.
  This file is a copy of the
  [original by Ross Wolin](https://github.com/rowol/stm32_discovery_arm_gcc/blob/master/blinky/.gdbinit).
* Makefile: commented makefile used to compile the GraphicLCDController project.
  You can use this file to see how the whole compilation process works and how
  to use the tools.
* main.c: this is the actual program (with comments).
* stm32\_flash.ld: linker script provided by ST. Contains a description of the
  memory layout used by the Cortex-M4.
* stm32f4xx\_conf.h: this file is used to include the header files of the
  standard peripheral library. It is a configuration file.
  You could include those headers directly in
  main.c, but the peripheral library includes this configuration header
  (stm32f4xx.h includes it conditionally),
  so we must provide it - or else we cannot compile our code against the library.
  This file is provided by ST and is supposed to be adapted to every project.
* system\_stm32f4xx.c: implements intialization code called from the startup file
  startup\_stm32f4xx.s (present in the library).
  This file is provided by ST.

#### Missing files ####

This project does not include the peripheral library used to build the
program. You can however download the library from ST (see link below).
In my setup I have extracted the library in a folder one level above the
"GraphicLCDController" folder. That is I have the following directory structure:


    - stm +
          |- STM32F4-Discovery_FW_V1.1.0/ (In .gitignore)
          |          +
          |          | - Libraries
          |          | - MCD-ST Liberty SW License Agreement 20Jul2011 v0.1.pdf
          |          | - Project
          |          | - Release_Notes.html
          |          | - Utilities
          |          | - _htmresc
          |
          |- GraphicLCDController/ +
                     | - .gdbinit
                     | - Makefile
                     | - Readme.md
                     | - main.c
                     | - stm32_flash.ld
                     | - stm32f4xx_conf.h
                     | - system_stm32f4xx.c

                     
If you search STM32F4-Discovery_FW_V1.1.0 / STM32F4-Discovery_FW_V1.1.0.tar.gz on the web you will find that the library is offered in many projects.

### Notes on this firmware ###

* The display needs the PWM on PD12 (TIM4 channel 1) that `setup_timers.h` starts; a build without it shows a blank screen.
* `setPixel.h`: bounds check is `x>319 || y>239`; gray level 2 sets plane 0 with `|=px`.
* DMA resync (`main.c`, TIM3 interrupt + main loop): see "Frame synchronisation" below.
* The binaries in `GraphicLCDController/` (.bin/.hex/.elf) are built from these sources with arm-gnu-toolchain 13.3 and
  are what runs on the smart meter display (flashed over the UART, see above).

### Tools and software requirements ###

* Boot device in DFU mode:
Can be activated with pins BOOT0=1 and BOOT1=0 at startup. 

Normally you only need to short BOOT1 to ground while pressing reset, after that the device is recognised as a DFU device which can be programmed with DFU-Util.

After that put BOOT0 to ground, when powering up the second led on the STM board should burn.

* Installation of required tools on Ubuntu 16.0.4
```
sudo apt install dfu-util gcc-arm-linux-gnueabi binutils-arm-linux-gnueabi gcc-arm-none-eabi gdb-arm-none-eabi binutils-arm-none-eabi
```
* dfu-util commands:
```
dfu-util -a 0 -s 0x08000000:leave -D graphiclcdcontroller.bin
```
* To compile and send the binary to the stm board do:
```
cd stm/GraphicLCDController
make
dfu-util -a 0 -s 0x08000000:leave -D graphiclcdcontroller.bin
```

#### Building without installing anything (no sudo) ####

If `arm-none-eabi-gcc` is not installed, download the toolchain tarball
("arm-gnu-toolchain-13.3.rel1-x86_64-arm-none-eabi.tar.xz" from developer.arm.com), unpack it anywhere and put its `bin/`
directory on the `PATH`. The ST library (`STM32F4-Discovery_FW_V1.1.0`) is not in this repository (see "Missing files");
if it lives somewhere else, point the Makefile at it:
```
export PATH=/path/to/arm-gnu-toolchain-13.3.rel1-x86_64-arm-none-eabi/bin:$PATH
cd GraphicLCDController
make STM_DIR=/path/to/STM32F4-Discovery_FW_V1.1.0
```
The Makefile passes `--specs=nosys.specs`; without it current toolchains fail to link (`undefined reference to _sbrk/_write`).

#### Flashing from Windows / WSL ####

DFU needs the board's USB port. In WSL the USB device is not visible by default: install
[usbipd-win](https://github.com/dorssel/usbipd-win) on Windows, put the board in DFU mode (see above), then in an
administrator PowerShell: `usbipd list`, `usbipd bind --busid <id>`, `usbipd attach --wsl --busid <id>`
(the DFU device is `0483:df11`). After that `lsusb` and `dfu-util -l` in WSL show it, and `make flash-dfu` works
(`sudo` is needed for USB access unless a udev rule is set up).

#### Flashing over UART (when there is no USB link) ####

The STM32's built-in bootloader also listens on USART1 (PA9 = TX, PA10 = RX). Wire the Raspberry Pi's GPIO14 (TX, pin 8) to PA10,
GPIO15 (RX, pin 10) to PA9 and connect the grounds. The Pi also drives RESET/BOOT0/BOOT1 (GPIO 17/27/22). On the Pi:
`sudo apt install stm32flash`, put `enable_uart=1` and `dtoverlay=miniuart-bt` in `/boot/config.txt` (the bootloader needs even
parity, so the PL011 UART is needed, not the mini UART) and remove `console=serial0,115200` from `/boot/cmdline.txt`. Then set
BOOT0=1, BOOT1=0, pulse reset and run `stm32flash -w graphiclcdcontroller.bin -v /dev/serial0` (this is what `flash_firmware.sh`
in the smartmeterdisplay project does).

#### Frame synchronisation ####

The SPI slave has no frame sync: the DMA buffer is circular and exactly one frame (28801 bytes) long, so a frame that is
cut off halfway rotates every following frame (the picture is shifted vertically). The TIM3 interrupt therefore watches the
DMA counter; when a half received frame makes no progress for about 40 ms the DMA is restarted (`dmaStallResync` in
`main.c`). The idle re-init after about 0.5 s is skipped while a frame is arriving. The Raspberry Pi side additionally
avoids sending a frame 0.38-0.6 s after the previous one (`smartmeter/framing.py` in the smartmeterdisplay project).


### Thanks ###

* Many thanks to [Malkavian](https://github.com/Malkavian). This project has been based on Malkavian 's stm32 blink tutorial at [blinky](https://github.com/Malkavian/tuts/tree/master/stm/blinky)

* Many thanks to [Ross Wolin](https://github.com/rowol) for writting
  [this article](http://www.wolinlabs.com/blog/linux.stm32.discovery.gcc.html)
  where he shows how to use a makefile to build an application on Linux against
  the standard peripheral library for the STM32F4 board.

  The makefile found in this project is based on Ross Wolin's
  [makefile](https://github.com/rowol/stm32_discovery_arm_gcc/blob/master/blinky/Makefile).
