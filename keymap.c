/* Copyright 2021 Colin Lam (Ploopy Corporation)
 * Copyright 2020 Christopher Courtney, aka Drashna Jael're  (@drashna) <drashna@live.com>
 * Copyright 2019 Sunjun Kim
 * Copyright 2019 Hiroyuki Okada
 *
 * This program is free software: you can redistribute it and/or modify
 * it under the terms of the GNU General Public License as published by
 * the Free Software Foundation, either version 2 of the License, or
 * (at your option) any later version.
 *
 * This program is distributed in the hope that it will be useful,
 * but WITHOUT ANY WARRANTY; without even the implied warranty of
 * MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
 * GNU General Public License for more details.
 *
 * You should have received a copy of the GNU General Public License
 * along with this program.  If not, see <http://www.gnu.org/licenses/>.
 */

// wiggleball for the Ploopy Nano 2 (QMK target: ploopyco/nano_2/rev2_003)

#include QMK_KEYBOARD_H

enum keycodes {
    // tap = left click, press and roll = left drag, press and hold still = right click
    SMART_CLICK = QK_USER,
};

const uint16_t PROGMEM keymaps[][MATRIX_ROWS][MATRIX_COLS] = {
    [0] = LAYOUT( SMART_CLICK )
};

// --- tuning ---------------------------------------------------------------

// Command layer actions (macOS defaults). Wiggle left/right to open the layer, then:
#define CMD_FLICK_LEFT C(KC_LEFT)   // desktop to the left
#define CMD_FLICK_RIGHT C(KC_RIGHT) // desktop to the right
#define CMD_FLICK_UP C(KC_UP)       // Mission Control
#define CMD_TAP G(KC_LBRC)          // back
#define CMD_HOLD C(G(KC_Q))         // lock screen

// The command layer closes if nothing happens for this long.
#define CMD_TIMEOUT_MS 1500
// Ball movement (sensor counts) that counts as a flick.
#define CMD_FLICK_COUNTS 80
// The ball must rest this long after the wiggle before a flick is read, and
// after a flick before the cursor moves again.
#define CMD_SETTLE_MS 80
// Hold the button this long in the command layer for CMD_HOLD.
#define CMD_HOLD_MS 600

// Wiggle: this many direction changes in a row. Up/down toggles scroll mode,
// left/right opens the command layer (or leaves scroll mode).
#define WIGGLE_FLIPS 4
// Each direction change must follow the previous one within this time.
#define WIGGLE_TIMEOUT_MS 150
// After a toggle, ignore wiggles for this long.
#define WIGGLE_COOLDOWN_MS 250
// Minimum movement in one report for it to count as a wiggle stroke.
#define WIGGLE_MIN 2

// Hold the button this long without rolling the ball to get a right click.
#define RIGHT_CLICK_HOLD_MS 250
// Ball movement (sensor counts) while pressed that makes it a left drag instead.
#define DRAG_THRESHOLD 10
// How long the left button stays down when a tap sends a click.
#define CLICK_MS 10

// Sensor counts per scroll wheel tick. Higher = slower scrolling.
#define SCROLL_DIVISOR 64

// ---------------------------------------------------------------------------

static bool     scroll_mode    = false;
static uint32_t last_toggle    = 0;
static int32_t  scroll_x       = 0;
static int32_t  scroll_y       = 0;

// --- command layer ----------------------------------------------------------

// The cursor is frozen whenever this is not CMD_OFF.
static enum { CMD_OFF, CMD_SETTLING, CMD_READY, CMD_DONE } command = CMD_OFF;

static uint32_t command_time = 0; // last movement (settling, done) or layer open (ready)
static int16_t  flick_x      = 0;
static int16_t  flick_y      = 0;

static void command_enter(uint8_t state) {
    command      = state;
    command_time = timer_read32();
    flick_x      = 0;
    flick_y      = 0;
}

static void command_send(uint16_t keycode) {
    register_code16(keycode);
    wait_ms(CLICK_MS);
    unregister_code16(keycode);
    command_enter(CMD_DONE);
}

static void command_task(int16_t x, int16_t y) {
    switch (command) {
        case CMD_SETTLING:
        case CMD_DONE:
            if (x || y) {
                command_time = timer_read32();
            } else if (timer_elapsed32(command_time) >= CMD_SETTLE_MS) {
                command_enter(command == CMD_SETTLING ? CMD_READY : CMD_OFF);
            }
            break;
        case CMD_READY:
            flick_x += x;
            flick_y += y;
            if (abs(flick_x) >= CMD_FLICK_COUNTS && abs(flick_x) > abs(flick_y)) {
                command_send(flick_x > 0 ? CMD_FLICK_RIGHT : CMD_FLICK_LEFT);
            } else if (abs(flick_y) >= CMD_FLICK_COUNTS) {
                if (flick_y < 0) {
                    command_send(CMD_FLICK_UP);
                } else {
                    command_enter(CMD_READY); // flick down is ignored, the layer stays open
                }
            } else if (timer_elapsed32(command_time) >= CMD_TIMEOUT_MS) {
                command_enter(CMD_OFF);
            }
            break;
        default:
            break;
    }
}

// --- button ---------------------------------------------------------------

#define LEFT_BIT (1 << 0)
#define RIGHT_BIT (1 << 1)

static enum { BTN_UP, BTN_UNDECIDED, BTN_LEFT, BTN_RIGHT, BTN_COMMAND, BTN_SPENT } button = BTN_UP;

