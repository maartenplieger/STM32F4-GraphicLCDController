# Wiring

Electrical connections of the LCD controller: a Raspberry Pi Zero 2 W as host, the STM32F407 board and the 320x240 LCD.
The application on top (pages, buttons) is not part of this project; it is in
[smartmeterdisplay](https://github.com/maartenplieger/smartmeterdisplay).
Signal names and pins are taken from the software (`main.c`, `setup_timers.h`, `spi_dma.h`) and from a Raspberry Pi that drives
the board; the physical wiring was not re-measured, except that the UART link (USART1, PA9/PA10, confirmed)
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

Everything is 3.3 V logic.

Modes (set by the host before every start):

| Mode | BOOT0 | BOOT1 | then |
|---|---|---|---|
| Normal | low | high | pulse reset, wait 1 s, send frames over SPI |
| Bootloader | high | low | pulse reset, flash over the UART |

## STM32 board to the LCD

![STM32 to LCD](stm32-lcd.svg)

| STM32 pin | LCD signal | Purpose |
|---|---|---|
| PD0 - PD3 | D0 - D3 | 4-bit data bus, every byte is sent as high nibble first, then low nibble |
| PD4 | FLM | first line marker, pulsed before line 0 of each pass |
| PD6 | LP | line pulse, latches the 320 pixels of a line |
| PD7 | CP | data clock, one pulse per nibble |
| PD5 | backlight | through 470 ohm to the base of a BC557 (PNP) that replaced resistor R27 on the LCD module; low = on |
| PD12 | contrast / bias | PWM from TIM4 channel 1, duty 126/500 (4-level firmware: 110/500); the display shows nothing without it |
| GND | GND | common ground |

The panel has no controller of its own. A TIM3 interrupt sends one line at a time; the 8 gray levels come from 7 passes of
240 lines per refresh (about 18 us per line, 30 ms per refresh). The 4-level firmware makes 3 passes, one per bit plane
(34 us per line, 25 ms per refresh).

Open points: the pin numbers of the LCD connector are not in these sources, check them in the module's datasheet; the exact
circuit behind PD12 (contrast voltage) is not documented here either.

## Newhaven NHD-320240WG-ATMI-TZ#

The [NHD-320240WG-ATMI-TZ#](https://www.mouser.com/datasheet/2/291/NHD_320240WG_ATMI_TZ-940817.pdf) (Newhaven Display,
sold by e.g. RS and Mouser) has the same interface as the panel above: 320x240 STN, no controller, NT7086 drivers,
1/240 duty and a 4-bit bus with FLM, LP and CP. The firmware and the SPI protocol need no change. It generates the alternating
M signal itself and its negative LCD voltage (VEE, about -25 V) on the module, with temperature compensation.

Differences from the panel above:

* The logic supply is **5 V**. The datasheet asks for at least 0.8 x VDD = 4.0 V for a high input, so the STM32's 3.3 V outputs are
  out of spec. In practice 3.3 V logic drives these 5 V panels fine, so the signals are wired straight to the STM32. If you see
  garbled or shifted lines, put a 74HCT245 (powered from 5 V) between PD0-PD4/PD6/PD7 and the panel.
* **DISPOFF** (pin 5) is active low: the screen stays blank unless it is high. Tie it to VDD.
* **Contrast** is set with a potentiometer, not with the PWM on PD12. Leave PD12 unconnected: the firmware still generates the PWM,
  which does no harm.
* The **backlight** is a white LED of 128 mA at 3.5 V (96-160 mA) on a separate 3-pin JST XHP connector. It has no current-limiting
  resistor of its own, and the BC557 trick from above does not apply (see below).
* It is an **STN negative** (blue) panel: if the picture is inverted, invert the gray levels on the host.

### LCD connector (14-pin FFC, 1.25 mm pitch, e.g. Molex 0039532144)

| Pin | Signal | Connect to | Note |
|---|---|---|---|
| 1 | DB0 | PD0 | |
| 2 | DB1 | PD1 | |
| 3 | DB2 | PD2 | |
| 4 | DB3 | PD3 | |
| 5 | DISPOFF | +5 V through 10 kOhm | active low, low = display off |
| 6 | FLM | PD4 | |
| 7 | NC | - | |
| 8 | LP | PD6 | |
| 9 | CP | PD7 | |
| 10 | VDD | +5 V | logic, 100 mA typical, 150 mA maximum |
| 11 | VSS | GND | common with the STM32 ground |
| 12 | VEE | one end of the contrast pot | **output** of the module, about -25 V; connect nothing else to it |
| 13 | V0 | wiper of the contrast pot | about -18.6 V |
| 14 | FGND | - | not connected |

Contrast: a 10-20 kOhm potentiometer between VDD (pin 10) and VEE (pin 12), with the wiper on V0 (pin 13). Start with
VDD - V0 at about 23.6 V (the datasheet allows 23-24.2 V, so V0 at about -18.6 V) and then adjust by eye with the gray levels showing. The 4-level and
8-level builds refresh at different rates, so they may need a slightly different setting.

### Backlight (JST XHP-3)

| Pin | Wire | Signal |
|---|---|---|
| 1 | red | A, LED anode |
| 3 | white | K, LED cathode |

The firmware drives PD5 push-pull at 3.3 V, low = on. A PNP from the 5 V rail, as on the old panel, cannot be switched off by a
3.3 V high level, so use a low-side switch instead:

    +5 V --- 12 Ohm (0.5 W) --- A (pin 1)   K (pin 3) --- drain
                                                         N-MOSFET, logic level (e.g. AO3400A)
    PD5 --- 100 Ohm --- gate,  gate --- 100 kOhm --- GND,  source --- GND

12 Ohm gives about (5 - 3.5) / 12 = 125 mA; check the current once and change the resistor if it is above 160 mA. With this
circuit the backlight is **on when PD5 is high**, the opposite of the old panel. The firmware needs no change for this: let the host
invert the backlight byte (send 0 for on, 255 for off). The firmware starts with PD5 high, so the backlight is on from power-up until the first frame arrives.

Power: 5 V for the logic (up to 150 mA) and the backlight (up to 160 mA), about 0.3 A in all; the Raspberry Pi's 5 V rail can supply
that.

Bit order: the firmware sends every byte high nibble first on PD0-PD3, the same as for the panel above. If every group of 4 pixels
appears mirrored on this panel, reverse D0-D3 (swap the wires to pins 1-4, or reverse the bits in the line interrupt).

## Photos of the hardware

Top of the STM32F407 board (diymroe): USB connector, the two LEDs, reset and user buttons, BOOT0/BOOT1 pads with the wires from the Pi.

![STM32 board, top](photos/stm32-board-top.jpg)

Bottom of the board (DIY MORE STM32-407): pin labels in the silkscreen, including the UART1 block (PA9/TX, PA10/RX) used for
flashing, SWD (PA13/DIO, PA14/CLK), IIC1 (PB6/SCL, PB7/SDA), and the wires to the Pi and to the LCD module.

![STM32 board, bottom with wiring](photos/stm32-board-bottom-wiring.jpg)
