/******************************************************************************
 * 
 * Project:  Graphic LCD Controller using ARM STM32F4
 * Purpose:  Drive monochrome LCD graphic screens of 320x240 pixels
 * Author:   Maarten Plieger
 * Date:     2018-03-04
 *
 ******************************************************************************
 *
 * Copyright 2013, Maarten Plieger
 *
 * Licensed under the Apache License, Version 2.0 (the "License");
 * you may not use this file except in compliance with the License.
 * You may obtain a copy of the License at
 * 
 *      http://www.apache.org/licenses/LICENSE-2.0
 * 
 * Unless required by applicable law or agreed to in writing, software
 * distributed under the License is distributed on an "AS IS" BASIS,
 * WITHOUT WARRANTIES OR CONDITIONS OF ANY KIND, either express or implied.
 * See the License for the specific language governing permissions and
 * limitations under the License.
 * 
 ******************************************************************************/

#include "stm32f4_discovery.h"
#include "stm32f4xx_tim.h"
#include "misc.h"
#include <stm32f4xx_spi.h>

/* Port mappings */
#define LCD_D0 GPIO_Pin_0
#define LCD_D1 GPIO_Pin_1
#define LCD_D2 GPIO_Pin_2
#define LCD_D3 GPIO_Pin_3
#define LCD_FLM GPIO_Pin_4
#define LCD_BACKLIGHT_LEDA GPIO_Pin_5 // Low is on, On the display resistor R27 is removed and replaced by transistor BC557 with a resistor of 470 Ohm to base
#define LCD_LP GPIO_Pin_6
#define LCD_CP GPIO_Pin_7

/* Gray levels. With -DGRAY8 (the Makefile's default): 8 levels. The frame is 3 bit planes (28801 bytes) that hold the level as a
 * binary number: plane 0 = bit 2 (MSB), plane 1 = bit 1, plane 2 = bit 0. The interrupt expands each line into 7 passes
 * (a pixel is lit in a pass if its level > the threshold of that pass), so the panel is refreshed with 7 passes of 240 lines
 * (about 33 Hz).
 * Without it (make GRAY8=0): 4 levels, the 3 bit planes are in "thermometer" code (a pixel is lit in plane k if its level > k)
 * and the panel is refreshed with 3 passes of 240 lines (about 40 Hz). */
#ifdef GRAY8
#define GRAY_PASSES 7
#else
#define GRAY_PASSES 3
#endif

/* Timer clocks (120 MHz) per line. 4 levels: 4096 = 34 us per line. 8 levels: 2048, which is shorter than the line interrupt itself,
 * so the lines follow each other as fast as the interrupt runs. The interrupt takes that long because of the data clock: CP_NOPS
 * sets the pulse width of that clock. With CP_NOPS 24 a line takes 23.8 us (40 ms for the 7 passes, 25 Hz), with 16 (the default
 * of the 8-level build) about 18 us (30 ms, 33 Hz). The faster refresh makes the panel lighter, which the contrast PWM on PD12
 * makes up for: CONTRAST_PWM 126 instead of 110 (tested by eye: 110 too light, 125 a tad light, 128 and 130 a tad dark, 150 far too dark). */
#ifdef GRAY8
#ifndef CP_NOPS
#define CP_NOPS 16
#endif
#ifndef CONTRAST_PWM
#define CONTRAST_PWM 126
#endif
#endif
#ifndef LINE_CLOCKS
#ifdef GRAY8
#define LINE_CLOCKS 2048
#else
#define LINE_CLOCKS 4096
#endif
#endif
/* Define frame buffer */
#define DMAbufferSizeRx (((320*240*3)/8) + 1)
uint8_t dmaisactive = 0;
__IO uint8_t lcdDataArray[DMAbufferSizeRx];

/* Helper functions */
#include "spi_dma.h"
#include "rcc_set_frequency.h"
#include "setup_ports.h"
#include "setup_timers.h"
#include "setPixel.h"

