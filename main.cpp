// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 friedeas
#include <stdio.h>
#include <string.h>
#include "pico/stdlib.h"
#include "pico/bootrom.h"
#include "hardware/pio.h"
#include "hardware/adc.h"
#include "hardware/uart.h"
#include "tusb.h"
#include "xinput_driver.h"
#include "ps2_slave.pio.h"

// 1 = debug log of the PS2 mode on UART0 (GP0 = TX, 115200 baud, 8N1).
// Set to 0 for the final firmware.
#define PS2_DEBUG_LOG 0

// --- RESERVED PINS (XLR / DPDT) ---
// XLR pin 2 = supply to VSYS (5 V USB / 3.3 V PS2), GND via the XLR shell.
constexpr uint PIN_PS2_DATA = 16; // XLR pin 3 (via DPDT)
constexpr uint PIN_PS2_CMD  = 17; // XLR pin 4 (via DPDT)
constexpr uint PIN_PS2_ATT  = 18; // XLR pin 5 (tied to GND in the USB plug; 1 kOhm series resistor in the guitar)
constexpr uint PIN_PS2_CLK  = 19; // XLR pin 6
constexpr uint PIN_PS2_ACK  = 20; // XLR pin 1 (open-drain, ACK)

// Extra BOOTSEL button: GP21 to GND
constexpr uint PIN_BOOT_BUTTON = 21;

// --- GUITAR INPUTS ---
constexpr uint PIN_FRET_GREEN  = 2;
constexpr uint PIN_FRET_RED    = 3;
constexpr uint PIN_FRET_YELLOW = 4;
constexpr uint PIN_FRET_BLUE   = 5;
constexpr uint PIN_FRET_ORANGE = 6;
constexpr uint PIN_STRUM_UP    = 7;
constexpr uint PIN_STRUM_DOWN  = 8;
constexpr uint PIN_START       = 9;
constexpr uint PIN_SELECT      = 10;
constexpr uint PIN_TILT        = 11;
constexpr uint PIN_WHAMMY_ADC  = 26; // ADC0

// --- STATUS LEDS ---
constexpr uint PIN_LED_INT     = 25; // Onboard Pico LED (debug feedback)
constexpr uint PIN_LED_EXT     = 22; // External case LED (with series resistor)

// --- WHAMMY CALIBRATION (ADC 0..4095) ---
// Adjust to your pot if needed: print whammy_raw to read the rest position and the fully pressed value.
// If MAX is smaller than REST (pot wired the other way round), it works as well.
constexpr int32_t WHAMMY_REST_RAW = 2048;
constexpr int32_t WHAMMY_MAX_RAW  = 4095;
static_assert(WHAMMY_REST_RAW != WHAMMY_MAX_RAW, "Invalid whammy calibration");

// Current state of the guitar
struct GuitarState {
    bool green, red, yellow, blue, orange;
    bool strum_up, strum_down;
    bool start, select, tilt;
    uint16_t whammy_raw; // 0..4095
};

// Whammy travel: 0 at rest, out_max when fully pressed (clamped).
static int32_t whammy_travel(uint16_t raw, int32_t out_max) {
    int32_t d = (static_cast<int32_t>(raw) - WHAMMY_REST_RAW) * out_max /
                (WHAMMY_MAX_RAW - WHAMMY_REST_RAW);
    if (d < 0) d = 0;
    if (d > out_max) d = out_max;
    return d;
}

// Debouncer for the mechanical strum bar. The first edge is accepted
// immediately; after that, further changes are blocked for a lock time.
//  - after release: 20 ms lock against immediate re-triggering
//  - after press:   10 ms minimum hold time, so that contact bounce while
//    pressing does not produce "release + second press"
class StrumDebouncer {
public:
    bool update(bool raw_pressed, uint32_t now_us) {
        if (raw_pressed == state_) return state_;
        const uint32_t since = now_us - last_change_us_;
        if (!state_) {
            if (since >= RELEASE_LOCK_US) { state_ = true;  last_change_us_ = now_us; }
        } else {
            if (since >= PRESS_LOCK_US)   { state_ = false; last_change_us_ = now_us; }
        }
        return state_;
    }
private:
    static constexpr uint32_t RELEASE_LOCK_US = 20000;
    static constexpr uint32_t PRESS_LOCK_US   = 10000;
    bool state_ = false;
    // Start value far in the past: the first actuation is allowed immediately.
    uint32_t last_change_us_ = static_cast<uint32_t>(-100000);
};

