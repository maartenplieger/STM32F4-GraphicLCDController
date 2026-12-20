# Wiring

Electrical connections of the smart meter display: Raspberry Pi Zero 2 W, STM32F407 board and the 320x240 LCD.
Signal names and pins are taken from the software (`main.c`, `setup_timers.h`, `spi_dma.h` here and `smartmeter/lcd_stm32.py`
in the smartmeterdisplay project); the physical wiring was not re-measured, except that the UART link (USART1, PA9/PA10, confirmed)
is proven by flashing the board with `stm32flash`.

## Raspberry Pi to STM32 board

![Raspberry Pi to STM32](pi-stm32.svg)

| Pi (BCM / header pin) | STM32 pin | Purpose |
|---|---|---|
| GPIO11 SCLK / 23 | PA5 SPI1_SCK | SPI clock (mode 0, Pi is master, STM32 slave, 8 MHz works) |
| GPIO10 MOSI / 19 | PA7 SPI1_MOSI | the frame: 3 bit planes of 9600 bytes + 1 backlight byte |
| GPIO9 MISO / 21 | PA6 SPI1_MISO | not needed |
| GPIO8 CE0 / 24 | PA4 SPI1_NSS | not connected, the firmware uses software NSS |
| GPIO17 / 11 | NRST | reset (active low) |
| GPIO27 / 13 | BOOT0 | low = run firmware, high at reset = bootloader |
| GPIO22 / 15 | BOOT1 (PB2) | high in normal mode, low for the bootloader |
| GPIO14 TXD / 8 | PA10 USART1_RX | flashing with `stm32flash` |
| GPIO15 RXD / 10 | PA9 USART1_TX | flashing with `stm32flash` |
| GND / 6 | GND | common ground |

Everything is 3.3 V logic. The three case buttons are only on the Pi: 3.3 V (pin 1) through a switch to the GPIO, the Pi enables an
internal pull-down on each input (debounced by sampling, see `smartmeter/buttons.py`):

| Button | Pi (BCM / header pin) | Function |
|---|---|---|
| red | GPIO12 / 32 | backlight off (any press switches it on for 60 s) |
| blue | GPIO25 / 22 | next variant of the current section (zoom levels, administration page) |
| yellow | GPIO24 / 18 | next section (electricity, gas, weather) |

Modes (set by the Pi before every start, see `lcd_stm32.py` and `flash_firmware.sh`):

| Mode | BOOT0 | BOOT1 | then |
|---|---|---|---|
| Normal | low | high | pulse reset, wait 1 s, send frames over SPI |
| Bootloader | high | low | pulse reset, flash over the UART |

## STM32 board to the LCD

![STM32 to LCD](stm32-lcd.svg)

| STM32 pin | LCD signal | Purpose |
|---|---|---|
| PD0 - PD3 | D0 - D3 | 4-bit data bus, every byte is sent as high nibble first, then low nibble |
| PD4 | FLM | first line marker, pulsed before line 0 of each bit plane |
| PD6 | LP | line pulse, latches the 320 pixels of a line |
| PD7 | CP | data clock, one pulse per nibble |
| PD5 | backlight | through 470 ohm to the base of a BC557 (PNP) that replaced resistor R27 on the LCD module; low = on |
| PD12 | contrast / bias | PWM from TIM4 channel 1, duty 110/500; the display shows nothing without it |
| GND | GND | common ground |

The panel has no controller of its own. TIM3 interrupts every 4097 clocks (about 34 us) and sends one line; 3 bit planes of
240 lines are drawn per refresh (720 lines, about 25 ms), which gives the 4 gray levels.

Open points: the pin numbers of the LCD connector are not in these sources, check them in the module's datasheet; the exact
circuit behind PD12 (contrast voltage) is not documented here either.

## Photos of the hardware

Top of the STM32F407 board (diymroe): USB connector, the two LEDs, reset and user buttons, BOOT0/BOOT1 pads with the wires from the Pi.

![STM32 board, top](photos/stm32-board-top.jpg)

Bottom of the board (DIY MORE STM32-407): pin labels in the silkscreen, including the UART1 block (PA9/TX, PA10/RX) used for
flashing, SWD (PA13/DIO, PA14/CLK), IIC1 (PB6/SCL, PB7/SDA), and the wires to the Pi and to the LCD module.

![STM32 board, bottom with wiring](photos/stm32-board-bottom-wiring.jpg)
