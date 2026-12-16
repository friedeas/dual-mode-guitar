// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 friedeas
#include "xinput_driver.h"
#include <string.h>

static uint8_t ep_in = 0;
static uint8_t ep_out = 0;
static uint8_t out_buf[32];

static void xinput_init(void) {}
static void xinput_reset(uint8_t rhport) {
    (void)rhport;
    ep_in = 0;
    ep_out = 0;
}

static uint16_t xinput_open(uint8_t rhport, tusb_desc_interface_t const *itf_desc, uint16_t max_len) {
    // Vendor-specific XInput class (0xFF, subclass 0x5D, protocol 0x01)
    TU_VERIFY(itf_desc->bInterfaceClass == 0xFF &&
              itf_desc->bInterfaceSubClass == 0x5D &&
              itf_desc->bInterfaceProtocol == 0x01, 0);

    uint16_t drv_len = sizeof(tusb_desc_interface_t);
    uint8_t const *p_desc = tu_desc_next(itf_desc);

    // Skip the unknown 17-byte XInput function descriptor
    if (tu_desc_type(p_desc) == 0x21) {
        drv_len += tu_desc_len(p_desc);
        p_desc = tu_desc_next(p_desc);
    }

    // Open the endpoints (IN & OUT)
    for (uint8_t i = 0; i < itf_desc->bNumEndpoints; i++) {
        tusb_desc_endpoint_t const *ep_desc = (tusb_desc_endpoint_t const *)p_desc;
        TU_ASSERT(usbd_edpt_open(rhport, ep_desc), 0);
        if (tu_edpt_dir(ep_desc->bEndpointAddress) == TUSB_DIR_IN) {
            ep_in = ep_desc->bEndpointAddress;
        } else {
            ep_out = ep_desc->bEndpointAddress;
            usbd_edpt_xfer(rhport, ep_out, out_buf, sizeof(out_buf));
        }
        drv_len += tu_desc_len(ep_desc);
        p_desc = tu_desc_next(p_desc);
    }
    return drv_len;
}

static bool xinput_control_xfer_cb(uint8_t rhport, uint8_t stage, tusb_control_request_t const *request) {
    (void)rhport; (void)stage; (void)request;
    return true;
}

static bool xinput_xfer_cb(uint8_t rhport, uint8_t ep_addr, xfer_result_t result, uint32_t xferred_bytes) {
    (void)result; (void)xferred_bytes;
    if (ep_addr == ep_out) {
        // Acknowledge LED/rumble packets from the host and prepare the next transfer
        usbd_edpt_xfer(rhport, ep_out, out_buf, sizeof(out_buf));
    }
    return true;
}

bool tud_xinput_send_report(const xinput_report_t *report) {
    if (!tud_ready() || ep_in == 0 || usbd_edpt_busy(0, ep_in)) {
        return false;
    }
    return usbd_edpt_xfer(0, ep_in, (uint8_t *)report, sizeof(xinput_report_t));
}

static const usbd_class_driver_t xinput_driver = {
#if CFG_TUSB_DEBUG >= 2
    .name = "XINPUT",
#endif
    .init             = xinput_init,
    .reset            = xinput_reset,
    .open             = xinput_open,
    .control_xfer_cb  = xinput_control_xfer_cb,
    .xfer_cb          = xinput_xfer_cb,
    .sof              = NULL
};

const usbd_class_driver_t *usbd_app_driver_get_cb(uint8_t *driver_count) {
    *driver_count = 1;
    return &xinput_driver;
}