/* Global variables */
uint8_t dmatimehasreachedtreshold = 0;
uint8_t dmatimehastresholdtriggered = 0;
/* Frame resync: the DMA buffer is circular and exactly one frame long, so if a
 * frame is cut off halfway (SPI byte lost, master restarted, idle re-init in the
 * middle of a frame) all following frames are rotated in the buffer (the picture
 * is shifted vertically). Detect "transfer stopped halfway" and restart the DMA
 * so the write pointer is back at byte 0. */
static volatile uint8_t dmaStallResync = 0;
static volatile uint8_t dmaMidFrame = 0;
static uint16_t dmaLastNdtr = DMAbufferSizeRx;
/* The two time-outs: a frame that makes no progress for about 40 ms, and no complete frame for about 0.52 s. */
#ifdef GRAY8
/* the time between line interrupts is not fixed here, so they are measured in ticks of TIM5 (120 MHz) */
#define STALL_TICKS 4800000UL
#define IDLE_TICKS  62400000UL
static uint32_t dmaStallSince = 0;
static uint32_t dmaLastFrameTick = 0;
#else
/* counted in line interrupts (40 ms = 1200 lines of 4097 clocks) and in refreshes (0.52 s = 21 refreshes of 3 passes) */
#define DMA_STALL_LINES ((1200UL * 4097UL) / (LINE_CLOCKS + 1UL))
#define IDLE_REFRESHES (62400000UL / ((LINE_CLOCKS + 1UL) * 240UL * GRAY_PASSES))
static uint16_t dmaStallLines = 0;
static uint16_t dmatimer1 = 0;
#endif
static uint16_t lcdYCounter = 0;
static uint8_t lcdCmd = LCD_BACKLIGHT_LEDA;

/* Set init image on screen, used to display something after reset */
void setInitDisplayImage () {
  int x, y;
#ifdef GRAY8
  const int top = 7;           /* levels 0..7 */
#else
  const int top = 3;           /* levels 0..3 */
#endif
  for(y=0;y<239;y++){
    for(x=0;x<320;x++){
      setPixel(x,y,x*(top+1)/320);
    }
  }
  for(y=10;y<200;y++){
    setPixel(y,y,top);
    setPixel(y,239-y,top);
    setPixel(319-y,y,top);
    setPixel(319-y,239-y,top);
  }
  for(x=0;x<320;x++){
    setPixel(x,0,top);
  }
}

#ifdef ISR_STATS
/* Measurement build (make EXTRA_DEFS=-DISR_STATS): TIM5 runs free at the timer clock (120 MHz, same as TIM3) and the line interrupt
 * records how long it takes and how far apart the interrupts are. Read the variables from RAM (see tools/isr_stats.sh in smartmeterdisplay). */
volatile uint32_t dbgCount = 0, dbgIsrSum = 0, dbgIsrMax = 0, dbgPeriodSum = 0, dbgLastEntry = 0, dbgTim3Arr = 0;
#endif

/* Housekeeping that has to run regularly: restart the DMA when a frame stalls or after a pause, and apply the backlight byte of the
 * last frame. The 4 level firmware calls this from the main loop. The 8 level interrupt is so heavy that the main loop gets (almost)
 * no CPU time, which left the backlight off, so there it is called at the end of every line interrupt. */
static void service(void) {
  if (dmaStallResync) {
    /* A frame stopped halfway: restart DMA so the next frame starts at byte 0 */
    dmaStallResync = 0;
    DMAconfig();
    init_SPI1();
    dmaLastNdtr = DMAbufferSizeRx;
  } else if (dmatimehasreachedtreshold == 1 && dmatimehastresholdtriggered == 0 && !dmaMidFrame){
    /* Idle re-init, never in the middle of a frame (that rotated the picture) */
    dmatimehastresholdtriggered = 1; 
    DMAconfig();
    init_SPI1();
    dmaLastNdtr = DMAbufferSizeRx;
  } else {
    /* Last byte controlls backlight of screen (0 is off, 255 is on) */
    if(lcdDataArray[DMAbufferSizeRx - 1] == 0) {
      lcdCmd |= LCD_BACKLIGHT_LEDA;
    } else {
      lcdCmd &= ~LCD_BACKLIGHT_LEDA;
    }
  }
}