static StrumDebouncer db_strum_up;
static StrumDebouncer db_strum_down;

void init_guitar_inputs() {
    const uint button_pins[] = {
        PIN_FRET_GREEN, PIN_FRET_RED, PIN_FRET_YELLOW, PIN_FRET_BLUE, PIN_FRET_ORANGE,
        PIN_STRUM_UP, PIN_STRUM_DOWN, PIN_START, PIN_SELECT, PIN_TILT
    };
    for (uint pin : button_pins) {
        gpio_init(pin);
        gpio_set_dir(pin, GPIO_IN);
        gpio_pull_up(pin); // buttons switch to GND
    }

    adc_init();
    adc_gpio_init(PIN_WHAMMY_ADC);
    adc_select_input(0);

    gpio_init(PIN_LED_INT);
    gpio_set_dir(PIN_LED_INT, GPIO_OUT);

    gpio_init(PIN_LED_EXT);
    gpio_set_dir(PIN_LED_EXT, GPIO_OUT);
}

GuitarState read_guitar_state() {
    uint32_t now = time_us_32();
    GuitarState s{};
    s.green      = !gpio_get(PIN_FRET_GREEN);
    s.red        = !gpio_get(PIN_FRET_RED);
    s.yellow     = !gpio_get(PIN_FRET_YELLOW);
    s.blue       = !gpio_get(PIN_FRET_BLUE);
    s.orange     = !gpio_get(PIN_FRET_ORANGE);
    s.strum_up   = db_strum_up.update(!gpio_get(PIN_STRUM_UP), now);
    s.strum_down = db_strum_down.update(!gpio_get(PIN_STRUM_DOWN), now);
    s.start      = !gpio_get(PIN_START);
    s.select     = !gpio_get(PIN_SELECT);
    s.tilt       = !gpio_get(PIN_TILT);
    s.whammy_raw = adc_read();
    return s;
}

// ============================================================================
// MODE 1: USB XINPUT (1000 Hz)
// ============================================================================
void run_usb_xinput_mode() {
    // Leave the PS2 pins as high-impedance inputs
    gpio_init(PIN_PS2_DATA); gpio_set_dir(PIN_PS2_DATA, GPIO_IN);
    gpio_init(PIN_PS2_CMD);  gpio_set_dir(PIN_PS2_CMD, GPIO_IN);
    gpio_init(PIN_PS2_CLK);  gpio_set_dir(PIN_PS2_CLK, GPIO_IN);

    tusb_init();
    gpio_put(PIN_LED_INT, 1); // Onboard LED: steady light
    gpio_put(PIN_LED_EXT, 1); // External case LED: steady light

    uint32_t last_report_us = 0;

    while (true) {
        tud_task();

        uint32_t now = time_us_32();
        if (now - last_report_us >= 1000) { // Exactly 1000 Hz (1 ms)
            last_report_us = now;
            GuitarState g = read_guitar_state(); // Always keep the debouncers running

            if (!tud_ready()) continue; // Host not ready yet / suspended

            xinput_report_t rep{};
            rep.report_id   = 0x00;
            rep.report_size = sizeof(xinput_report_t);

            if (g.green)      rep.buttons |= XINPUT_A;
            if (g.red)        rep.buttons |= XINPUT_B;
            if (g.yellow)     rep.buttons |= XINPUT_Y;
            if (g.blue)       rep.buttons |= XINPUT_X;
            if (g.orange)     rep.buttons |= XINPUT_LB;
            if (g.strum_up)   rep.buttons |= XINPUT_DPAD_UP;
            if (g.strum_down) rep.buttons |= XINPUT_DPAD_DOWN;
            if (g.start)      rep.buttons |= XINPUT_START;
            if (g.select)     rep.buttons |= XINPUT_BACK;

            // Whammy: 0 at rest, +32767 fully pressed (calibration constants above)
            rep.thumb_rx = static_cast<int16_t>(whammy_travel(g.whammy_raw, 32767));
            // Map the tilt sensor to the right Y axis
            rep.thumb_ry = g.tilt ? 32767 : 0;

            tud_xinput_send_report(&rep);
        }
    }
}

