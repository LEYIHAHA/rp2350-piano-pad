/*
 * Board definition: EETree STEP-RP2350B core board + "电子琴拓展版" (piano expansion board)
 *
 * MCU: RP2350B (QFN-80, 48 GPIO, 520KB SRAM), 2MB QSPI flash (P25Q16H)
 *
 * This header is picked up by the Pico SDK via PICO_BOARD / PICO_BOARD_HEADER_DIRS.
 */
#ifndef _BOARDS_PIANO_RP2350B_H
#define _BOARDS_PIANO_RP2350B_H

pico_board_cmake_set(PICO_PLATFORM, rp2350)

// For board detection
#define PIANO_RP2350B

// RP2350 in the B (48 GPIO) package
#define PICO_RP2350A 0

// Crystal is 12 MHz on the STEP-RP2350B board
#ifndef PICO_XOSC_STARTUP_DELAY_MULTIPLIER
#define PICO_XOSC_STARTUP_DELAY_MULTIPLIER 64
#endif

// --- UART (only used for the default UART, stdio itself is routed to USB CDC) ---
#ifndef PICO_DEFAULT_UART
#define PICO_DEFAULT_UART 0
#endif
#ifndef PICO_DEFAULT_UART_TX_PIN
#define PICO_DEFAULT_UART_TX_PIN 0
#endif
#ifndef PICO_DEFAULT_UART_RX_PIN
#define PICO_DEFAULT_UART_RX_PIN 1
#endif

// D12 is the single green LED on GPIO3 (through 1k to GND)
#ifndef PICO_DEFAULT_LED_PIN
#define PICO_DEFAULT_LED_PIN 3
#endif

// KXTJ3-1057 accelerometer sits on I2C1 (not used by this project)
#ifndef PICO_DEFAULT_I2C
#define PICO_DEFAULT_I2C 1
#endif
#ifndef PICO_DEFAULT_I2C_SDA_PIN
#define PICO_DEFAULT_I2C_SDA_PIN 22
#endif
#ifndef PICO_DEFAULT_I2C_SCL_PIN
#define PICO_DEFAULT_I2C_SCL_PIN 23
#endif

// 2 MB QSPI flash (P25Q16H)
pico_board_cmake_set_default(PICO_FLASH_SIZE_BYTES, 2097152)
#ifndef PICO_FLASH_SIZE_BYTES
#define PICO_FLASH_SIZE_BYTES (2 * 1024 * 1024)
#endif

// RP2350 silicon revision support
pico_board_cmake_set_default(PICO_RP2350_A2_SUPPORTED, 1)
#ifndef PICO_RP2350_A2_SUPPORTED
#define PICO_RP2350_A2_SUPPORTED 1
#endif

#endif