static uint32_t press_time = 0;
static int16_t  held_x     = 0;
static int16_t  held_y     = 0;

bool process_record_user(uint16_t keycode, keyrecord_t *record) {
    if (keycode != SMART_CLICK) {
        return true;
    }

    if (record->event.pressed) {
        button     = (command == CMD_SETTLING || command == CMD_READY) ? BTN_COMMAND : BTN_UNDECIDED;
        press_time = timer_read32();
        held_x     = 0;
        held_y     = 0;
    } else {
        switch (button) {
            case BTN_UNDECIDED: // released quickly, without rolling
                register_code16(MS_BTN1);
                wait_ms(CLICK_MS);
                unregister_code16(MS_BTN1);
                break;
            case BTN_LEFT:
                unregister_code16(MS_BTN1);
                break;
            case BTN_RIGHT:
                unregister_code16(MS_BTN2);
                break;
            case BTN_COMMAND:
                command_send(CMD_TAP);
                break;
            default:
                break;
        }
        button = BTN_UP;
    }
    return false;
}

// Decides what a press means. Buttons are set on the report directly because
// QMK overwrites its own copy with whatever the pointing task returns.
static report_mouse_t smart_click_task(report_mouse_t mouse_report) {
    if (button == BTN_UNDECIDED) {
        // Freeze the cursor until decided, so clicks land where it was pointing.
        held_x += mouse_report.x;
        held_y += mouse_report.y;
        mouse_report.x = 0;
        mouse_report.y = 0;

        if (abs(held_x) + abs(held_y) >= DRAG_THRESHOLD) {
            // Button goes down here; the held movement follows in the next report.
            button = BTN_LEFT;
            mouse_report.buttons |= LEFT_BIT;
        } else if (timer_elapsed32(press_time) >= RIGHT_CLICK_HOLD_MS) {
            button = BTN_RIGHT;
            held_x = 0;
            held_y = 0;
            mouse_report.buttons |= RIGHT_BIT;
        }
    } else if (button == BTN_LEFT) {
        mouse_report.x += held_x;
        mouse_report.y += held_y;
        held_x = 0;
        held_y = 0;
    }
    return mouse_report;
}

// ---------------------------------------------------------------------------

// --- wiggle -----------------------------------------------------------------

typedef struct {
    bool     last_positive;
    uint8_t  flips;
    uint32_t last_flip;
} wiggle_t;

static wiggle_t wiggle_x = {0};
static wiggle_t wiggle_y = {0};

// True once the ball has gone back and forth enough along one axis. A stroke
// counts when it is mostly along that axis and reverses the previous stroke.
static bool wiggled(wiggle_t *w, int16_t along, int16_t across) {
    if (timer_elapsed32(w->last_flip) > WIGGLE_TIMEOUT_MS) {
        w->flips = 0;
    }
    if (abs(along) >= WIGGLE_MIN && abs(along) > abs(across) && (along > 0) != w->last_positive) {
        w->last_positive = !w->last_positive;
        w->flips++;
        w->last_flip = timer_read32();
    }
    return w->flips >= WIGGLE_FLIPS;
}

static void wiggle_reset(void) {
    wiggle_x.flips = 0;
    wiggle_y.flips = 0;
    last_toggle    = timer_read32();
}

// ---------------------------------------------------------------------------

report_mouse_t pointing_device_task_user(report_mouse_t mouse_report) {
    if (button == BTN_COMMAND) {
        // Only the button counts while it is down in the command layer.
        mouse_report.x = 0;
        mouse_report.y = 0;
        if (timer_elapsed32(press_time) >= CMD_HOLD_MS) {
            button = BTN_SPENT;
            command_send(CMD_HOLD);
        }
        return mouse_report;
    }
    if (command != CMD_OFF) {
        command_task(mouse_report.x, mouse_report.y);
        mouse_report.x = 0;
        mouse_report.y = 0;
        if (button == BTN_UP || button == BTN_SPENT) {
            return mouse_report;
        }
    }

    mouse_report = smart_click_task(mouse_report);

    int16_t x = mouse_report.x;
    int16_t y = mouse_report.y;

    led_t leds      = host_keyboard_led_state();
    bool  scrolling = scroll_mode || leds.caps_lock || leds.num_lock;

    if (timer_elapsed32(last_toggle) > WIGGLE_COOLDOWN_MS) {
        bool vertical   = wiggled(&wiggle_y, y, x);
        bool horizontal = wiggled(&wiggle_x, x, y);

        if (vertical || (horizontal && scroll_mode)) {
            scroll_mode = !scroll_mode;
            scrolling   = scroll_mode || leds.caps_lock || leds.num_lock;
            scroll_x    = 0;
            scroll_y    = 0;
            wiggle_reset();
        } else if (horizontal && !scrolling && button == BTN_UP) {
            command_enter(CMD_SETTLING);
            wiggle_reset();
            mouse_report.x = 0;
            mouse_report.y = 0;
            return mouse_report;
        }
    }

    if (scrolling) {
        scroll_x += x;
        scroll_y += y;

        // Ball right = scroll right, ball down = scroll down.
        mouse_report.h = scroll_x / SCROLL_DIVISOR;
        mouse_report.v = -(scroll_y / SCROLL_DIVISOR);
        scroll_x %= SCROLL_DIVISOR;
        scroll_y %= SCROLL_DIVISOR;

        mouse_report.x = 0;
        mouse_report.y = 0;
    }

    return mouse_report;
}