// ============================================================================
// MODE 2: NATIVE PLAYSTATION 2 (PIO SLAVE)
// ============================================================================
namespace {
constexpr uint8_t PS2_PACKET_SIZE = 9;
constexpr uint8_t PS2_HEADER_SIZE = 3;

// The PIO sends up to 9 response bytes. The first three (FF, ID, 5A) are
// preloaded. As soon as the host command is known, the CPU supplies the
// next response byte each time. This keeps the TX FIFO buffered without
// having to guess the response to the command.
// Packet length: digital mode (ID 0x41) = 5 bytes, analog (0x73) and
// config mode (0xF3) = 9 bytes.
inline uint32_t make_ps2_tx_word(uint8_t value, uint8_t response_index,
                                 uint8_t last_index) {
    // ACK after every response byte except the last one of the packet.
    return static_cast<uint32_t>(value) |
           ((response_index < last_index) ? (1u << 8) : 0u);
}

// Bit layout according to Curious Inventor and pscontroller-rs (two independent
// sources); verified on a real PS2 (Guitar Hero 1, including whammy and tilt).
//   Byte 4 (btn1): Select=0, Start=3, StrumUp=4, StrumDown=6
//   Byte 5 (btn2): Tilt/StarPower=0, Green=1, Yellow=4, Red=5, Blue=6, Orange=7
//   Byte 9 (payload[5]): Whammy, 0x7F at rest down to 0x00 when pressed
void make_poll_payload(uint8_t *payload, const GuitarState &g) {
    uint8_t btn1 = 0xFF; // active-low
    uint8_t btn2 = 0xFF;
    auto press = [](uint8_t &b, unsigned bit) {
        b = static_cast<uint8_t>(b & ~(1u << bit));
    };

    if (g.select)     press(btn1, 0);
    if (g.start)      press(btn1, 3);
    if (g.strum_up)   press(btn1, 4);
    if (g.strum_down) press(btn1, 6);
    // D-pad Left is held permanently: the Guitar Hero games use this
    // (together with the model query 0x45) to recognize a guitar.
    // Source: OPL-PADEMU PR #896 (PS3 guitars as PS2 guitars).
    press(btn1, 7);

    if (g.tilt)       press(btn2, 0); // Star Power
    if (g.green)      press(btn2, 1);
    if (g.yellow)     press(btn2, 4);
    if (g.red)        press(btn2, 5);
    if (g.blue)       press(btn2, 6);
    if (g.orange)     press(btn2, 7);

    payload[0] = btn1;
    payload[1] = btn2;
    // Byte 6 (right stick X): the GH guitar also reports the strum as an
    // analog value (Santroller: guitar_dpad_bindings). Idle value 0x7F according
    // to the capture, Up = 0x23, Down = 0xAA, both = 0x20.
    uint8_t strum_analog = 0x7F;
    if (g.strum_up && g.strum_down) strum_analog = 0x20;
    else if (g.strum_up)            strum_analog = 0x23;
    else if (g.strum_down)          strum_analog = 0xAA;
    payload[2] = strum_analog;
    payload[3] = 0x7F; // Bytes 7, 8: idle value 0x7F according to the capture
    payload[4] = 0x7F;
    payload[5] = static_cast<uint8_t>(0x7F - whammy_travel(g.whammy_raw, 127));
}

// Responses (6 bytes starting at response byte 4) to config commands, as a real
// Guitar Hero guitar returns them according to Curious Inventor. 'param' is the
// fourth host byte (e.g. 0/1 for the two-part queries 0x46 and 0x4C).
// 'analog' is the current mode (analog flag for 0x45), 'act_map' is the motor
// mapping last set via 0x4D (the response to 0x4D returns the old value).
// All values match the capture of a real guitar
// (Santroller: tests/host/psx/data/ps2_captures.csv).
void make_config_payload(uint8_t command, uint8_t param, uint8_t *payload,
                         bool analog, const uint8_t *act_map) {
    memset(payload, 0, 6);

    switch (command) {
    case 0x45: { // Model/status: 01 = Guitar Hero, byte 3 = analog flag
        const uint8_t v[6] = {0x01, 0x02, static_cast<uint8_t>(analog ? 0x01 : 0x00),
                              0x02, 0x01, 0x00};
        memcpy(payload, v, 6);
        break;
    }
    case 0x46: { // constant, two parts
        static const uint8_t v[2][6] = {
            {0x00, 0x00, 0x01, 0x02, 0x00, 0x0A},
            {0x00, 0x00, 0x01, 0x01, 0x01, 0x14}};
        memcpy(payload, v[param ? 1 : 0], 6);
        break;
    }
    case 0x47: { // constant
        static const uint8_t v[6] = {0x00, 0x00, 0x02, 0x00, 0x01, 0x00};
        memcpy(payload, v, 6);
        break;
    }
    case 0x4C: { // constant, two parts
        static const uint8_t v[2][6] = {
            {0x00, 0x00, 0x00, 0x04, 0x00, 0x00},
            {0x00, 0x00, 0x00, 0x07, 0x00, 0x00}};
        memcpy(payload, v[param ? 1 : 0], 6);
        break;
    }
    case 0x4D: // Motor mapping: response = previous value (initially FF FF FF FF FF FF)
        memcpy(payload, act_map, 6);
        break;
    case 0x4F: { // Configure analog response bytes
        static const uint8_t v[6] = {0x00, 0x00, 0x00, 0x00, 0x00, 0x5A};
        memcpy(payload, v, 6);
        break;
    }
    default: // 0x43 and 0x44: zeros only
        break;
    }
}
// ---------------------------------------------------------------------------
// Debug log: during a transfer only a small record is copied into a ring
// buffer. Formatting and sending happen only when idle (ATT HIGH), and
// non-blocking: data is written only if the UART FIFO has room. This way the
// PS2 transfer is never delayed.
// ---------------------------------------------------------------------------
#if PS2_DEBUG_LOG
struct PollRecord {
    uint8_t count;                    // number of received host bytes
    uint8_t id;                       // transmitted ID byte (73 / F3)
    uint8_t cfg;                      // config mode active?
    uint8_t bytes[PS2_PACKET_SIZE];   // host bytes
};

constexpr uint8_t REC_N = 8;
PollRecord rec_ring[REC_N];
uint8_t rec_head = 0, rec_tail = 0;
uint32_t rec_dropped = 0;
uint32_t transfers_total = 0;

constexpr uint16_t TX_N = 1024;
char tx_ring[TX_N];
uint16_t tx_head = 0, tx_tail = 0;

inline uint16_t tx_free() { return (tx_tail + TX_N - tx_head - 1) % TX_N; }

void tx_push(const char *s, int n) {
    for (int i = 0; i < n; ++i) {
        const uint16_t next = (tx_head + 1) % TX_N;
        if (next == tx_tail) return; // full: discard the rest
        tx_ring[tx_head] = s[i];
        tx_head = next;
    }
}

// Non-blocking; may be called in every loop iteration.
void ps2_log_tx_pump() {
    while (tx_tail != tx_head && uart_is_writable(uart0)) {
        uart_get_hw(uart0)->dr = static_cast<uint8_t>(tx_ring[tx_tail]);
        tx_tail = (tx_tail + 1) % TX_N;
    }
}

// Cheap: copy only. Called after the end of a transfer.
void ps2_log_record(uint8_t count, uint8_t id, bool cfg, const uint8_t *bytes) {
    if (count == 0) return;
    ++transfers_total;
    const uint8_t next = (rec_head + 1) % REC_N;
    if (next == rec_tail) { ++rec_dropped; return; }
    PollRecord &r = rec_ring[rec_head];
    r.count = count;
    r.id = id;
    r.cfg = cfg ? 1 : 0;
    memcpy(r.bytes, bytes, PS2_PACKET_SIZE);
    rec_head = next;
}

// Formats at most one record per call (call only when idle).
void ps2_log_tick(uint32_t now) {
    static uint32_t poll_count = 0;
    static uint32_t last_status_us = 0;
    char line[120];

    if (tx_free() < 160) return; // enough room for one line?

    if (rec_dropped) {
        const int n = snprintf(line, sizeof(line),
                               "[%lu records dropped]\r\n",
                               static_cast<unsigned long>(rec_dropped));
        rec_dropped = 0;
        tx_push(line, n);
        return;
    }

    if (rec_tail != rec_head) {
        const PollRecord r = rec_ring[rec_tail];
        rec_tail = (rec_tail + 1) % REC_N;

        // Print normal, complete 0x42 polls only rarely.
        const bool is_poll = (r.count >= 2) && (r.bytes[1] == 0x42);
        if (is_poll && r.count == PS2_PACKET_SIZE) {
            ++poll_count;
            if (poll_count > 5 && (poll_count % 120) != 0) return;
        }

        int n = snprintf(line, sizeof(line), "ID=%02X%s n=%u:",
                         r.id, r.cfg ? "(cfg)" : "", r.count);
        for (uint8_t i = 0; i < r.count && i < PS2_PACKET_SIZE; ++i) {
            n += snprintf(line + n, sizeof(line) - n, " %02X", r.bytes[i]);
        }
        n += snprintf(line + n, sizeof(line) - n, "  (polls: %lu)\r\n",
                      static_cast<unsigned long>(poll_count));
        if (n > static_cast<int>(sizeof(line)) - 1) n = sizeof(line) - 1;
        tx_push(line, n);
        return;
    }

    // Heartbeat every 5 s, so you can see whether the console polls at all.
    if (now - last_status_us > 5000000) {
        last_status_us = now;
        const int n = snprintf(line, sizeof(line),
                               "[status] Total transfers: %lu\r\n",
                               static_cast<unsigned long>(transfers_total));
        tx_push(line, n);
    }
}
#else
inline void ps2_log_tx_pump() {}
inline void ps2_log_record(uint8_t, uint8_t, bool, const uint8_t *) {}
inline void ps2_log_tick(uint32_t) {}
#endif
} // namespace