/* Interrupt handler from timer */
#ifdef GRAY8
__attribute__((optimize("O2")))
#endif
void TIM3_IRQHandler(void) {
#ifndef GRAY8
  uint16_t lcdDataPointer;
  uint8_t lcdDataTemp;
#endif
  uint8_t lcdXCounter;
#ifdef ISR_STATS
  uint32_t statsT0 = TIM5->CNT;
  if (dbgCount > 0) dbgPeriodSum += statsT0 - dbgLastEntry;
  dbgLastEntry = statsT0;
#endif

  if (TIM_GetITStatus(TIM3, TIM_IT_CC1) != RESET) {
    TIM_ClearITPendingBit(TIM3, TIM_IT_CC1);
  }

  {
    uint16_t ndtr = DMA_GetCurrDataCounter(DMA2_Stream2);
    dmaMidFrame = (ndtr != DMAbufferSizeRx);
#ifdef GRAY8
    uint32_t now = TIM5->CNT;
    if (ndtr != DMAbufferSizeRx && ndtr == dmaLastNdtr) {
      if ((now - dmaStallSince) > STALL_TICKS) { dmaStallResync = 1; dmaStallSince = now; }
    } else {
      dmaStallSince = now;
    }
#else
    if (ndtr != DMAbufferSizeRx && ndtr == dmaLastNdtr) {
      if (++dmaStallLines > DMA_STALL_LINES) { dmaStallResync = 1; dmaStallLines = 0; }
    } else {
      dmaStallLines = 0;
    }
#endif
    dmaLastNdtr = ndtr;
  }

  if ((lcdYCounter % 240) == 0){
    /* Write scan start up pulse, Latch one vertical line in */
    GPIO_SetBits  (GPIOD, LCD_FLM); // FLM High
    GPIO_SetBits  (GPIOD, LCD_LP);  // Latch High
    GPIO_ResetBits(GPIOD, LCD_LP);  // Latch low
    GPIO_ResetBits(GPIOD, LCD_FLM); // FLM low
  }
  
#ifdef GRAY8
  {
    /* Pass k = lcdYCounter / 240, line = lcdYCounter % 240. The frame holds 3 binary planes (bit 2, 1, 0 of the level). */
    uint16_t pass = lcdYCounter / 240;
    uint16_t line = lcdYCounter - pass * 240;
    const __IO uint8_t *p2 = &lcdDataArray[line * (320/8)];       /* plane 0: bit 2 (MSB) */
    const __IO uint8_t *p1 = p2 + 320*240/8;                       /* plane 1: bit 1 */
    const __IO uint8_t *p0 = p1 + 320*240/8;                       /* plane 2: bit 0 */
/* The data clock written straight to the port, with a fixed delay of CP_NOPS instructions per half period. The function calls this
 * replaces (GPIO_Write, GPIO_ResetBits at -O0) made a nibble take 0.48 us and the whole line interrupt 38 us. Data and clock rise
 * together and the data stays until the next nibble, as before: the panel takes the data at the falling edge of CP. */
#define NOPS_(n) __asm__ volatile (".rept " #n "\n\tnop\n\t.endr")
#define NOPS(n) NOPS_(n)       /* (one level more, so that CP_NOPS is replaced by its value first) */
#define SEND_NIBBLE(v) do { \
      GPIOD->ODR = ((v) & 15) | lcdCmd | LCD_CP; NOPS(CP_NOPS); \
      GPIOD->BSRRH = LCD_CP; NOPS(CP_NOPS); } while (0)
#define SEND_LINE(EXPR) \
    for(lcdXCounter=0;lcdXCounter<320/8;lcdXCounter++) { \
      uint8_t b2 = p2[lcdXCounter], b1 = p1[lcdXCounter], b0 = p0[lcdXCounter]; \
      uint8_t memData = (EXPR); \
      memData = ((memData << 4) | (memData >> 4)); \
      SEND_NIBBLE(memData); \
      SEND_NIBBLE(memData >> 4); \
    }
    /* The passes are done in the order of thresholds 0,5,2,4,1,6,3 (a pixel is lit in a pass if its level > threshold) instead of
     * 0..6: that spreads the on-time of every gray level over the refresh, which flickers much less. */
    switch (pass) {
      case 0:  SEND_LINE(b2 | b1 | b0);        break;   /* level > 0 */
      case 1:  SEND_LINE(b2 & b1);             break;   /* level > 5 */
      case 2:  SEND_LINE(b2 | (b1 & b0));      break;   /* level > 2 */
      case 3:  SEND_LINE(b2 & (b1 | b0));      break;   /* level > 4 */
      case 4:  SEND_LINE(b2 | b1);             break;   /* level > 1 */
      case 5:  SEND_LINE(b2 & b1 & b0);        break;   /* level > 6 */
      default: SEND_LINE(b2);                  break;   /* level > 3 */
    }
  }
