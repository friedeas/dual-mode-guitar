// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 friedeas
#include "tusb.h"

tusb_desc_device_t const desc_device = {
    .bLength            = sizeof(tusb_desc_device_t),
    .bDescriptorType    = TUSB_DESC_DEVICE,
    .bcdUSB             = 0x0200,
    .bDeviceClass       = 0xFF,
    .bDeviceSubClass    = 0xFF,
    .bDeviceProtocol    = 0xFF,
    .bMaxPacketSize0    = CFG_TUD_ENDPOINT0_SIZE,
    .idVendor           = 0x045E, // Standard XInput VID for native driver recognition
    .idProduct          = 0x028E, // Standard XInput PID
    .bcdDevice          = 0x0114,
    .iManufacturer      = 0x01,
    .iProduct           = 0x02,
    .iSerialNumber      = 0x03,
    .bNumConfigurations = 0x01
};

uint8_t const *tud_descriptor_device_cb(void) {
    return (uint8_t const *)&desc_device;
}

// Configuration descriptor with subtype 0x06 (guitar) and bInterval = 1 (1000 Hz)
uint8_t const desc_configuration[] = {
    // Configuration Descriptor
    0x09, 0x02, 0x31, 0x00, 0x01, 0x01, 0x00, 0x80, 0xFA,

    // Interface Descriptor (9 Bytes)
    0x09, 0x04, 0x00, 0x00, 0x02, 0xFF, 0x5D, 0x01, 0x00,

    // XInput Proprietary Descriptor (17 Bytes) - Byte 4 = 0x06 (Guitar Subtype)
    0x11, 0x21, 0x00, 0x01, 0x06, 0x25, 0x81, 0x14, 0x00, 0x00, 0x00, 0x00, 0x13, 0x02, 0x08, 0x00, 0x00,

    // Endpoint IN Descriptor (7 Bytes) - bInterval = 0x01 -> 1000 Hz Polling
    0x07, 0x05, 0x81, 0x03, 0x20, 0x00, 0x01,

    // Endpoint OUT Descriptor (7 Bytes)
    0x07, 0x05, 0x02, 0x03, 0x20, 0x00, 0x08
};

uint8_t const *tud_descriptor_configuration_cb(uint8_t index) {
    (void)index;
    return desc_configuration;
}

char const *string_desc_arr[] = {
    (const char[]){0x09, 0x04}, // 0: English
    "Custom DIY Controller",    // 1: Manufacturer
    "Dual-Mode Guitar",         // 2: Product
    "PS2-USB-RP2040",           // 3: Serial
};

static uint16_t _desc_str[32];

uint16_t const *tud_descriptor_string_cb(uint8_t index, uint16_t langid) {
    (void)langid;
    uint8_t chr_count;
    if (index == 0) {
        memcpy(&_desc_str[1], string_desc_arr[0], 2);
        chr_count = 1;
    } else {
        if (index >= sizeof(string_desc_arr) / sizeof(string_desc_arr[0])) return NULL;
        const char *str = string_desc_arr[index];
        chr_count = strlen(str);
        if (chr_count > 31) chr_count = 31;
        for (uint8_t i = 0; i < chr_count; i++) _desc_str[1 + i] = str[i];
    }
    _desc_str[0] = (TUSB_DESC_STRING << 8) | (2 * chr_count + 2);
    return _desc_str;
}