void run_ps2_mode() {
    stdio_uart_init_full(uart0, 115200, 0, 1);
    printf("Dual-Mode Guitar: PS2 mode detected!\n");

    PIO pio = pio0;
    const uint sm = 0;
    const uint offset = pio_add_program(pio, &ps2_spi_slave_program);
    pio_sm_config c = ps2_spi_slave_program_get_default_config(offset);

    // Assign all PS2 signals to the PIO.
    pio_gpio_init(pio, PIN_PS2_DATA);
    pio_gpio_init(pio, PIN_PS2_CMD);
    pio_gpio_init(pio, PIN_PS2_ATT);
    pio_gpio_init(pio, PIN_PS2_CLK);
    pio_gpio_init(pio, PIN_PS2_ACK);

    // Open-drain level: set the PIO output latches to LOW. The PIO then
    // only switches the direction between driving LOW and Hi-Z.
    sm_config_set_set_pins(&c, PIN_PS2_DATA, 1);
    sm_config_set_out_pins(&c, PIN_PS2_DATA, 1);
    sm_config_set_in_pins(&c, PIN_PS2_CMD);
    sm_config_set_jmp_pin(&c, PIN_PS2_ATT);
    sm_config_set_sideset_pins(&c, PIN_PS2_ACK);
    sm_config_set_sideset(&c, 1, false, true); // side-set controls PINDIRS

    // LSB first. IN collects 8 CMD bits right-aligned and PUSH puts them
    // into the top byte of the RX FIFO word.
    sm_config_set_out_shift(&c, true, false, 32);
    sm_config_set_in_shift(&c, true, false, 8);
    sm_config_set_clkdiv(&c, 1.0f); // PIO runs at clk_sys

    pio_sm_init(pio, sm, offset, &c);
    const uint32_t open_drain_mask = (1u << PIN_PS2_DATA) | (1u << PIN_PS2_ACK);
    pio_sm_set_pins_with_mask(pio, sm, 0u, open_drain_mask);
    pio_sm_set_consecutive_pindirs(pio, sm, PIN_PS2_DATA, 1, false);
    pio_sm_set_consecutive_pindirs(pio, sm, PIN_PS2_ACK, 1, false);

    // Internal pull-ups as a defined idle state/fallback. If your PS2 line
    // already has external pull-ups, they stay active in parallel; the Pico
    // never drives DATA/ACK HIGH anyway.
    gpio_pull_up(PIN_PS2_DATA);
    gpio_pull_up(PIN_PS2_ACK);
    gpio_pull_up(PIN_PS2_ATT);

    uint8_t response[PS2_PACKET_SIZE] = {
        0xFF, 0x41, 0x5A, 0xFF, 0xFF, 0x7F, 0x7F, 0x7F, 0x7F
    };
    // Like a real controller, the guitar starts in digital mode (ID 0x41,
    // 5 bytes). The console switches to analog mode via 0x43 / 0x44.
    bool analog_mode = false;
    // Motor mapping (0x4D): the console sets it, the guitar reports the old
    // value back on the next 0x4D. Start: FF FF FF FF FF FF.
    uint8_t act_map[6] = {0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF};
    uint8_t act_pending[6] = {};
    bool act_dirty = false;
    uint8_t packet_len = 5;   // length of the current packet in bytes
    uint8_t last_index = 4;   // index of the last response byte (without ACK)
    uint8_t rx_index = 0;
    uint8_t host_bytes[PS2_PACKET_SIZE] = {}; // for the debug log only
    uint8_t tx_next_index = 0;
    uint8_t current_command = 0;
    bool config_mode = false;
    bool config_mode_at_start = false;
    bool packet_prepared = false;
    uint32_t last_ps2_poll_us = 0;
    uint32_t last_sample_us = 0;

    // Strum events are held until the start of the next transfer, so that
    // short strums between two polls are not lost.
    bool latch_up = false;
    bool latch_down = false;

    // Sample the inputs and rebuild the poll payload (response[3..8]).
    // Only called while ATT is HIGH; the payload is loaded into the TX FIFO
    // only after the second host byte has been received.
    auto refresh_payload = [&]() {
        GuitarState g = read_guitar_state();
        latch_up   |= g.strum_up;
        latch_down |= g.strum_down;
        g.strum_up   = latch_up;
        g.strum_down = latch_down;
        make_poll_payload(&response[3], g);
    };

    pio_sm_set_enabled(pio, sm, true);

    while (true) {
        const uint32_t now = time_us_32();
        const bool att_high = gpio_get(PIN_PS2_ATT);
        ps2_log_tx_pump(); // non-blocking

        if (att_high) {
            if (!packet_prepared) {
                // ATT HIGH: finish the previous transfer and safely reset
                // the PIO to its initial state.
                pio_sm_set_enabled(pio, sm, false);
                // Release DATA and ACK immediately (Hi-Z), so that the Pico
                // does not block the shared bus (e.g. memory card).
                pio_sm_set_consecutive_pindirs(pio, sm, PIN_PS2_DATA, 1, false);
                pio_sm_set_consecutive_pindirs(pio, sm, PIN_PS2_ACK, 1, false);
#if PS2_DEBUG_LOG
                // Save host bytes of the finished transfer that are still
                // unread and add the transfer to the log.
                while (!pio_sm_is_rx_fifo_empty(pio, sm)) {
                    const uint8_t b = static_cast<uint8_t>(pio_sm_get(pio, sm) >> 24);
                    if (rx_index < PS2_PACKET_SIZE) host_bytes[rx_index++] = b;
                }
                ps2_log_record(rx_index, response[1], config_mode_at_start, host_bytes);
#endif
                pio_sm_clear_fifos(pio, sm);
                pio_sm_restart(pio, sm);
                pio_sm_exec(pio, sm, pio_encode_jmp(offset));

                rx_index = 0;
                tx_next_index = PS2_HEADER_SIZE;
                current_command = 0;
                config_mode_at_start = config_mode;
                if (act_dirty) { // apply the 0x4D of the last transfer
                    memcpy(act_map, act_pending, sizeof(act_map));
                    act_dirty = false;
                }

                // ID and length: config 0xF3 (9 bytes), analog 0x73 (9 bytes),
                // digital 0x41 (5 bytes).
                response[0] = 0xFF;
                if (config_mode_at_start) {
                    response[1] = 0xF3;
                    packet_len = 9;
                } else if (analog_mode) {
                    response[1] = 0x73;
                    packet_len = 9;
                } else {
                    response[1] = 0x41;
                    packet_len = 5;
                }
                last_index = packet_len - 1;
                response[2] = 0x5A;
                refresh_payload();
                last_sample_us = now;

                // Preload three header bytes. After the second host byte has
                // been received, the CPU knows the command and can select the
                // payload in time for the fourth response byte.
                pio_sm_put(pio, sm, make_ps2_tx_word(response[0], 0, last_index));
                pio_sm_put(pio, sm, make_ps2_tx_word(response[1], 1, last_index));
                pio_sm_put(pio, sm, make_ps2_tx_word(response[2], 2, last_index));

                pio_sm_set_enabled(pio, sm, true);
                packet_prepared = true;

                const uint32_t slow_blink = (now / 500000) & 1u;
                const bool ps2_active = (last_ps2_poll_us != 0) &&
                                        ((now - last_ps2_poll_us) < 100000);
                gpio_put(PIN_LED_INT, slow_blink);
                gpio_put(PIN_LED_EXT, ps2_active ? 1 : slow_blink);
            } else {
                ps2_log_tick(now); // idle: format the log (at most one line)
                if (now - last_sample_us >= 1000) {
                    // Idle between polls: sample the buttons at 1 kHz, so
                    // debouncers and payload stay up to date.
                    last_sample_us = now;
                    refresh_payload();
                }
            }
            continue;
        }

        if (packet_prepared) {
            // ATT has just fallen: the transfer begins. The payload is built,
            // the latches can be reset.
            packet_prepared = false;
            latch_up = false;
            latch_down = false;
        }

        // For each received byte there is one CMD byte in the RX FIFO. The PIO
        // generates ACK independently of this CPU evaluation.
        if (!pio_sm_is_rx_fifo_empty(pio, sm)) {
            const uint8_t host_byte = static_cast<uint8_t>(pio_sm_get(pio, sm) >> 24);
            const uint8_t this_rx_index = rx_index;
            if (this_rx_index < PS2_PACKET_SIZE) {
                host_bytes[this_rx_index] = host_byte;
            }
            if (rx_index < PS2_PACKET_SIZE) {
                ++rx_index;
            }
            last_ps2_poll_us = now;

            if (this_rx_index == 1) {
                current_command = host_byte;
                // In config mode only config commands (0x43..0x4F) return
                // their own data; a 0x42 poll keeps the button data.
                if (config_mode_at_start && current_command != 0x42) {
                    make_config_payload(current_command, 0, &response[3],
                                        analog_mode, act_map);
                }
            }

            // Host byte 4 (index 3) is the parameter of the command. For 0x46
            // and 0x4C it selects the part of the response (0 or 1). The
            // response bytes that depend on it (from index 6) are not loaded
            // yet, so the payload can still be adjusted here.
            if (this_rx_index == 3 && config_mode_at_start && current_command != 0x42) {
                make_config_payload(current_command, host_byte, &response[3],
                                    analog_mode, act_map);
            }

            // 0x4D: host bytes 4..9 (index 3..8) are the new mapping. It only
            // applies from the next transfer; the response uses the old value.
            if (config_mode_at_start && current_command == 0x4D &&
                this_rx_index >= 3 && this_rx_index <= 8) {
                act_pending[this_rx_index - 3] = host_byte;
                act_dirty = true;
            }

            // 0x43: the fourth host byte (index 3) is 01h = enter or
            // 00h = exit. The state change applies from the next poll;
            // the response of this transfer is based on the old state.
            if (this_rx_index == 3 && current_command == 0x43) {
                if (!config_mode_at_start && host_byte == 0x01) {
                    config_mode = true;
                } else if (config_mode_at_start && host_byte == 0x00) {
                    config_mode = false;
                }
            }

            // 0x44 (config mode only): 01h = analog mode, 00h = digital.
            // Applies from the next poll.
            if (this_rx_index == 3 && config_mode_at_start && current_command == 0x44) {
                analog_mode = (host_byte == 0x01);
            }

            // From host byte 2 (index 1) on, response byte 3 is reloaded.
            // After that, one byte time remains for each further FIFO word.
            if (this_rx_index >= 1 && tx_next_index < packet_len) {
                const uint8_t response_index = tx_next_index++;
                pio_sm_put(pio, sm,
                           make_ps2_tx_word(response[response_index], response_index,
                                            last_index));
            }

            gpio_put(PIN_LED_INT, (now / 50000) & 1u);
            gpio_put(PIN_LED_EXT, 1);
        }
    }
}

