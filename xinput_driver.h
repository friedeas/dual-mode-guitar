// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 friedeas
#ifndef _XINPUT_DRIVER_H_
#define _XINPUT_DRIVER_H_

#include <stdint.h>
#include <stdbool.h>
#include "tusb.h"
#include "device/usbd_pvt.h"

#ifdef __cplusplus
extern "C" {
#endif

// Standard Xbox 360 XInput 20-byte report structure
typedef struct __attribute__((packed)) {
    uint8_t  report_id;      // 0x00
    uint8_t  report_size;    // 0x14 (20 Bytes)
    uint16_t buttons;        // bit mask for frets, strum, start, select
    uint8_t  left_trigger;   // unused (0)
    uint8_t  right_trigger;  // unused (0)
    int16_t  thumb_lx;       // unused (0)
    int16_t  thumb_ly;       // unused (0)
    int16_t  thumb_rx;       // whammy axis (-32768 to +32767)
    int16_t  thumb_ry;       // tilt axis (0 or +32767)
    uint8_t  reserved[6];    // 0x00
} xinput_report_t;

// XInput button bits (Xbox 360 guitar mapping)
#define XINPUT_DPAD_UP     (1 << 0)
#define XINPUT_DPAD_DOWN   (1 << 1)
#define XINPUT_DPAD_LEFT   (1 << 2)
#define XINPUT_DPAD_RIGHT  (1 << 3)
#define XINPUT_START       (1 << 4)
#define XINPUT_BACK        (1 << 5)
#define XINPUT_LEFT_THUMB  (1 << 6)
#define XINPUT_RIGHT_THUMB (1 << 7)
#define XINPUT_LB          (1 << 8)  // Orange Fret
#define XINPUT_RB          (1 << 9)
#define XINPUT_GUIDE       (1 << 10)
#define XINPUT_A           (1 << 12) // Green Fret
#define XINPUT_B           (1 << 13) // Red Fret
#define XINPUT_X           (1 << 14) // Blue Fret
#define XINPUT_Y           (1 << 15) // Yellow Fret

bool tud_xinput_send_report(const xinput_report_t *report);
const usbd_class_driver_t *usbd_app_driver_get_cb(uint8_t *driver_count);

#ifdef __cplusplus
}
#endif

#endif