#else
  lcdDataPointer = lcdYCounter * (320/8);
  
  for(lcdXCounter=0;lcdXCounter<320/8;lcdXCounter++) {
    uint8_t memData = lcdDataArray[lcdDataPointer++];
    memData = ((memData << 4) | (memData >> 4));
    lcdDataTemp = (memData&15)     |lcdCmd|LCD_CP;
    GPIO_Write(GPIOD,  lcdDataTemp);
    GPIO_ResetBits(GPIOD,   LCD_CP); 
    lcdDataTemp = ((memData>>4)&15)|lcdCmd|LCD_CP;
    GPIO_Write(GPIOD,  lcdDataTemp);
    GPIO_ResetBits(GPIOD,   LCD_CP); 
  }
#endif
  GPIO_SetBits(GPIOD,   LCD_LP);  // Latch High
  GPIO_ResetBits(GPIOD, LCD_LP);  // Latch low
   
  lcdYCounter++; 
  if (lcdYCounter>=240*GRAY_PASSES) {
    lcdYCounter = 0;
#ifdef GRAY8
    if(dmaisactive == 1) {
      dmaisactive = 0;
      dmaLastFrameTick = TIM5->CNT;
      dmatimehasreachedtreshold = 0;
      dmatimehastresholdtriggered = 0;
    } else if(dmatimehasreachedtreshold == 0 && (TIM5->CNT - dmaLastFrameTick) > IDLE_TICKS) {
      dmatimehasreachedtreshold = 1;
    }
#else
    if(dmaisactive == 1) {
      dmaisactive = 0;
      dmatimer1 = 0;
      dmatimehasreachedtreshold = 0;
      dmatimehastresholdtriggered = 0;
    } else if(dmatimehasreachedtreshold == 0) {
      dmatimer1++;
      if(dmatimer1>=IDLE_REFRESHES)dmatimehasreachedtreshold = 1;
    }
#endif
  }
#ifdef GRAY8
  service();
#endif
#ifdef ISR_STATS
  {
    uint32_t d = TIM5->CNT - statsT0;
    dbgIsrSum += d;
    if (d > dbgIsrMax && dbgCount > 100) dbgIsrMax = d;     /* (not the first lines: DMA re-init may take longer) */
    dbgCount++;
    dbgTim3Arr = TIM3->ARR;
  }
#endif
}

/* Entry point of program */
int main(void) {
  uint8_t byteCounter = 0;
  rcc_set_frequency(SYSCLK_240_MHZ);
  setup_ports();
  setInitDisplayImage();
  DMAconfig();
  init_SPI1();
  setup_timers();    

  while(1){
#ifndef GRAY8
    service();
#endif
    /* Blink status led on development board to indicate flashing went OK*/
    if(byteCounter>128)GPIO_ResetBits(GPIOE, 1); else GPIO_SetBits(GPIOE, 1); 
    byteCounter++;
  } 
  return 0;
}