// ============================================================================
// MAIN: HARDWARE MODE DETECTION AT POWER-ON
// ============================================================================

// USB cable: ATT (GP18) is permanently LOW. A PS2 only pulls ATT LOW briefly
// during a poll. Therefore the level is measured repeatedly over about 40 ms;
// only if it stays LOW the whole time is it treated as USB.
static bool usb_cable_detected() {
    gpio_init(PIN_PS2_ATT);
    gpio_set_dir(PIN_PS2_ATT, GPIO_IN);
    gpio_pull_up(PIN_PS2_ATT);
    sleep_ms(5); // Wait briefly until the pull-up level is stable

    for (int i = 0; i < 40; ++i) {
        if (gpio_get(PIN_PS2_ATT)) return false;
        sleep_ms(1);
    }
    return true;
}

int main() {
    // 0. Extra BOOTSEL button on GP21 (button between GP21 and GND).
    // Hold it pressed at power-on: jump straight into the ROM USB bootloader.
    gpio_init(PIN_BOOT_BUTTON);
    gpio_set_dir(PIN_BOOT_BUTTON, GPIO_IN);
    gpio_pull_up(PIN_BOOT_BUTTON);
    sleep_ms(20);
    if (!gpio_get(PIN_BOOT_BUTTON)) {
        sleep_ms(30); // simple debounce
        if (!gpio_get(PIN_BOOT_BUTTON)) {
            reset_usb_boot(0, 0);
        }
    }

    // 1. Mode detection on GPIO 18 (XLR pin 5 / PS2_ATT).
    const bool usb_cable_connected = usb_cable_detected();

    // 2. Initialize all guitar buttons, the ADC and the LEDs.
    init_guitar_inputs();

    // 3. Branch into the respective operating mode.
    if (usb_cable_connected) {
        run_usb_xinput_mode(); // start the USB stack (1000 Hz XInput guitar)
    } else {
        run_ps2_mode();        // no USB init; start the PS2 PIO slave
    }

    return 0;
}
