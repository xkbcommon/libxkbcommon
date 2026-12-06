/*
 * Copyright © 2026 Pierre Le Marre <dev@wismill.eu>
 * SPDX-License-Identifier: MIT
 */

#include "config.h"
#include "test-config.h"

#include <assert.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>

#include "xkbcommon/xkbcommon.h"
#include "xkbcommon/xkbcommon-status.h"
#include "xkbcommon/xkbcommon-keysyms.h"
#include "xkbcommon/xkbcommon-names.h"

#include "evdev-scancodes.h"
#include "src/abi-check.h"
#include "src/context.h"
#include "src/features/enums.h"
#include "src/keysym.h"
#include "src/keymap.h"
#include "src/messages-codes.h"
#include "src/state-priv.h"
#include "src/utils.h"
#include "state.h"
#include "test.h"

#define GOLDEN_TESTS_OUTPUTS "keymaps/"

#define U(cp) (XKB_KEYSYM_UNICODE_OFFSET + (cp))

enum key_directions {
    XKB_KEY_PRESS = (1 << 0),
    XKB_KEY_REPEAT = (1 << 1),
    XKB_KEY_RELEASE = (1 << 2),
    XKB_KEY_TAP = XKB_KEY_PRESS | XKB_KEY_RELEASE,
};

#define XKB_POINTER_BUTTON_CLICK XKB_POINTER_BUTTON_PRESSED

static enum xkb_state_component
xkb_state_update_enabled_controls(struct xkb_state *state,
                                  enum xkb_keyboard_control_flags affect,
                                  enum xkb_keyboard_control_flags controls)
{
    const struct xkb_state_components_update components = {
        .size = sizeof(components),
        .components = XKB_STATE_CONTROLS_EFFECTIVE,
        .affect_controls = affect,
        .controls = controls,
    };
    const struct xkb_synthetic_update update = {
        .size = sizeof(update),
        .components = &components,
    };
    enum xkb_state_component changed = 0;
    /* Note: no error handling */
    assert(xkb_state_update_synthetic(state, &update, &changed) == XKB_SUCCESS);
    return changed;
}

/**
 * Update the keyboard server state to change the *boolean*
 * [global keyboard controls].
 *
 * @param machine The keyboard server state object.
 * @param events  The event collection to store the events. It will be reset.
 * @param affect
 *     *Boolean* global keyboard controls to modify. @p controls contains the
 *     actual values.
 * @param controls
 *     *Boolean* global keyboard controls to lock or unlock. Only controls in
 *     @p affect are considered.
 *
 * @returns 0 on success, otherwise an error code.
 *
 * Non-boolean controls are ignored.
 *
 * @since 1.14.0
 *
 * @memberof xkb_machine
 *
 * [global keyboard controls]: @ref xkb_keyboard_control_flags
 */
static enum xkb_status
xkb_machine_update_enabled_controls(struct xkb_machine *machine,
                                    struct xkb_events *events,
                                    enum xkb_keyboard_control_flags affect,
                                    enum xkb_keyboard_control_flags controls)
{
    const enum xkb_state_component components
        = ((affect || controls) ? XKB_STATE_CONTROLS_EFFECTIVE : 0);
    const struct xkb_state_components_update components_update = {
        .size = sizeof(components_update),
        .components = components,
        .affect_controls = affect,
        .controls = controls,
    };
    const struct xkb_synthetic_update update = {
        .size = sizeof(update),
        .components = &components_update
    };
    return xkb_machine_process_synthetic(machine, &update, events);
}

/**
 * Update the keyboard server state to change the latched and locked state of
 * the modifiers and layout.
 *
 * Use this function to update the latched and locked state according to
 * out-of-band (non-device) inputs, such as UI layout switchers.
 *
 * @par Layout out of range
 * @parblock
 *
 * If the effective layout, after taking into account the depressed, latched and
 * locked layout, is out of range (negative or greater than the maximum layout),
 * it is brought into range. Currently, the layout is wrapped using integer
 * modulus (with negative values wrapping from the end). The wrapping behavior
 * may be made configurable in the future.
 *
 * @endparblock
 *
 * @param machine The keyboard server state object.
 * @param events  The event collection to store the events. It will be reset.
 * @param affect_latched_mods See @p latched_mods.
 * @param latched_mods
 *     Modifiers to set as latched or unlatched. Only modifiers in
 *     @p affect_latched_mods are considered.
 * @param affect_latched_layout See @p latched_layout.
 * @param latched_layout
 *     Layout to latch. Only considered if @p affect_latched_layout is true.
 *     Maybe be out of range (including negative) -- see note above.
 * @param affect_locked_mods See @p locked_mods.
 * @param locked_mods
 *     Modifiers to set as locked or unlocked. Only modifiers in
 *     @p affect_locked_mods are considered.
 * @param affect_locked_layout See @p locked_layout.
 * @param locked_layout
 *     Layout to lock. Only considered if @p affect_locked_layout is true.
 *     Maybe be out of range (including negative) -- see note above.
 *
 * @returns 0 on success, otherwise an error code.
 *
 * @memberof xkb_machine
 */
static enum xkb_status
xkb_machine_update_latched_locked(struct xkb_machine *machine,
                                  struct xkb_events *events,
                                  xkb_mod_mask_t affect_latched_mods,
                                  xkb_mod_mask_t latched_mods,
                                  bool affect_latched_layout,
                                  int32_t latched_layout,
                                  xkb_mod_mask_t affect_locked_mods,
                                  xkb_mod_mask_t locked_mods,
                                  bool affect_locked_layout,
                                  int32_t locked_layout)
{
    const enum xkb_state_component components
        = ((affect_latched_mods || latched_mods) ? XKB_STATE_MODS_LATCHED : 0)
        | ((affect_locked_mods || locked_mods) ? XKB_STATE_MODS_LOCKED : 0)
        | (affect_latched_layout ? XKB_STATE_LAYOUT_LATCHED : 0)
        | (affect_locked_layout ? XKB_STATE_LAYOUT_LOCKED : 0);
    const struct xkb_state_components_update components_update = {
        .size = sizeof(components_update),
        .components = components,
        .affect_latched_mods = affect_latched_mods,
        .latched_mods = latched_mods,
        .latched_layout = latched_layout,
        .affect_locked_mods = affect_locked_mods,
        .locked_mods = locked_mods,
        .locked_layout = locked_layout,
    };
    const struct xkb_synthetic_update update = {
        .size = sizeof(update),
        .components = &components_update,
    };
    return xkb_machine_process_synthetic(machine, &update, events);
}

static void
test_machine_builder(struct xkb_context *ctx)
{
    struct xkb_keymap *keymap =
        xkb_keymap_new_from_names(ctx, NULL, TEST_KEYMAP_COMPILE_FLAGS);
    assert(keymap);

    struct xkb_machine_builder *builder =
        xkb_machine_builder_new(keymap, NULL, NULL);
    assert(builder);
    xkb_machine_builder_unref(builder);
    enum xkb_status status;
    builder = xkb_machine_builder_new(keymap, NULL, &status);
    assert(builder && status == XKB_SUCCESS);
    xkb_machine_builder_unref(builder);
    struct xkb_machine_builder_config config = { .size = sizeof(config) };
    config.builder_flags = UINT32_MAX;
    assert(!xkb_machine_builder_new(keymap, &config, NULL));
    assert(!xkb_machine_builder_new(keymap, &config, &status) &&
           status == XKB_ERROR_UNSUPPORTED_MACHINE_BUILDER_FLAGS);
    config.builder_flags = 0;
    config.machine_flags = UINT32_MAX;
    assert(!xkb_machine_builder_new(keymap, &config, NULL));
    assert(!xkb_machine_builder_new(keymap, &config, &status) &&
           status == XKB_ERROR_UNSUPPORTED_MACHINE_FLAGS);
    config.machine_flags = 0;
    builder = xkb_machine_builder_new(keymap, &config, &status);
    assert(builder && status == XKB_SUCCESS);

    struct xkb_machine_builder_a11y_update a11y_update = {
        .size = sizeof(a11y_update)
    };

    /* Valid flags */
    static_assert(XKB_A11Y_NO_FLAGS == 0, "default flags");
    a11y_update.affect_flags = XKB_A11Y_NO_FLAGS;
    a11y_update.flags = XKB_A11Y_NO_FLAGS;
    assert(xkb_machine_builder_update_a11y(builder, &a11y_update) == XKB_SUCCESS);

    /* Invalid flags */
    a11y_update.affect_flags = -1000;
    a11y_update.flags = 0;
    assert(xkb_machine_builder_update_a11y(builder, &a11y_update) ==
           XKB_ERROR_UNSUPPORTED_A11Y_FLAGS);
    a11y_update.affect_flags = 0;
    a11y_update.flags = -1000;
    assert(xkb_machine_builder_update_a11y(builder, &a11y_update) ==
           XKB_ERROR_UNSUPPORTED_A11Y_FLAGS);
    a11y_update.affect_flags = 1000;
    a11y_update.flags = 0;
    assert(xkb_machine_builder_update_a11y(builder, &a11y_update) ==
           XKB_ERROR_UNSUPPORTED_A11Y_FLAGS);
    a11y_update.affect_flags = 0;
    a11y_update.flags = 1000;
    assert(xkb_machine_builder_update_a11y(builder, &a11y_update) ==
           XKB_ERROR_UNSUPPORTED_A11Y_FLAGS);

    struct xkb_machine *sm = xkb_machine_new(builder, NULL);
    assert(sm);

    xkb_machine_unref(sm);
    xkb_machine_builder_unref(builder);
    xkb_keymap_unref(keymap);
}

static void
test_machine_max_refcnt(struct xkb_context *ctx)
{
    static const char keymap_str[] = "xkb_keymap {};";
    struct xkb_keymap * const keymap = xkb_keymap_new_from_buffer(
        ctx, keymap_str, sizeof(keymap_str),
        XKB_KEYMAP_FORMAT_TEXT_V1, XKB_KEYMAP_COMPILE_NO_FLAGS
    );
    assert(keymap);

    struct xkb_machine_builder *builder =
        xkb_machine_builder_new(keymap, NULL, NULL);
    assert(builder);
    xkb_keymap_unref(keymap);
    struct xkb_machine *sm = xkb_machine_new(builder, NULL);
    assert(sm);
    xkb_machine_builder_unref(builder);

    struct xkb_state *state = xkb_machine_get_state(sm);
    assert(state);
    assert(xkb_state_get_refcnt(state) == 1);

    static_assert(XKB_ERROR_SATURATED_REFERENCE_COUNTER == 6, "");
    struct test_log_id_data saturated_errors  = { .id = "XKB-006" };
    struct test_log_msg_func_config log_msg_config_tests[] = {
        { .f = test_log_id_func, .data = &saturated_errors },
    };
    struct test_log_msg_config log_msg_config = {
        .tests = log_msg_config_tests,
        .num_tests = ARRAY_SIZE(log_msg_config_tests),
    };

    struct xkb_context_log_config_backup backup;
    xkb_context_log_backup_config(ctx, &backup);

    xkb_context_set_log_level(ctx, XKB_LOG_LEVEL_ERROR);
    xkb_context_set_user_data(ctx, &log_msg_config);
    xkb_context_set_log_fn(ctx, test_log_msg);

    /* Get the max of the refcount bit field */
    xkb_state_set_refcnt(state, UINT_MAX);
    const unsigned int max = xkb_state_get_refcnt(state);
    assert(max < UINT_MAX);

    xkb_state_set_refcnt(state, max - 1);
    assert(xkb_machine_ref(sm));    /* now at max → exactly one log entry */
    assert(xkb_state_get_refcnt(state) == max);
    assert(saturated_errors.count == 1);

    assert(xkb_machine_ref(sm));    /* no-op, no new warning */
    assert(xkb_state_get_refcnt(state) == max);
    assert(saturated_errors.count == 1);

    xkb_machine_unref(sm);          /* no-op: object not freed */
    assert(xkb_state_get_refcnt(state) == max);
    assert(saturated_errors.count == 1);

    xkb_state_set_refcnt(state, 1);  /* restore so the test doesn’t leak */
    xkb_machine_unref(sm);           /* now really freed (ASan/LSan checks) */
    assert(saturated_errors.count == 1);

    xkb_context_log_restore_config(ctx, &backup);
}

/*
 * Check the reference counter of the filters that emit events.
 *
 * On overflow, the excess key press is consumed and the filter is released:
 * - Pointer button: the button is released.
 * - Pointer motion: the excess motion is dropped.
 * The pending key releases then do not trigger filters, and the key works
 * normally again.
 */
static void
test_machine_filter_refcnt(struct xkb_context *ctx)
{
    static const char keymap_str[] =
        "xkb_keymap {\n"
        "  xkb_keycodes { <KP5> = 84; <KP3> = 89; };\n"
        "  xkb_symbols {\n"
        "    key <KP5> {[PtrBtn(button=default)]};\n"
        "    key <KP3> {[MovePtr(x=+1, y=+1)]};\n"
        "  };\n"
        "};";
    struct xkb_keymap * const keymap = xkb_keymap_new_from_buffer(
        ctx, keymap_str, sizeof(keymap_str),
        XKB_KEYMAP_FORMAT_TEXT_V1, XKB_KEYMAP_COMPILE_NO_FLAGS
    );
    assert(keymap);

    static_assert(XKB_ERROR_UNBALANCED_KEY_EVENT_STREAM == 870, "");
    struct test_log_id_data unbalanced_errors = { .id = "XKB-870" };
    struct test_log_msg_func_config log_msg_config_tests[] = {
        { .f = test_log_id_func, .data = &unbalanced_errors },
    };
    struct test_log_msg_config log_msg_config = {
        .tests = log_msg_config_tests,
        .num_tests = ARRAY_SIZE(log_msg_config_tests),
    };

    struct xkb_context_log_config_backup backup;
    xkb_context_log_backup_config(ctx, &backup);

    xkb_context_set_log_level(ctx, XKB_LOG_LEVEL_ERROR);
    xkb_context_set_user_data(ctx, &log_msg_config);
    xkb_context_set_log_fn(ctx, test_log_msg);

    struct xkb_machine_builder *builder =
        xkb_machine_builder_new(keymap, NULL, NULL);
    assert(builder);
    struct xkb_machine *sm = xkb_machine_new(builder, NULL);
    assert(sm);
    xkb_machine_builder_unref(builder);
    xkb_keymap_unref(keymap);
    struct xkb_events *events = xkb_events_new(ctx, NULL, NULL);
    assert(events);

    /* Pointer actions require the MouseKeys control */
    const struct xkb_state_components_update mouse_keys = {
        .size = sizeof(mouse_keys),
        .components = XKB_STATE_CONTROLS_EFFECTIVE,
        .affect_controls = XKB_KEYBOARD_CONTROL_MOUSE_KEYS,
        .controls = XKB_KEYBOARD_CONTROL_MOUSE_KEYS,
    };
    const struct xkb_synthetic_update mouse_keys_update = {
        .size = sizeof(mouse_keys_update),
        .components = &mouse_keys,
    };
    assert(xkb_machine_process_synthetic(sm, &mouse_keys_update, events) ==
           XKB_SUCCESS);
    struct xkb_state *state = xkb_machine_get_state(sm);
    assert(xkb_state_serialize_controls(state, XKB_STATE_CONTROLS_EFFECTIVE) ==
           XKB_KEYBOARD_CONTROL_MOUSE_KEYS);

    const struct xkb_event frame = {
        .ctx = ctx,
        .type = XKB_EVENT_TYPE_FRAME,
    };
    const struct xkb_event button_pressed = {
        .ctx = ctx,
        .type = XKB_EVENT_TYPE_POINTER_BUTTON,
        .pointer_button = {
            .size = sizeof(button_pressed.pointer_button),
            .button = 1,
            .state = XKB_POINTER_BUTTON_PRESSED,
            .count = 0,
        }
    };
    const struct xkb_event button_released = {
        .ctx = ctx,
        .type = XKB_EVENT_TYPE_POINTER_BUTTON,
        .pointer_button = {
            .size = sizeof(button_released.pointer_button),
            .button = 1,
            .state = XKB_POINTER_BUTTON_RELEASED,
            .count = 0,
        }
    };
    const struct xkb_event button_moved = {
        .ctx = ctx,
        .type = XKB_EVENT_TYPE_POINTER_MOTION,
        .pointer_motion = {
            .size = sizeof(button_moved.pointer_motion),
            .flags = XKB_POINTER_MOTION_REPEATS,
            .x = 1,
            .y = 1,
        }
    };
    const struct {
        xkb_keycode_t keycode;
        enum xkb_key_direction direction;
        struct xkb_event events[2];
        unsigned int events_count;
        unsigned int num_errors;
    } tests[] = {
        /*
         * Pointer button
         */

        /* Finite stream: DOWN, DOWN, UP, UP */
        {
            .keycode = KEY_KP5 + EVDEV_OFFSET,
            .direction = XKB_KEY_DOWN,
            .events = { button_pressed, frame },
            .events_count = 2,
        },
        {
            .keycode = KEY_KP5 + EVDEV_OFFSET,
            .direction = XKB_KEY_DOWN,
            .events_count = 0,
        },
        {
            .keycode = KEY_KP5 + EVDEV_OFFSET,
            .direction = XKB_KEY_UP,
            .events_count = 0,
        },
        {
            .keycode = KEY_KP5 + EVDEV_OFFSET,
            .direction = XKB_KEY_UP,
            .events = { button_released, frame },
            .events_count = 2,
        },

        /* Overflow: the button is released by the excess press */
        {
            .keycode = KEY_KP5 + EVDEV_OFFSET,
            .direction = XKB_KEY_DOWN,
            .events = { button_pressed, frame },
            .events_count = 2,
        },
        {   .keycode = XKB_KEYCODE_INVALID }, /* saturate filter’s count */
        {
            .keycode = KEY_KP5 + EVDEV_OFFSET,
            .direction = XKB_KEY_DOWN,
            .events = { button_released, frame },
            .events_count = 2,
            .num_errors = 1,
        },

        /* The pending release triggers no filter */
        {
            .keycode = KEY_KP5 + EVDEV_OFFSET,
            .direction = XKB_KEY_UP,
            .events = {
                {
                    .ctx = ctx,
                    .type = XKB_EVENT_TYPE_KEY,
                    .key = {
                        .keycode = KEY_KP5 + EVDEV_OFFSET,
                        .direction = XKB_KEY_UP
                    },
                },
                frame,
            },
            .events_count = 2,
            .num_errors = 1,
        },

        /* The button works normally afterwards */
        {
            .keycode = KEY_KP5 + EVDEV_OFFSET,
            .direction = XKB_KEY_DOWN,
            .events = { button_pressed, frame },
            .events_count = 2,
            .num_errors = 1,
        },
        {
            .keycode = KEY_KP5 + EVDEV_OFFSET,
            .direction = XKB_KEY_UP,
            .events = { button_released, frame },
            .events_count = 2,
            .num_errors = 1,
        },

        /*
         * Pointer motion
         */

        {
            .keycode = KEY_KP3 + EVDEV_OFFSET,
            .direction = XKB_KEY_DOWN,
            .events = { button_moved, frame },
            .events_count = 2,
            .num_errors = 1,
        },
        {
            .keycode = KEY_KP3 + EVDEV_OFFSET,
            .direction = XKB_KEY_UP,
            .events_count = 0,
            .num_errors = 1,
        },

        /* Overflow: the excess motion is dropped */
        {
            .keycode = KEY_KP3 + EVDEV_OFFSET,
            .direction = XKB_KEY_DOWN,
            .events = { button_moved, frame },
            .events_count = 2,
            .num_errors = 1,
        },
        {   .keycode = XKB_KEYCODE_INVALID }, /* saturate filter’s count */
        {
            .keycode = KEY_KP3 + EVDEV_OFFSET,
            .direction = XKB_KEY_DOWN,
            .events_count = 0,
            .num_errors = 2,
        },

        /* The pending release triggers no filter */
        {
            .keycode = KEY_KP3 + EVDEV_OFFSET,
            .direction = XKB_KEY_UP,
            .events = {
                {
                    .ctx = ctx,
                    .type = XKB_EVENT_TYPE_KEY,
                    .key = {
                        .keycode = KEY_KP3 + EVDEV_OFFSET,
                        .direction = XKB_KEY_UP
                    },
                },
                frame,
            },
            .events_count = 2,
            .num_errors = 2,
        },

        /* The key works normally afterwards */
        {
            .keycode = KEY_KP3 + EVDEV_OFFSET,
            .direction = XKB_KEY_DOWN,
            .events = { button_moved, frame },
            .events_count = 2,
            .num_errors = 2,
        },
        {
            .keycode = KEY_KP3 + EVDEV_OFFSET,
            .direction = XKB_KEY_UP,
            .events_count = 0,
            .num_errors = 2,
        },
    };

    for (size_t t = 0; t < ARRAY_SIZE(tests); t++) {
        fprintf(stderr, "------\n*** %s: #%zu, keycode: %"PRIu32", direction: %d ***\n",
                __func__, t, tests[t].keycode, tests[t].direction);
        if (tests[t].keycode == XKB_KEYCODE_INVALID) {
            size_t num_filters;
            assert(xkb_filter_saturate_all(state, &num_filters) == XKB_SUCCESS);
            assert(num_filters == 1);
        } else {
            assert(xkb_machine_process_key(sm, tests[t].keycode, tests[t].direction,
                                           events) == XKB_SUCCESS);
            assert(check_events(events, tests[t].events, tests[t].events_count));
            assert(unbalanced_errors.count == (size_t)tests[t].num_errors);
        }
    }

    xkb_events_destroy(events);
    xkb_machine_unref(sm);
    xkb_context_log_restore_config(ctx, &backup);
}

/* Check that derived state is correctly initialized */
static void
test_initial_derived_values(struct xkb_context *ctx)
{
    struct xkb_keymap * const keymap = test_compile_rules(
        ctx, XKB_KEYMAP_FORMAT_TEXT_V1, "evdev",
        "pc104", "us", NULL, "grp1_led:scroll"
    );
    assert(keymap);

    struct xkb_machine_builder *builder =
        xkb_machine_builder_new(keymap, NULL, NULL);
    assert(builder);

    struct xkb_machine * const sm = xkb_machine_new(builder, NULL);
    assert(sm);

    struct xkb_state * const state = xkb_machine_get_state(sm);
    assert(xkb_state_led_name_is_active(state, XKB_LED_NAME_SCROLL));

    xkb_machine_unref(sm);
    xkb_machine_builder_unref(builder);
    xkb_keymap_unref(keymap);
}

/* ABI checks */
static void
test_state_update_abi(struct xkb_context *ctx)
{
    struct xkb_keymap * const keymap = test_compile_rules(
        ctx, XKB_KEYMAP_FORMAT_TEXT_V1, "evdev",
        "empty", "empty", NULL, NULL
    );
    assert(keymap);

    struct xkb_state * const state = xkb_state_new(keymap);
    assert(state);
    struct xkb_machine_builder *builder =
        xkb_machine_builder_new(keymap, NULL, NULL);
    struct xkb_machine * const sm = xkb_machine_new(builder, NULL);
    assert(sm);
    xkb_machine_builder_unref(builder);
    struct xkb_events * const events = xkb_events_new(ctx, NULL, NULL);
    assert(events);

    /* Simulate a new version with some new fields */
    struct xkb_state_update_newer {
        struct xkb_synthetic_update current;
        uint64_t extra;
    };
    assert_no_padding(struct xkb_state_update_newer, current, extra);

    /* Simulate a new version with some new fields */
    struct xkb_state_components_update_newer {
        struct xkb_state_components_update current;
        uint64_t extra;
    };
    assert_no_padding(struct xkb_state_components_update_newer, current, extra);

    static const struct {
        struct params {
            size_t size;
            uint32_t extra;
            uint32_t reserved0;
            bool enabled;
        } root;
        struct params components;
        enum xkb_status status;
    } tests[] = {
        /*
         * Too small
         */

        {
            .root = { 0, 0 },
            .components = { .enabled = false },
            .status = XKB_ERROR_ABI_INVALID_STRUCT_SIZE,
        },
        {
            .root = { 1, 0 },
            .components = { .enabled = false },
            .status = XKB_ERROR_ABI_INVALID_STRUCT_SIZE,
        },
        {
            .root = { sizeof(struct xkb_synthetic_update), 0 },
            .components = { .size = 0, .enabled = true },
            .status = XKB_ERROR_ABI_INVALID_STRUCT_SIZE,
        },
        {
            .root = { sizeof(struct xkb_synthetic_update), 0 },
            .components = { .size = 1, .enabled = true },
            .status = XKB_ERROR_ABI_INVALID_STRUCT_SIZE,
        },

        /*
         * OK: current size
         */

        {
            .root = { sizeof(struct xkb_synthetic_update), 0 },
            .components = { .enabled = false },
            .status = XKB_SUCCESS,
        },
        {
            .root = { sizeof(struct xkb_synthetic_update), 0 },
            .components = {
                .size = sizeof(struct xkb_state_components_update),
                .enabled = true
            },
            .status = XKB_SUCCESS,
        },

        /*
         * Invalid: reserved0 ≠ 0
         */

        {
            .root = { sizeof(struct xkb_synthetic_update), 0, .reserved0 = 1 },
            .components = { .enabled = false },
            .status = XKB_ERROR_ABI_FORWARD_COMPAT,
        },

        /*
         * OK: too big, but no new field is set
         */

        {
            .root = { sizeof(struct xkb_state_update_newer), 0 },
            .components = { .enabled = false },
            .status = XKB_SUCCESS,
        },
        {
            .root = { sizeof(struct xkb_synthetic_update), 0 },
            .components = {
                .size = sizeof(struct xkb_state_components_update_newer),
                .enabled = true
            },
            .status = XKB_SUCCESS,
        },

        /*
         * Too big
         */

        {
            .root = {
                sizeof(struct xkb_state_update_newer),
                (UINT32_C(1) << 0)
            },
            .components = { .enabled = false },
            .status = XKB_ERROR_ABI_FORWARD_COMPAT,
        },
        {
            .root = {
                sizeof(struct xkb_state_update_newer),
                (UINT32_C(1) << 31)
            },
            .components = { .enabled = false },
            .status = XKB_ERROR_ABI_FORWARD_COMPAT,
        },
        {
            .root = { sizeof(struct xkb_synthetic_update), 0 },
            .components = {
                .enabled = true,
                .size = sizeof(struct xkb_state_components_update_newer),
                .extra = (UINT32_C(1) << 31),
            },
            .status = XKB_ERROR_ABI_FORWARD_COMPAT,
        },
    };

    for (size_t s = 0; s < ARRAY_SIZE(tests); s++) {
        fprintf(stderr, "------\n*** %s: #%zu ***\n", __func__, s);
        const struct xkb_state_components_update_newer components = {
            .current = {
                .size = tests[s].components.size,
            },
            .extra = tests[s].components.extra
        };
        const struct xkb_state_update_newer update = {
            .current = {
                .size = tests[s].root.size,
                .reserved0 = tests[s].root.reserved0,
                .components = (tests[s].components.enabled)
                    ? (struct xkb_state_components_update*)&components
                    : NULL,
            },
            .extra = tests[s].root.extra
        };
        assert_eq(
            "xkb_state_update_synthetic",
            tests[s].status,
            xkb_state_update_synthetic(state, (struct xkb_synthetic_update *)&update,
                                       NULL),
            "%d"
        );
        assert_eq(
            "xkb_machine_process_synthetic",
            tests[s].status,
            xkb_machine_process_synthetic(sm, (struct xkb_synthetic_update *)&update,
                                          events),
            "%d"
        );
    }

    xkb_events_destroy(events);
    xkb_machine_unref(sm);
    xkb_state_unref(state);
    xkb_keymap_unref(keymap);
}

static void
test_state_update_basics(struct xkb_context *ctx)
{
    struct xkb_keymap * const keymap = test_compile_rules(
        ctx, XKB_KEYMAP_FORMAT_TEXT_V1, "evdev",
        "pc104", "pc,pc,pc", NULL, NULL
    );
    assert(keymap);

    struct xkb_machine_builder *builder =
        xkb_machine_builder_new(keymap, NULL, NULL);
    struct xkb_machine * sm = xkb_machine_new(builder, NULL);
    assert(sm);

    /* Unconsummed events: xkb_machine_process_key */
    struct xkb_events * events = xkb_events_new(ctx, NULL, NULL);
    assert(events);
    enum xkb_status status = xkb_machine_process_key(
        sm, KEY_A + EVDEV_OFFSET, XKB_KEY_DOWN, events
    );
    assert(status == XKB_SUCCESS);
    /* Events are not consumed before next call */
    status = xkb_machine_process_key(
        sm, KEY_A + EVDEV_OFFSET, XKB_KEY_UP, events
    );
    assert(status == XKB_SUCCESS);
    /* Press event is lost */
    const struct xkb_event frame = {
        .ctx = ctx,
        .type = XKB_EVENT_TYPE_FRAME,
    };
    struct xkb_event event = {
        .ctx = ctx,
        .type = XKB_EVENT_TYPE_KEY,
        .key = { .keycode = KEY_A + EVDEV_OFFSET, .direction = XKB_KEY_UP }
    };
    check_events_(events, event, frame); /* only 1 non-frame event */
    xkb_events_destroy(events);

    /* Check components update mask */
    events = xkb_events_new(ctx, NULL, NULL);
    assert(events);
    struct xkb_state_components_update components_update = {
        .size = sizeof(components_update),
        .components = 0,
        /* unused until setting the proper component mask */
        .affect_latched_mods = UINT32_MAX,
        .latched_mods = 0x1,
        .affect_locked_mods = UINT32_MAX,
        .locked_mods = 0x4,
        .latched_layout = 1,
        .locked_layout = 1,
        .affect_controls = 0xffff,
        .controls = (uint32_t)XKB_KEYBOARD_CONTROL_A11Y_STICKY_KEYS,
    };
    const struct xkb_synthetic_update state_update = {
        .size = sizeof(state_update),
        .components = &components_update
    };
    const xkb_led_index_t led = _xkb_keymap_led_get_index(keymap, "Group 2");
    const xkb_led_mask_t leds = (UINT32_C(1) << led);
    event = (struct xkb_event) {
        .ctx = ctx,
        .type = XKB_EVENT_TYPE_NONE,
        .components = {
            .changed = XKB_STATE_MODS_LATCHED | XKB_STATE_MODS_LOCKED
                     | XKB_STATE_MODS_EFFECTIVE
                     | XKB_STATE_LAYOUT_LATCHED | XKB_STATE_LAYOUT_LOCKED
                     | XKB_STATE_LAYOUT_EFFECTIVE
                     | XKB_STATE_LEDS
                     | XKB_STATE_CONTROLS_EFFECTIVE,
            .components = {
                .latched_mods = components_update.latched_mods,
                .locked_mods = components_update.locked_mods,
                .mods = components_update.latched_mods
                      | components_update.locked_mods,
                .latched_group = components_update.latched_layout,
                .locked_group = components_update.locked_layout,
                .group = components_update.latched_layout
                       + components_update.locked_layout,
                .leds = leds,
                .controls = components_update.controls,
            }
        }
    };
    struct xkb_state * const state1 =
        xkb_state_new_with_mode(keymap, XKB_STATE_MODE_SERVER, &status);
    assert(state1 && status == XKB_SUCCESS);
    enum xkb_state_component changed = 0;
    status = xkb_state_update_synthetic(state1, &state_update, &changed);
    assert(status == XKB_SUCCESS && !changed);
    status = xkb_machine_process_synthetic(sm, &state_update, events);
    assert(status == XKB_SUCCESS);
    check_events_(events, event); /* No update because unset components mask  */

    components_update.components = event.components.changed;
    status = xkb_state_update_synthetic(state1, &state_update, &changed);
    assert(status == XKB_SUCCESS && changed == event.components.changed);
    status = xkb_machine_process_synthetic(sm, &state_update, events);
    assert(status == XKB_SUCCESS);
    event.type = XKB_EVENT_TYPE_STATE_COMPONENTS;
    check_events_(events, event, frame);
    struct xkb_state * const state2 = xkb_state_new_from_machine(sm, &status);
    assert(state2 && status == XKB_SUCCESS);

    struct xkb_state * states[] = {state1, state2};
    for (size_t s = 0; s < ARRAY_SIZE(states); s++) {
        struct xkb_state * const state = states[s];
        assert(xkb_state_serialize_mods(state, XKB_STATE_MODS_DEPRESSED) == 0);
        assert(xkb_state_serialize_mods(state, XKB_STATE_MODS_LATCHED) ==
            event.components.components.latched_mods);
        assert(xkb_state_serialize_mods(state, XKB_STATE_MODS_LOCKED) ==
            event.components.components.locked_mods);
        assert(xkb_state_serialize_mods(state, XKB_STATE_MODS_EFFECTIVE) ==
            event.components.components.mods);
        assert(xkb_state_serialize_layout(state, XKB_STATE_LAYOUT_DEPRESSED) == 0);
        assert(xkb_state_serialize_layout(state, XKB_STATE_LAYOUT_LATCHED) ==
            (xkb_layout_index_t)event.components.components.latched_group);
        assert(xkb_state_serialize_layout(state, XKB_STATE_LAYOUT_LOCKED) ==
            (xkb_layout_index_t)event.components.components.locked_group);
        assert(xkb_state_serialize_layout(state, XKB_STATE_LAYOUT_EFFECTIVE) ==
            event.components.components.group);
        assert(xkb_state_serialize_leds(state, XKB_STATE_LEDS) ==
            event.components.components.leds);
        assert(xkb_state_serialize_controls(state, XKB_STATE_CONTROLS_EFFECTIVE) ==
               (enum xkb_keyboard_control_flags)event.components.components.controls);
    }

    xkb_state_unref(state1);
    xkb_state_unref(state2);
    xkb_events_destroy(events);
    xkb_machine_unref(sm);

    /* Unconsummed events: xkb_machine_process_synthetic */
    sm = xkb_machine_new(builder, NULL);
    assert(sm);
    events = xkb_events_new(ctx, NULL, NULL);
    assert(events);
    components_update.components = XKB_STATE_MODS_LATCHED;
    status = xkb_machine_process_synthetic(sm, &state_update, events);
    assert(status == XKB_SUCCESS);
    /* Events are not consumed before next call */
    components_update.components = XKB_STATE_MODS_LOCKED;
    status = xkb_machine_process_synthetic(sm, &state_update, events);
    assert(status == XKB_SUCCESS);
    /* First component event is lost */
    event = (struct xkb_event) {
        .ctx = ctx,
        .type = XKB_EVENT_TYPE_STATE_COMPONENTS,
        .components = {
            /* Only locked mods are updated */
            .changed = XKB_STATE_MODS_LOCKED | XKB_STATE_MODS_EFFECTIVE,
            .components = {
                .latched_mods = components_update.latched_mods,
                .locked_mods = components_update.locked_mods,
                .mods = components_update.latched_mods
                      | components_update.locked_mods,
            }
        }
    };
    check_events_(events, event, frame); /* only 1 non-frame event */
    xkb_events_destroy(events);
    xkb_machine_unref(sm);

    xkb_machine_builder_unref(builder);
    xkb_keymap_unref(keymap);
}

static enum xkb_state_component
update_key(struct xkb_machine *sm,
           struct xkb_events *events,
           struct xkb_state *state,
           bool use_machine, xkb_keycode_t key,
           enum xkb_key_direction direction)
{
    if (!use_machine)
        return xkb_state_update_key(state, key, direction);

    assert(xkb_machine_process_key(sm, key, direction, events) == 0);
    const struct xkb_event *event;
    enum xkb_state_component all_changes = 0;
    while ((event = xkb_events_next(events))) {
        enum xkb_state_component changed;
        enum xkb_status status =
            xkb_state_update_event(state, event, &changed);
        assert(status == XKB_SUCCESS);
        all_changes |= changed;

        switch (xkb_event_get_type(event)) {
        case XKB_EVENT_TYPE_INVALID:
            assert(!"invalid event");
            break;
        case XKB_EVENT_TYPE_STATE_COMPONENTS: {
            struct xkb_event_components components = {
                .size = sizeof(components)
            };
            status = xkb_event_get_components(event, &components);
            assert(status == XKB_SUCCESS);
            assert_eq("changed", changed, components.changed, "%d");
            assert_eq("depressed mods",
                      xkb_state_serialize_mods(state, XKB_STATE_MODS_DEPRESSED),
                      components.depressed_mods, "0x%"PRIx32);
            assert_eq("latched mods",
                      xkb_state_serialize_mods(state, XKB_STATE_MODS_LATCHED),
                      components.latched_mods, "0x%"PRIx32);
            assert_eq("locked mods",
                      xkb_state_serialize_mods(state, XKB_STATE_MODS_LOCKED),
                      components.locked_mods, "0x%"PRIx32);
            assert_eq("effective mods",
                      xkb_state_serialize_mods(state, XKB_STATE_MODS_EFFECTIVE),
                      components.mods, "0x%"PRIx32);
            assert_eq("depressed layout",
                      xkb_state_serialize_layout(state, XKB_STATE_LAYOUT_DEPRESSED),
                      components.depressed_layout, "%"PRIu32);
            assert_eq("latched layout",
                      xkb_state_serialize_layout(state, XKB_STATE_LAYOUT_LATCHED),
                      components.latched_layout, "%"PRIu32);
            assert_eq("locked layout",
                      xkb_state_serialize_layout(state, XKB_STATE_LAYOUT_LOCKED),
                      components.locked_layout, "%"PRIu32);
            assert_eq("effective layout",
                      xkb_state_serialize_layout(state, XKB_STATE_LAYOUT_EFFECTIVE),
                      components.layout, "%"PRIu32);
            assert_eq("LEDs",
                      xkb_state_serialize_leds(state, XKB_STATE_LEDS),
                      components.leds, "0x%"PRIx32);
            assert_eq("controls",
                      xkb_state_serialize_controls(state, XKB_STATE_CONTROLS_EFFECTIVE),
                      components.controls, "0x%x");
            break;
        }
        default:
            ; /* Label followed by declaration requires C23 */
            static_assert(XKB_EVENT_TYPE_SWITCH_VIRTUAL_CONSOLE == 7 &&
                          XKB_EVENT_TYPE_SWITCH_VIRTUAL_CONSOLE ==
                          (enum xkb_event_type) _XKB_EVENT_TYPE_MAX,
                          "Missing state event type");
            /* ignore */
        }
    }
    return all_changes;
}

static enum xkb_state_component
update_controls(struct xkb_machine *sm,
                struct xkb_events *events,
                struct xkb_state *state,
                bool use_machine,
                enum xkb_keyboard_control_flags affect,
                enum xkb_keyboard_control_flags controls)
{
    if (use_machine) {
        assert(xkb_machine_update_enabled_controls(sm, events,
                                                   affect, controls)
               == XKB_SUCCESS);
        const struct xkb_event *event;
        enum xkb_state_component changed_acc = 0;
        while ((event = xkb_events_next(events))) {
            enum xkb_state_component changed;
            const enum xkb_status status =
                xkb_state_update_event(state, event, &changed);
            assert(status == XKB_SUCCESS);
            changed_acc |= changed;
        }
        return changed_acc;
    } else {
        return xkb_state_update_enabled_controls(state, affect, controls);
    }
}

static void
test_group_wrap(struct xkb_context *ctx)
{
    static const char keymap_str[] =
        "default xkb_keymap {\n"
        "    xkb_keycodes { <> = 1; };\n"
        "    xkb_types { type \"ONE_LEVEL\" { map[none] = 1; }; };\n"
        "    xkb_symbols {\n"
        "        key <> { [a], [b], [c], [d] };\n"
        "    };\n"
        "};";
    struct xkb_keymap * const keymap = test_compile_buffer(
        ctx, XKB_KEYMAP_FORMAT_TEXT_V1, keymap_str, sizeof(keymap_str)
    );
    assert(keymap);
    const xkb_layout_index_t num_layouts = xkb_keymap_num_layouts(keymap);
    assert(num_layouts == 4);

    struct xkb_machine_builder *builder =
        xkb_machine_builder_new(keymap, NULL, NULL);
    assert(builder);

    enum xkb_status status;
    struct xkb_machine * const sm = xkb_machine_new(builder, &status);
    assert(sm && status == XKB_SUCCESS);
    xkb_machine_builder_unref(builder);

    struct xkb_events * const events = xkb_events_new(ctx, NULL, NULL);
    assert(events);

    assert(xkb_machine_set_layout_out_of_range_policy(
        sm, &(struct xkb_layout_out_of_range_policy) {
            .size = 0,
        }, events) == XKB_ERROR_ABI_INVALID_STRUCT_SIZE
    );
    struct xkb_layout_out_of_range_policy_newer {
        struct xkb_layout_out_of_range_policy current;
        uint32_t extra;
    };
    assert(xkb_machine_set_layout_out_of_range_policy(
        sm, (struct xkb_layout_out_of_range_policy *)
        &(struct xkb_layout_out_of_range_policy_newer) {
            .current = {
                .size = sizeof(struct xkb_layout_out_of_range_policy_newer),
                .mode = XKB_LAYOUT_OUT_OF_RANGE_CLAMP,
            },
            .extra = 0,
        }, events) == XKB_SUCCESS
    );
    assert(xkb_machine_set_layout_out_of_range_policy(
        sm, (struct xkb_layout_out_of_range_policy *)
        &(struct xkb_layout_out_of_range_policy_newer) {
            .current = {
                .size = sizeof(struct xkb_layout_out_of_range_policy_newer)
            },
            .extra = 0xff00,
        }, events) == XKB_ERROR_ABI_FORWARD_COMPAT
    );

    assert(xkb_machine_set_layout_out_of_range_policy(
        sm, &(struct xkb_layout_out_of_range_policy) {
            .size = sizeof(struct xkb_layout_out_of_range_policy),
            .mode = 0xfff,
        }, events) == XKB_ERROR_UNSUPPORTED_LAYOUT_OUT_OF_RANGE_MODE
    );

    assert(xkb_machine_set_layout_out_of_range_policy(
        sm, &(struct xkb_layout_out_of_range_policy) {
            .size = sizeof(struct xkb_layout_out_of_range_policy),
            .mode = XKB_LAYOUT_OUT_OF_RANGE_REDIRECT,
            .redirect = 5,
        }, events) == XKB_ERROR_OUT_OF_KEYMAP_RANGE_LAYOUT
    );

    struct xkb_state * const state = xkb_state_new_from_machine(sm, &status);
    assert(state && status == XKB_SUCCESS);

    const struct xkb_event *event;

    struct {
        enum xkb_layout_out_of_range_mode mode;
        xkb_layout_index_t redirect_group;
        int32_t locked_group;
        xkb_layout_index_t expected_group;
    } tests1[] = {
        /*
         * Explicit: wrap
         */
        {
            .mode = XKB_LAYOUT_OUT_OF_RANGE_WRAP,
            .redirect_group = 0,
            .locked_group = -1,
            .expected_group = num_layouts - 1,
        },
        {
            .mode = XKB_LAYOUT_OUT_OF_RANGE_WRAP,
            .redirect_group = 0,
            .locked_group = (int32_t)num_layouts + 1,
            .expected_group = 1,
        },
        /*
         * Explicit: clamp
         */
        {
            .mode = XKB_LAYOUT_OUT_OF_RANGE_CLAMP,
            .redirect_group = 0,
            .locked_group = -1,
            .expected_group = 0,
        },
        {
            .mode = XKB_LAYOUT_OUT_OF_RANGE_CLAMP,
            .redirect_group = 0,
            .locked_group = (int32_t)num_layouts + 1,
            .expected_group = num_layouts - 1,
        },
        /*
         * Explicit: redirect
         */
        {
            .mode = XKB_LAYOUT_OUT_OF_RANGE_REDIRECT,
            .redirect_group = 2,
            .locked_group = -1,
            .expected_group = 2,
        },
        {
            .mode = XKB_LAYOUT_OUT_OF_RANGE_REDIRECT,
            .redirect_group = 2,
            .locked_group = (int32_t)num_layouts + 1,
            .expected_group = 2,
        },
    };

    for (uint8_t t = 0; t < (uint8_t) ARRAY_SIZE(tests1); t++) {
        fprintf(stderr, "------\n*** %s(test1): #%u ***\n", __func__, t);
        const xkb_layout_index_t layout =
            xkb_state_serialize_layout(state, XKB_STATE_LAYOUT_EFFECTIVE);
        struct xkb_layout_out_of_range_policy policy = {
            .size = sizeof(policy),
            .mode = tests1[t].mode,
            .redirect = tests1[t].redirect_group,
        };
        assert(xkb_machine_set_layout_out_of_range_policy(sm, &policy, events) ==
               XKB_SUCCESS);
        while ((event = xkb_events_next(events))) {
            status = xkb_state_update_event(state, event, NULL);
            assert(status == XKB_SUCCESS);
        }
        /* Only locked group is set and it is already in range, so expect no change */
        assert_eq("unexpected effective group", layout,
                  xkb_state_serialize_layout(state, XKB_STATE_LAYOUT_EFFECTIVE),
                  "%"PRIu32);

        const struct xkb_state_components_update components = {
            .size = sizeof(components),
            .components = XKB_STATE_LAYOUT_LOCKED,
            .locked_layout = tests1[t].locked_group
        };
        const struct xkb_synthetic_update req = {
            .size = sizeof(req),
            .components = &components,
        };
        assert(xkb_machine_process_synthetic(sm, &req, events) == XKB_SUCCESS);
        while ((event = xkb_events_next(events))) {
            status = xkb_state_update_event(state, event, NULL);
            assert(status == XKB_SUCCESS);
        }
        assert_eq("unexpected effective group", tests1[t].expected_group,
                  xkb_state_serialize_layout(state, XKB_STATE_LAYOUT_EFFECTIVE),
                  "%"PRIu32);
    }

    /*
     * Check that xkb_machine_set_layout_out_of_range_policy() may change
     * effective layout
     */
    const struct xkb_state_components_update components = {
        .size = sizeof(components),
        .components = XKB_STATE_LAYOUT_LATCHED | XKB_STATE_LAYOUT_LOCKED,
        .locked_layout = (int32_t)num_layouts - 1,
        .latched_layout = 1,
    };
    const struct xkb_synthetic_update req = {
        .size = sizeof(req),
        .components = &components,
    };
    assert(xkb_machine_process_synthetic(sm, &req, events) == XKB_SUCCESS);
    while ((event = xkb_events_next(events))) {
        status = xkb_state_update_event(state, event, NULL);
        assert(status == XKB_SUCCESS);
    }
    assert_eq("unexpected effective group", 2,
              xkb_state_serialize_layout(state, XKB_STATE_LAYOUT_EFFECTIVE),
              "%"PRIu32);
    struct {
        enum xkb_layout_out_of_range_mode mode;
        xkb_layout_index_t redirect;
        xkb_layout_index_t effective_layout;
    } tests2[] = {
        {
            .mode = XKB_LAYOUT_OUT_OF_RANGE_WRAP,
            .effective_layout = 0,
        },
        {
            .mode = XKB_LAYOUT_OUT_OF_RANGE_CLAMP,
            .effective_layout = num_layouts - 1,
        },
        {
            .mode = XKB_LAYOUT_OUT_OF_RANGE_REDIRECT,
            .redirect = 1,
            .effective_layout = 1,
        },
    };
    for (uint8_t t = 0; t < (uint8_t) ARRAY_SIZE(tests2); t++) {
        fprintf(stderr, "------\n*** %s(test2): #%u ***\n", __func__, t);
        const struct xkb_layout_out_of_range_policy policy = {
            .size = sizeof(policy),
            .mode = tests2[t].mode,
            .redirect = tests2[t].redirect,
        };
        assert(xkb_machine_set_layout_out_of_range_policy(sm, &policy, events) ==
               XKB_SUCCESS);
        while ((event = xkb_events_next(events))) {
            status = xkb_state_update_event(state, event, NULL);
            assert(status == XKB_SUCCESS);
        }
        assert_eq("unexpected effective group", tests2[t].effective_layout,
                  xkb_state_serialize_layout(state, XKB_STATE_LAYOUT_EFFECTIVE),
                  "%"PRIu32);
    }

    xkb_events_destroy(events);
    xkb_state_unref(state);
    xkb_machine_unref(sm);
    xkb_keymap_unref(keymap);
}

static void
test_auto_fixes(struct xkb_context *ctx)
{
    struct xkb_keymap * const keymap =
    test_compile_rules(ctx, XKB_KEYMAP_FORMAT_TEXT_V2,
                       "evdev", "pc104", "us,de", ",T3",
                       "grp:lctrl_lshift_toggle");
    assert(keymap);

    const xkb_mod_mask_t shift = _xkb_keymap_mod_get_mask(keymap, XKB_MOD_NAME_SHIFT);
    const xkb_mod_mask_t ctrl = _xkb_keymap_mod_get_mask(keymap, XKB_MOD_NAME_CTRL);
    const xkb_led_mask_t group2_led =
        UINT32_C(1) << _xkb_keymap_led_get_index(keymap, "Group 2");

    const struct xkb_event frame = {
        .ctx = ctx,
        .type = XKB_EVENT_TYPE_FRAME,
    };

    struct xkb_events * const events = xkb_events_new(ctx, NULL, NULL);
    assert(events);

    /*
     * Auto-fix: layout switch on modifier key – Alt+Caps
     */

    /* Auto-fix: on */
    struct xkb_machine_builder *builder =
        xkb_machine_builder_new(keymap, NULL, NULL);
    assert(builder);
    struct xkb_machine * sm = xkb_machine_new(builder, NULL);
    assert(sm);
    xkb_machine_builder_unref(builder);
    assert(xkb_machine_process_key(sm, KEY_LEFTCTRL + EVDEV_OFFSET,
                                   XKB_KEY_DOWN, events) == XKB_SUCCESS);
    check_events_(
        events,
        {
            .ctx = ctx,
            .type = XKB_EVENT_TYPE_KEY,
            .key = {
                .keycode = KEY_LEFTCTRL + EVDEV_OFFSET,
                .direction = XKB_KEY_DOWN
            }
        },
        {
            .ctx = ctx,
            .type = XKB_EVENT_TYPE_STATE_COMPONENTS,
            .components = {
                .changed = XKB_STATE_MODS_DEPRESSED | XKB_STATE_MODS_EFFECTIVE,
                .components = {
                    .base_mods = ctrl,
                    .mods = ctrl,
                    .locked_group = 0,
                    .group = 0,
                    .leds = 0,
                }
            }
        },
        frame,
    );
    assert(xkb_machine_process_key(sm, KEY_LEFTSHIFT + EVDEV_OFFSET,
                                   XKB_KEY_DOWN, events) == XKB_SUCCESS);
    check_events_(
        events,
        {
            .ctx = ctx,
            .type = XKB_EVENT_TYPE_KEY,
            .key = {
                .keycode = KEY_LEFTSHIFT + EVDEV_OFFSET,
                .direction = XKB_KEY_DOWN
            }
        },
        {
            .ctx = ctx,
            .type = XKB_EVENT_TYPE_STATE_COMPONENTS,
            .components = {
                .changed = XKB_STATE_MODS_DEPRESSED | XKB_STATE_MODS_EFFECTIVE,
                .components = {
                    /*
                     * NOTE: Shift is set, despite not explicitly mapped on the
                     * effective level.
                     */
                    .base_mods = ctrl | shift,
                    .mods = ctrl | shift,
                    .locked_group = 0,
                    .group = 0,
                    .leds = 0,
                }
            }
        },
        frame,
    );
    assert(xkb_machine_process_key(sm, KEY_LEFTSHIFT + EVDEV_OFFSET,
                                   XKB_KEY_UP, events) == XKB_SUCCESS);
    check_events_(
        events,
        {
            .ctx = ctx,
            .type = XKB_EVENT_TYPE_KEY,
            .key = {
                .keycode = KEY_LEFTSHIFT + EVDEV_OFFSET,
                .direction = XKB_KEY_UP
            }
        },
        {
            .ctx = ctx,
            .type = XKB_EVENT_TYPE_STATE_COMPONENTS,
            .components = {
                .changed = XKB_STATE_MODS_DEPRESSED | XKB_STATE_MODS_EFFECTIVE
                         | XKB_STATE_LAYOUT_LOCKED | XKB_STATE_LAYOUT_EFFECTIVE
                         | XKB_STATE_LEDS,
                .components = {
                    .base_mods = ctrl,
                    .mods = ctrl,
                    /* NOTE: group is changed on *release* */
                    .locked_group = 1,
                    .group = 1,
                    .leds = group2_led,
                }
            }
        },
        frame,
    );
    assert(xkb_machine_process_key(sm, KEY_LEFTSHIFT + EVDEV_OFFSET,
                                   XKB_KEY_DOWN, events) == XKB_SUCCESS);
    check_events_(
        events,
        {
            .ctx = ctx,
            .type = XKB_EVENT_TYPE_KEY,
            .key = {
                .keycode = KEY_LEFTSHIFT + EVDEV_OFFSET,
                .direction = XKB_KEY_DOWN
            }
        },
        {
            .ctx = ctx,
            .type = XKB_EVENT_TYPE_STATE_COMPONENTS,
            .components = {
                .changed = XKB_STATE_MODS_DEPRESSED | XKB_STATE_MODS_EFFECTIVE,
                .components = {
                    .base_mods = ctrl | shift,
                    .mods = ctrl | shift,
                    .locked_group = 1,
                    .group = 1,
                    .leds = group2_led,
                }
            }
        },
        frame,
    );
    assert(xkb_machine_process_key(sm, KEY_A + EVDEV_OFFSET,
                                   XKB_KEY_DOWN, events) == XKB_SUCCESS);
    check_events_(
        events,
        {
            .ctx = ctx,
            .type = XKB_EVENT_TYPE_KEY,
            .key = {
                .keycode = KEY_A + EVDEV_OFFSET,
                .direction = XKB_KEY_DOWN
            }
        },
        frame,
    );
    assert(xkb_machine_process_key(sm, KEY_A + EVDEV_OFFSET,
                                   XKB_KEY_UP, events) == XKB_SUCCESS);
    check_events_(
        events,
        {
            .ctx = ctx,
            .type = XKB_EVENT_TYPE_KEY,
            .key = {
                .keycode = KEY_A + EVDEV_OFFSET,
                .direction = XKB_KEY_UP
            }
        },
        frame,
    );
    assert(xkb_machine_process_key(sm, KEY_LEFTSHIFT + EVDEV_OFFSET,
                                   XKB_KEY_UP, events) == XKB_SUCCESS);
    check_events_(
        events,
        {
            .ctx = ctx,
            .type = XKB_EVENT_TYPE_KEY,
            .key = {
                .keycode = KEY_LEFTSHIFT + EVDEV_OFFSET,
                .direction = XKB_KEY_UP
            }
        },
        {
            .ctx = ctx,
            .type = XKB_EVENT_TYPE_STATE_COMPONENTS,
            .components = {
                .changed = XKB_STATE_MODS_DEPRESSED | XKB_STATE_MODS_EFFECTIVE,
                .components = {
                    .base_mods = ctrl,
                    .mods = ctrl,
                    /*
                     * NOTE: no group change: another key was pressed before
                     * <SHIFT> release
                     */
                    .locked_group = 1,
                    .group = 1,
                    .leds = group2_led,
                }
            }
        },
        frame
    );
    xkb_machine_unref(sm);

    /* Auto-fix: off */
    struct xkb_machine_builder_config machine_config = {
        .size = sizeof(machine_config),
        .machine_flags = XKB_MACHINE_DISABLE_LAYOUT_SWITCH_ON_MODIFIER_KEY_FIX,
    };
    builder = xkb_machine_builder_new(keymap, &machine_config, NULL);
    assert(builder);
    sm = xkb_machine_new(builder, NULL);
    assert(sm);
    xkb_machine_builder_unref(builder);
    assert(xkb_machine_process_key(sm, KEY_LEFTCTRL + EVDEV_OFFSET,
                                   XKB_KEY_DOWN, events) == XKB_SUCCESS);
    check_events_(
        events,
        {
            .ctx = ctx,
            .type = XKB_EVENT_TYPE_KEY,
            .key = {
                .keycode = KEY_LEFTCTRL + EVDEV_OFFSET,
                .direction = XKB_KEY_DOWN
            }
        },
        {
            .ctx = ctx,
            .type = XKB_EVENT_TYPE_STATE_COMPONENTS,
            .components = {
                .changed = XKB_STATE_MODS_DEPRESSED | XKB_STATE_MODS_EFFECTIVE,
                .components = {
                    .base_mods = ctrl,
                    .mods = ctrl,
                    .locked_group = 0,
                    .group = 0,
                    .leds = 0,
                }
            }
        },
        frame,
    );
    assert(xkb_machine_process_key(sm, KEY_LEFTSHIFT + EVDEV_OFFSET,
                                   XKB_KEY_DOWN, events) == XKB_SUCCESS);
    check_events_(
        events,
        {
            .ctx = ctx,
            .type = XKB_EVENT_TYPE_KEY,
            .key = {
                .keycode = KEY_LEFTSHIFT + EVDEV_OFFSET,
                .direction = XKB_KEY_DOWN
            }
        },
        {
            .ctx = ctx,
            .type = XKB_EVENT_TYPE_STATE_COMPONENTS,
            .components = {
                .changed = XKB_STATE_LAYOUT_LOCKED | XKB_STATE_LAYOUT_EFFECTIVE
                         | XKB_STATE_LEDS,
                .components = {
                    /* NOTE: Shift is not set */
                    .base_mods = ctrl,
                    .mods = ctrl,
                    /* NOTE: group is changed on *press* */
                    .locked_group = 1,
                    .group = 1,
                    .leds = group2_led,
                }
            }
        },
        frame,
    );
    assert(xkb_machine_process_key(sm, KEY_LEFTSHIFT + EVDEV_OFFSET,
                                   XKB_KEY_UP, events) == XKB_SUCCESS);
    check_events_(
        events,
        {
            .ctx = ctx,
            .type = XKB_EVENT_TYPE_KEY,
            .key = {
                .keycode = KEY_LEFTSHIFT + EVDEV_OFFSET,
                .direction = XKB_KEY_UP
            }
        },
        frame,
    );
    xkb_machine_unref(sm);

    xkb_events_destroy(events);
    xkb_keymap_unref(keymap);
}

static void
test_unlock_caps_on_press(struct xkb_context *ctx)
{
    enum {
        KEY_SET_CAPS = 64,
        KEY_LATCH_CAPS = 65,
        KEY_LOCK_CAPS = 66,
    };

    static const char keymap_str[] =
        "xkb_keymap {\n"
        "  xkb_keycodes {\n"
        "    <SET_CAPS>   = 64;\n"
        "    <LATCH_CAPS> = 65;\n"
        "    <LOCK_CAPS>  = 66;\n"
        "  };\n"
        "  xkb_symbols {\n"
        "    key <SET_CAPS>   { [SetMods(modifiers=Lock, clearLocks)] };\n"
        "    key <LATCH_CAPS> { [LatchMods(modifiers=Lock, clearLocks, latchToLock)] };\n"
        "    key <LOCK_CAPS>  { [LockMods(modifiers=Lock)] };\n"
        "  };\n"
        "};";
    struct xkb_keymap * const keymap = test_compile_buffer(
        ctx, XKB_KEYMAP_FORMAT_TEXT_V2, keymap_str, sizeof(keymap_str)
    );
    assert(keymap);

    const xkb_mod_mask_t caps = _xkb_keymap_mod_get_mask(keymap, XKB_MOD_NAME_CAPS);

    const struct xkb_event frame = {
        .ctx = ctx,
        .type = XKB_EVENT_TYPE_FRAME,
    };

    struct xkb_events * const events = xkb_events_new(ctx, NULL, NULL);
    assert(events);

    static const struct xkb_machine_builder_config machine_config = {
        .size = sizeof(machine_config),
        .machine_flags = XKB_MACHINE_UNLOCK_MODS_ON_PRESS,
    };
    struct xkb_machine_builder *builder =
        xkb_machine_builder_new(keymap, &machine_config, NULL);
    assert(builder);

    static const struct xkb_machine_builder_a11y_update a11y_config = {
        .size = sizeof(a11y_config),
        .affect_flags = XKB_A11Y_STICKY_KEYS_LATCH_TO_LOCK,
        .flags = XKB_A11Y_STICKY_KEYS_LATCH_TO_LOCK,
    };
    assert(xkb_machine_builder_update_a11y(builder, &a11y_config) == XKB_SUCCESS);

    struct xkb_machine * sm = xkb_machine_new(builder, NULL);
    assert(sm);
    xkb_machine_builder_unref(builder);

    /*
     * LockMods()
     */
    assert(xkb_machine_process_key(sm, KEY_LOCK_CAPS, XKB_KEY_DOWN, events) ==
           XKB_SUCCESS);
    check_events_(
        events,
        {
            .ctx = ctx,
            .type = XKB_EVENT_TYPE_KEY,
            .key = {
                .keycode = KEY_LOCK_CAPS,
                .direction = XKB_KEY_DOWN
            }
        },
        {
            .ctx = ctx,
            .type = XKB_EVENT_TYPE_STATE_COMPONENTS,
            .components = {
                .changed = XKB_STATE_MODS_DEPRESSED | XKB_STATE_MODS_LOCKED
                         | XKB_STATE_MODS_EFFECTIVE,
                .components = {
                    .base_mods = caps,
                    .locked_mods = caps,
                    .mods = caps,
                }
            },
        },
        frame,
    );
    assert(xkb_machine_process_key(sm, KEY_LOCK_CAPS, XKB_KEY_UP, events) ==
           XKB_SUCCESS);
    check_events_(
        events,
        {
            .ctx = ctx,
            .type = XKB_EVENT_TYPE_KEY,
            .key = {
                .keycode = KEY_LOCK_CAPS,
                .direction = XKB_KEY_UP
            }
        },
        {
            .ctx = ctx,
            .type = XKB_EVENT_TYPE_STATE_COMPONENTS,
            .components = {
                .changed = XKB_STATE_MODS_DEPRESSED,
                .components = {
                    .base_mods = 0,
                    .locked_mods = caps,
                    .mods = caps,
                }
            },
        },
        frame,
    );
    assert(xkb_machine_process_key(sm, KEY_LOCK_CAPS, XKB_KEY_DOWN, events) ==
           XKB_SUCCESS);
    check_events_(
        events,
        {
            .ctx = ctx,
            .type = XKB_EVENT_TYPE_KEY,
            .key = {
                .keycode = KEY_LOCK_CAPS,
                .direction = XKB_KEY_DOWN
            }
        },
        {
            .ctx = ctx,
            .type = XKB_EVENT_TYPE_STATE_COMPONENTS,
            .components = {
                .changed = XKB_STATE_MODS_LOCKED | XKB_STATE_MODS_EFFECTIVE,
                .components = {
                    .base_mods = 0,
                    .locked_mods = 0,
                    .mods = 0,
                }
            },
        },
        frame,
    );
    assert(xkb_machine_process_key(sm, KEY_LOCK_CAPS, XKB_KEY_UP, events) ==
           XKB_SUCCESS);
    check_events_(
        events,
        {
            .ctx = ctx,
            .type = XKB_EVENT_TYPE_KEY,
            .key = {
                .keycode = KEY_LOCK_CAPS,
                .direction = XKB_KEY_UP
            }
        },
        frame,
    );
    /* Lock caps again in order to test unlocking via SetMods() */
    assert(xkb_machine_process_key(sm, KEY_LOCK_CAPS, XKB_KEY_DOWN, events) ==
    XKB_SUCCESS);
    check_events_(
        events,
        {
            .ctx = ctx,
            .type = XKB_EVENT_TYPE_KEY,
            .key = {
                .keycode = KEY_LOCK_CAPS,
                .direction = XKB_KEY_DOWN
            }
        },
        {
            .ctx = ctx,
            .type = XKB_EVENT_TYPE_STATE_COMPONENTS,
            .components = {
                .changed = XKB_STATE_MODS_DEPRESSED | XKB_STATE_MODS_LOCKED
                | XKB_STATE_MODS_EFFECTIVE,
                .components = {
                    .base_mods = caps,
                    .locked_mods = caps,
                    .mods = caps,
                }
            },
        },
        frame,
    );
    assert(xkb_machine_process_key(sm, KEY_LOCK_CAPS, XKB_KEY_UP, events) ==
    XKB_SUCCESS);
    check_events_(
        events,
        {
            .ctx = ctx,
            .type = XKB_EVENT_TYPE_KEY,
            .key = {
                .keycode = KEY_LOCK_CAPS,
                .direction = XKB_KEY_UP
            }
        },
        {
            .ctx = ctx,
            .type = XKB_EVENT_TYPE_STATE_COMPONENTS,
            .components = {
                .changed = XKB_STATE_MODS_DEPRESSED,
                .components = {
                    .base_mods = 0,
                    .locked_mods = caps,
                    .mods = caps,
                }
            },
        },
        frame,
    );

    /*
     * SetMods()
     */
    assert(xkb_machine_process_key(sm, KEY_SET_CAPS, XKB_KEY_DOWN, events) ==
    XKB_SUCCESS);
    check_events_(
        events,
        {
            .ctx = ctx,
            .type = XKB_EVENT_TYPE_KEY,
            .key = {
                .keycode = KEY_SET_CAPS,
                .direction = XKB_KEY_DOWN
            }
        },
        {
            .ctx = ctx,
            .type = XKB_EVENT_TYPE_STATE_COMPONENTS,
            .components = {
                .changed = XKB_STATE_MODS_LOCKED | XKB_STATE_MODS_EFFECTIVE,
                .components = {
                    .base_mods = 0,
                    .locked_mods = 0,
                    .mods = 0,
                }
            },
        },
        frame,
    );
    assert(xkb_machine_process_key(sm, KEY_SET_CAPS, XKB_KEY_UP, events) ==
    XKB_SUCCESS);
    check_events_(
        events,
        {
            .ctx = ctx,
            .type = XKB_EVENT_TYPE_KEY,
            .key = {
                .keycode = KEY_SET_CAPS,
                .direction = XKB_KEY_UP
            }
        },
        frame,
    );

    /*
     * LatchMods(), SetMods() + sticky-keys
     */
    /* Ensure sticky keys is on, so we can test SetMods() locking */
    static const struct xkb_state_components_update components = {
        .size = sizeof(components),
        .components = XKB_STATE_CONTROLS_EFFECTIVE,
        .affect_controls = XKB_KEYBOARD_CONTROL_A11Y_STICKY_KEYS,
        .controls = XKB_KEYBOARD_CONTROL_A11Y_STICKY_KEYS,
    };
    static const struct xkb_synthetic_update update = {
        .size = sizeof(update),
        .components = &components,
    };
    assert(xkb_machine_process_synthetic(sm, &update, events) == XKB_SUCCESS);
    for (xkb_keycode_t key = KEY_LATCH_CAPS; key >= KEY_SET_CAPS; key--) {
        assert(xkb_machine_process_key(sm, key, XKB_KEY_DOWN, events) ==
               XKB_SUCCESS);
        check_events_(
            events,
            {
                .ctx = ctx,
                .type = XKB_EVENT_TYPE_KEY,
                .key = {
                    .keycode = key,
                    .direction = XKB_KEY_DOWN
                }
            },
            {
                .ctx = ctx,
                .type = XKB_EVENT_TYPE_STATE_COMPONENTS,
                .components = {
                    .changed = XKB_STATE_MODS_DEPRESSED | XKB_STATE_MODS_EFFECTIVE,
                    .components = {
                        .base_mods = caps,
                        .latched_mods = 0,
                        .locked_mods = 0,
                        .mods = caps,
                        .controls = CONTROL_STICKY_KEYS,
                    }
                },
            },
            frame,
        );
        assert(xkb_machine_process_key(sm, key, XKB_KEY_UP, events) ==
               XKB_SUCCESS);
        check_events_(
            events,
            {
                .ctx = ctx,
                .type = XKB_EVENT_TYPE_KEY,
                .key = {
                    .keycode = key,
                    .direction = XKB_KEY_UP
                }
            },
            {
                .ctx = ctx,
                .type = XKB_EVENT_TYPE_STATE_COMPONENTS,
                .components = {
                    .changed = XKB_STATE_MODS_DEPRESSED | XKB_STATE_MODS_LATCHED,
                    .components = {
                        .base_mods = 0,
                        .latched_mods = caps,
                        .locked_mods = 0,
                        .mods = caps,
                        .controls = CONTROL_STICKY_KEYS,
                    }
                },
            },
            frame,
        );
        assert(xkb_machine_process_key(sm, key, XKB_KEY_DOWN, events) ==
               XKB_SUCCESS);
        check_events_(
            events,
            {
                .ctx = ctx,
                .type = XKB_EVENT_TYPE_KEY,
                .key = {
                    .keycode = key,
                    .direction = XKB_KEY_DOWN
                }
            },
            {
                .ctx = ctx,
                .type = XKB_EVENT_TYPE_STATE_COMPONENTS,
                .components = {
                    .changed = XKB_STATE_MODS_DEPRESSED | XKB_STATE_MODS_LATCHED
                             | XKB_STATE_MODS_LOCKED,
                    .components = {
                        .base_mods = caps,
                        .latched_mods = 0,
                        .locked_mods = caps,
                        .mods = caps,
                        .controls = CONTROL_STICKY_KEYS,
                    }
                },
            },
            frame,
        );
        assert(xkb_machine_process_key(sm, key, XKB_KEY_UP, events) ==
               XKB_SUCCESS);
        check_events_(
            events,
            {
                .ctx = ctx,
                .type = XKB_EVENT_TYPE_KEY,
                .key = {
                    .keycode = key,
                    .direction = XKB_KEY_UP
                }
            },
            {
                .ctx = ctx,
                .type = XKB_EVENT_TYPE_STATE_COMPONENTS,
                .components = {
                    .changed = XKB_STATE_MODS_DEPRESSED,
                    .components = {
                        .base_mods = 0,
                        .latched_mods = 0,
                        .locked_mods = caps,
                        .mods = caps,
                        .controls = CONTROL_STICKY_KEYS,
                    }
                },
            },
            frame,
        );
        assert(xkb_machine_process_key(sm, key, XKB_KEY_DOWN, events) ==
               XKB_SUCCESS);
        check_events_(
            events,
            {
                .ctx = ctx,
                .type = XKB_EVENT_TYPE_KEY,
                .key = {
                    .keycode = key,
                    .direction = XKB_KEY_DOWN
                }
            },
            {
                .ctx = ctx,
                .type = XKB_EVENT_TYPE_STATE_COMPONENTS,
                .components = {
                    .changed = XKB_STATE_MODS_LOCKED | XKB_STATE_MODS_EFFECTIVE,
                    .components = {
                        .base_mods = 0,
                        .locked_mods = 0,
                        .mods = 0,
                        .controls = CONTROL_STICKY_KEYS,
                    }
                },
            },
            frame,
        );
        assert(xkb_machine_process_key(sm, key, XKB_KEY_UP, events) ==
               XKB_SUCCESS);
        check_events_(
            events,
            {
                .ctx = ctx,
                .type = XKB_EVENT_TYPE_KEY,
                .key = {
                    .keycode = key,
                    .direction = XKB_KEY_UP
                }
            },
            frame,
        );
    }

    xkb_machine_unref(sm);
    xkb_events_destroy(events);
    xkb_keymap_unref(keymap);
}

static void
test_sticky_keys(struct xkb_context *ctx)
{
    struct xkb_keymap * const keymap = test_compile_rmlvo(
        ctx, XKB_KEYMAP_FORMAT_TEXT_V1,
        "evdev", "pc104", "ca,cz,de", NULL, "controls,grp:lwin_switch,grp:menu_toggle"
    );
    assert(keymap);

    struct xkb_machine_builder *builder =
        xkb_machine_builder_new(keymap, NULL, NULL);
    assert(builder);
    struct xkb_machine *sm = xkb_machine_new(builder, NULL);
    assert(sm);
    xkb_machine_builder_unref(builder);
    struct xkb_events *events = xkb_events_new(ctx, NULL, NULL);
    assert(events);
    struct xkb_state *state = xkb_state_new(keymap);
    assert(state);

    const xkb_mod_mask_t shift = xkb_keymap_mod_get_mask2(keymap,
                                                          XKB_MOD_INDEX_SHIFT);
    const xkb_mod_mask_t caps = xkb_keymap_mod_get_mask2(keymap,
                                                          XKB_MOD_INDEX_CAPS);
    const xkb_mod_mask_t ctrl = xkb_keymap_mod_get_mask2(keymap,
                                                         XKB_MOD_INDEX_CTRL);

    xkb_mod_mask_t mods = 0;
    enum xkb_keyboard_control_flags controls;
    enum xkb_state_component changed;

    controls = xkb_state_serialize_controls(state, XKB_STATE_CONTROLS_EFFECTIVE);
    assert(controls == 0);

    enum sticky_key_activation {
        STICKY_KEY_ACTION_SETCONTROLS = 0,
        STICKY_KEY_ACTION_LOCKCONTROLS,
        STICKY_KEY_EVENTS_API,
        STICKY_KEY_LEGACY_API,
    };

    enum sticky_key_activation tests[] = {
        STICKY_KEY_ACTION_SETCONTROLS,
        STICKY_KEY_ACTION_LOCKCONTROLS,
        STICKY_KEY_EVENTS_API,
        STICKY_KEY_LEGACY_API,
    };

    for (uint8_t t = 0; t < (uint8_t) ARRAY_SIZE(tests); t++) {
        fprintf(stderr, "------\n*** %s: #%u ***\n", __func__, t);

        const bool use_events = tests[t] == STICKY_KEY_EVENTS_API;

        /* Enable controls */
        switch (tests[t]) {
        case STICKY_KEY_ACTION_SETCONTROLS:
            /* SetControls() */
            changed = update_key(sm, events, state, use_events,
                                 KEY_F1 + EVDEV_OFFSET, XKB_KEY_DOWN);
            assert(changed == XKB_STATE_CONTROLS_EFFECTIVE);
            break;
        case STICKY_KEY_ACTION_LOCKCONTROLS:
            /* LockControls() */
            changed = update_key(sm, events, state, use_events,
                                 KEY_F2 + EVDEV_OFFSET, XKB_KEY_DOWN);
            assert(changed == XKB_STATE_CONTROLS_EFFECTIVE);
            controls = xkb_state_serialize_controls(state, XKB_STATE_CONTROLS_EFFECTIVE);
            assert(controls == XKB_KEYBOARD_CONTROL_A11Y_STICKY_KEYS);
            changed = update_key(sm, events, state, use_events,
                                 KEY_F2 + EVDEV_OFFSET, XKB_KEY_UP);
            assert(changed == 0);
            break;
        case STICKY_KEY_EVENTS_API: {
            changed = update_controls(sm, events, state, true,
                                      XKB_KEYBOARD_CONTROL_A11Y_STICKY_KEYS,
                                      XKB_KEYBOARD_CONTROL_A11Y_STICKY_KEYS);
            assert(changed == XKB_STATE_CONTROLS_EFFECTIVE);
            controls = xkb_state_serialize_controls(state, XKB_STATE_CONTROLS_EFFECTIVE);
            assert(controls == XKB_KEYBOARD_CONTROL_A11Y_STICKY_KEYS);
            break;
        }
        case STICKY_KEY_LEGACY_API:
            changed = xkb_state_update_enabled_controls(
                state,
                XKB_KEYBOARD_CONTROL_A11Y_STICKY_KEYS,
                XKB_KEYBOARD_CONTROL_A11Y_STICKY_KEYS
            );
            assert(changed == XKB_STATE_CONTROLS_EFFECTIVE);
            controls = xkb_state_serialize_controls(state, XKB_STATE_CONTROLS_EFFECTIVE);
            assert(controls == XKB_KEYBOARD_CONTROL_A11Y_STICKY_KEYS);
            break;
        }
        controls = xkb_state_serialize_controls(state, XKB_STATE_CONTROLS_EFFECTIVE);
        assert(controls == XKB_KEYBOARD_CONTROL_A11Y_STICKY_KEYS);

        /* Latch shift (sticky) */
        changed = update_key(sm, events, state, use_events,
                             KEY_LEFTSHIFT + EVDEV_OFFSET, XKB_KEY_DOWN);
        assert(changed == (XKB_STATE_MODS_DEPRESSED | XKB_STATE_MODS_EFFECTIVE));
        changed = update_key(sm, events, state, use_events,
                             KEY_LEFTSHIFT + EVDEV_OFFSET, XKB_KEY_UP);
        assert(changed == (XKB_STATE_MODS_DEPRESSED | XKB_STATE_MODS_LATCHED));
        mods = xkb_state_serialize_mods(state, XKB_STATE_MODS_EFFECTIVE);
        assert(mods == shift);

        /* No latch-to-lock */
        changed = update_key(sm, events, state, use_events,
                             KEY_LEFTSHIFT + EVDEV_OFFSET, XKB_KEY_DOWN);
        assert(changed == (XKB_STATE_MODS_DEPRESSED | XKB_STATE_MODS_LATCHED));
        changed = update_key(sm, events, state, use_events,
                             KEY_LEFTSHIFT + EVDEV_OFFSET, XKB_KEY_UP);
        assert(changed == (XKB_STATE_MODS_DEPRESSED | XKB_STATE_MODS_EFFECTIVE));
        mods = xkb_state_serialize_mods(state, XKB_STATE_MODS_EFFECTIVE);
        assert(mods == 0);

        /* Latch shift (sticky) and control */
        changed = update_key(sm, events, state, use_events,
                             KEY_LEFTSHIFT + EVDEV_OFFSET, XKB_KEY_DOWN);
        assert(changed == (XKB_STATE_MODS_DEPRESSED | XKB_STATE_MODS_EFFECTIVE));
        changed = update_key(sm, events, state, use_events,
                             KEY_LEFTSHIFT + EVDEV_OFFSET, XKB_KEY_UP);
        assert(changed == (XKB_STATE_MODS_DEPRESSED | XKB_STATE_MODS_LATCHED));
        mods = xkb_state_serialize_mods(state, XKB_STATE_MODS_EFFECTIVE);
        assert(mods == shift);
        changed = update_key(sm, events, state, use_events,
                             KEY_LEFTCTRL + EVDEV_OFFSET, XKB_KEY_DOWN);
        assert(changed == (XKB_STATE_MODS_DEPRESSED | XKB_STATE_MODS_EFFECTIVE));
        changed = update_key(sm, events, state, use_events,
                             KEY_LEFTCTRL + EVDEV_OFFSET, XKB_KEY_UP);
        assert(changed == (XKB_STATE_MODS_DEPRESSED | XKB_STATE_MODS_LATCHED));
        mods = xkb_state_serialize_mods(state, XKB_STATE_MODS_EFFECTIVE);
        assert(mods == (shift | ctrl));
        changed = update_key(sm, events, state, use_events,
                             KEY_Q + EVDEV_OFFSET, XKB_KEY_DOWN);
        assert(changed == (XKB_STATE_MODS_LATCHED | XKB_STATE_MODS_EFFECTIVE));
        changed = update_key(sm, events, state, use_events,
                             KEY_Q + EVDEV_OFFSET, XKB_KEY_UP);
        assert(changed == 0);

        /* Latch (sticky) & lock groups */
        changed = update_key(sm, events, state, use_events,
                             KEY_COMPOSE + EVDEV_OFFSET, XKB_KEY_DOWN);
        assert(changed == (XKB_STATE_LAYOUT_LOCKED | XKB_STATE_LAYOUT_EFFECTIVE |
                           XKB_STATE_LEDS));
        changed = update_key(sm, events, state, use_events,
                             KEY_COMPOSE + EVDEV_OFFSET, XKB_KEY_UP);
        assert(changed == 0);
        assert(xkb_state_serialize_layout(state, XKB_STATE_LAYOUT_LOCKED) == 1);
        assert(xkb_state_serialize_layout(state, XKB_STATE_LAYOUT_EFFECTIVE) == 1);
        changed = update_key(sm, events, state, use_events,
                             KEY_LEFTMETA + EVDEV_OFFSET, XKB_KEY_DOWN);
        assert(changed == (XKB_STATE_LAYOUT_DEPRESSED | XKB_STATE_LAYOUT_EFFECTIVE));
        changed = update_key(sm, events, state, use_events,
                             KEY_LEFTMETA + EVDEV_OFFSET, XKB_KEY_UP);
        assert(changed == (XKB_STATE_LAYOUT_DEPRESSED | XKB_STATE_LAYOUT_LATCHED));
        assert(xkb_state_serialize_layout(state, XKB_STATE_LAYOUT_LATCHED) == 1);
        assert(xkb_state_serialize_layout(state, XKB_STATE_LAYOUT_LOCKED) == 1);
        assert(xkb_state_serialize_layout(state, XKB_STATE_LAYOUT_EFFECTIVE) == 2);

        /* Latch shift (sticky) and lock Caps */
        changed = update_key(sm, events, state, use_events,
                             KEY_LEFTSHIFT + EVDEV_OFFSET, XKB_KEY_DOWN);
        assert(changed == (XKB_STATE_MODS_DEPRESSED | XKB_STATE_MODS_EFFECTIVE));
        changed = update_key(sm, events, state, use_events,
                             KEY_LEFTSHIFT + EVDEV_OFFSET, XKB_KEY_UP);
        assert(changed == (XKB_STATE_MODS_DEPRESSED | XKB_STATE_MODS_LATCHED));
        mods = xkb_state_serialize_mods(state, XKB_STATE_MODS_EFFECTIVE);
        assert(mods == shift);
        changed = update_key(sm, events, state, use_events,
                             KEY_CAPSLOCK + EVDEV_OFFSET, XKB_KEY_DOWN);
        assert(changed == (XKB_STATE_MODS_DEPRESSED | XKB_STATE_MODS_LOCKED |
                           XKB_STATE_MODS_EFFECTIVE | XKB_STATE_LEDS));
        changed = update_key(sm, events, state, use_events,
                             KEY_CAPSLOCK + EVDEV_OFFSET, XKB_KEY_UP);
        assert(changed == (XKB_STATE_MODS_DEPRESSED));
        mods = xkb_state_serialize_mods(state, XKB_STATE_MODS_EFFECTIVE);
        assert(mods == (shift | caps));

        /* Disable controls */
        switch (tests[t]) {
        case STICKY_KEY_ACTION_SETCONTROLS:
            /* SetControls() */
            changed = update_key(sm, events, state, use_events,
                                 KEY_F1 + EVDEV_OFFSET, XKB_KEY_UP);
            assert(changed == (XKB_STATE_CONTROLS_EFFECTIVE |
                               XKB_STATE_LAYOUT_LATCHED |
                               XKB_STATE_LAYOUT_LOCKED |
                               XKB_STATE_LAYOUT_EFFECTIVE |
                               XKB_STATE_MODS_LATCHED |
                               XKB_STATE_MODS_LOCKED |
                               XKB_STATE_MODS_EFFECTIVE |
                               XKB_STATE_LEDS));
            break;
        case STICKY_KEY_ACTION_LOCKCONTROLS:
            /* LockControls() */
            changed = update_key(sm, events, state, use_events,
                                 KEY_F2 + EVDEV_OFFSET, XKB_KEY_DOWN);
            assert(changed == (XKB_STATE_MODS_LATCHED |
                               XKB_STATE_MODS_EFFECTIVE |
                               XKB_STATE_LAYOUT_LATCHED |
                               XKB_STATE_LAYOUT_EFFECTIVE));
            mods = xkb_state_serialize_mods(state, XKB_STATE_MODS_EFFECTIVE);
            assert(mods == caps);
            changed = update_key(sm, events, state, use_events,
                                 KEY_F2 + EVDEV_OFFSET, XKB_KEY_UP);
            assert(changed == (XKB_STATE_CONTROLS_EFFECTIVE |
                               XKB_STATE_LAYOUT_LOCKED |
                               XKB_STATE_LAYOUT_EFFECTIVE |
                               XKB_STATE_MODS_LOCKED |
                               XKB_STATE_MODS_EFFECTIVE |
                               XKB_STATE_LEDS));
            break;
        case STICKY_KEY_EVENTS_API: {
            changed = update_controls(sm, events, state, true,
                                      XKB_KEYBOARD_CONTROL_A11Y_STICKY_KEYS, 0);
            assert(changed == (XKB_STATE_CONTROLS_EFFECTIVE |
                               XKB_STATE_LAYOUT_LATCHED |
                               XKB_STATE_LAYOUT_LOCKED |
                               XKB_STATE_LAYOUT_EFFECTIVE |
                               XKB_STATE_MODS_LATCHED |
                               XKB_STATE_MODS_LOCKED |
                               XKB_STATE_MODS_EFFECTIVE |
                               XKB_STATE_LEDS));
            break;
        }
        case STICKY_KEY_LEGACY_API:
            changed = xkb_state_update_enabled_controls(
                state, XKB_KEYBOARD_CONTROL_A11Y_STICKY_KEYS, 0
            );
            assert(changed == (XKB_STATE_CONTROLS_EFFECTIVE |
                               XKB_STATE_LAYOUT_LATCHED |
                               XKB_STATE_LAYOUT_LOCKED |
                               XKB_STATE_LAYOUT_EFFECTIVE |
                               XKB_STATE_MODS_LATCHED |
                               XKB_STATE_MODS_LOCKED |
                               XKB_STATE_MODS_EFFECTIVE |
                               XKB_STATE_LEDS));
            break;
        }
        controls = xkb_state_serialize_controls(state, XKB_STATE_CONTROLS_EFFECTIVE);
        assert(controls == 0);
        mods = xkb_state_serialize_mods(state, XKB_STATE_MODS_EFFECTIVE);
        assert(mods == 0);
        assert(xkb_state_serialize_layout(state, XKB_STATE_LAYOUT_EFFECTIVE) == 0);

        /* Mods are not latched anymore */
        changed = update_key(sm, events, state, use_events,
                             KEY_LEFTSHIFT + EVDEV_OFFSET, XKB_KEY_DOWN);
        assert(changed == (XKB_STATE_MODS_DEPRESSED | XKB_STATE_MODS_EFFECTIVE));
        changed = update_key(sm, events, state, use_events,
                             KEY_LEFTSHIFT + EVDEV_OFFSET, XKB_KEY_UP);
        assert(changed == (XKB_STATE_MODS_DEPRESSED | XKB_STATE_MODS_EFFECTIVE));
        mods = xkb_state_serialize_mods(state, XKB_STATE_MODS_EFFECTIVE);
        assert(mods == 0);

        controls = xkb_state_serialize_controls(state, XKB_STATE_CONTROLS_EFFECTIVE);
        assert(controls == 0);
    }

    xkb_state_unref(state);
    xkb_events_destroy(events);
    xkb_machine_unref(sm);

    /*
     * Test latch-to-lock
     */

    struct xkb_machine_builder * const sm_builder =
        xkb_machine_builder_new(keymap, NULL, NULL);
    assert(sm_builder);
    const struct xkb_machine_builder_a11y_update a11y_update = {
        .size = sizeof(a11y_update),
        .affect_flags = XKB_A11Y_STICKY_KEYS_LATCH_TO_LOCK,
        .flags = XKB_A11Y_STICKY_KEYS_LATCH_TO_LOCK
    };
    assert(xkb_machine_builder_update_a11y(sm_builder, &a11y_update) ==
           XKB_SUCCESS);
    sm = xkb_machine_new(sm_builder, NULL);
    assert(sm);
    xkb_machine_builder_unref(sm_builder);
    events = xkb_events_new(ctx, NULL, NULL);
    assert(events);
    state = xkb_state_new_from_machine(sm, NULL);
    assert(state);
    update_controls(sm, events, state, true,
                    XKB_KEYBOARD_CONTROL_A11Y_STICKY_KEYS,
                    XKB_KEYBOARD_CONTROL_A11Y_STICKY_KEYS);

    /* Latch shift */
    changed = update_key(sm, events, state, true,
                         KEY_LEFTSHIFT + EVDEV_OFFSET, XKB_KEY_DOWN);
    assert(changed == (XKB_STATE_MODS_DEPRESSED | XKB_STATE_MODS_EFFECTIVE));
    changed = update_key(sm, events, state, true,
                         KEY_LEFTSHIFT + EVDEV_OFFSET, XKB_KEY_UP);
    assert(changed == (XKB_STATE_MODS_DEPRESSED | XKB_STATE_MODS_LATCHED));
    mods = xkb_state_serialize_mods(state, XKB_STATE_MODS_LATCHED);
    assert(mods == shift);
    mods = xkb_state_serialize_mods(state, XKB_STATE_MODS_EFFECTIVE);
    assert(mods == shift);
    /* Lock shift */
    changed = update_key(sm, events, state, true,
                         KEY_LEFTSHIFT + EVDEV_OFFSET, XKB_KEY_DOWN);
    assert(changed == ( XKB_STATE_MODS_DEPRESSED |
                        XKB_STATE_MODS_LATCHED |
                        XKB_STATE_MODS_LOCKED |
                        XKB_STATE_LEDS /* shift-lock */));
    mods = xkb_state_serialize_mods(state, XKB_STATE_MODS_DEPRESSED);
    assert(mods == shift);
    mods = xkb_state_serialize_mods(state, XKB_STATE_MODS_LATCHED);
    assert(mods == 0);
    mods = xkb_state_serialize_mods(state, XKB_STATE_MODS_LOCKED);
    assert(mods == shift);
    changed = update_key(sm, events, state, true,
                         KEY_LEFTSHIFT + EVDEV_OFFSET, XKB_KEY_UP);
    assert(changed == XKB_STATE_MODS_DEPRESSED);
    mods = xkb_state_serialize_mods(state, XKB_STATE_MODS_EFFECTIVE);
    assert(mods == shift);
    /* Unlock shift */
    changed = update_key(sm, events, state, true,
                         KEY_LEFTSHIFT + EVDEV_OFFSET, XKB_KEY_DOWN);
    assert(changed == XKB_STATE_MODS_DEPRESSED);
    changed = update_key(sm, events, state, true,
                         KEY_LEFTSHIFT + EVDEV_OFFSET, XKB_KEY_UP);
    assert(changed == ( XKB_STATE_MODS_DEPRESSED |
                        XKB_STATE_MODS_LOCKED |
                        XKB_STATE_MODS_EFFECTIVE |
                        XKB_STATE_LEDS /* shift-lock */));
    mods = xkb_state_serialize_mods(state, XKB_STATE_MODS_EFFECTIVE);
    assert(mods == 0);

    xkb_state_unref(state);
    xkb_events_destroy(events);
    xkb_machine_unref(sm);

    xkb_keymap_unref(keymap);
}

static void
test_redirect_key(struct xkb_context *ctx)
{
    struct xkb_keymap * const keymap = test_compile_file(
        ctx, XKB_KEYMAP_FORMAT_TEXT_V1, "keymaps/redirect-key-1.xkb"
    );
    assert(keymap);

    struct xkb_machine_builder *builder =
        xkb_machine_builder_new(keymap, NULL, NULL);
    assert(builder);

    struct xkb_machine *sm = xkb_machine_new(builder, NULL);
    assert(sm);
    xkb_machine_builder_unref(builder);

    static const xkb_mod_mask_t shift = UINT32_C(1) << XKB_MOD_INDEX_SHIFT;
    static const xkb_mod_mask_t ctrl = UINT32_C(1) << XKB_MOD_INDEX_CTRL;

    struct xkb_events *events = xkb_events_new(ctx, NULL, NULL);
    assert(events);

    assert(test_key_seq2(
        keymap, sm, events,
        KEY_A, BOTH,   XKB_KEY_a, NEXT,
        KEY_A, DOWN,   XKB_KEY_a, NEXT,
        KEY_A, REPEAT, XKB_KEY_a, NEXT,
        KEY_A, UP,     XKB_KEY_a, NEXT,
        KEY_S, BOTH,   XKB_KEY_a, NEXT,
        KEY_S, DOWN,   XKB_KEY_a, NEXT,
        KEY_S, REPEAT, XKB_KEY_a, NEXT,
        KEY_S, UP,     XKB_KEY_a, NEXT,
        KEY_D, BOTH,   XKB_KEY_s, NEXT,
        KEY_D, DOWN,   XKB_KEY_s, NEXT,
        KEY_D, REPEAT, XKB_KEY_s, NEXT,
        KEY_D, UP,     XKB_KEY_s, FINISH
    ));

    xkb_machine_update_latched_locked(sm, events, 0, 0, false, 0,
                                      ctrl, ctrl, false, 0);

    const struct xkb_event frame = {
        .ctx = ctx,
        .type = XKB_EVENT_TYPE_FRAME,
    };

    const struct {
        xkb_keycode_t keycode;
        bool repeats;
        struct test_events {
            struct xkb_event events[5];
            unsigned int events_count;
        } down;
        struct test_events up;
    } tests[] = {
        {
            .keycode = KEY_A + EVDEV_OFFSET,
            .repeats = false,
            .down = {
                .events = {
                    {
                        .ctx = ctx,
                        .type = XKB_EVENT_TYPE_KEY,
                        .key = {
                            .keycode = KEY_A + EVDEV_OFFSET,
                            .direction = XKB_KEY_DOWN
                        }
                    },
                    frame,
                },
                .events_count = 2
            },
            .up = {
                .events = {
                    {
                        .ctx = ctx,
                        .type = XKB_EVENT_TYPE_KEY,
                        .key = {
                            .keycode = KEY_A + EVDEV_OFFSET,
                            .direction = XKB_KEY_UP
                        }
                    },
                    frame,
                },
                .events_count = 2
            }
        },
        {
            .keycode = KEY_S + EVDEV_OFFSET,
            .repeats = true,
            .down = {
                .events = {
                    {
                        .ctx = ctx,
                        .type = XKB_EVENT_TYPE_KEY,
                        .key = {
                            .keycode = KEY_A + EVDEV_OFFSET,
                            .direction = XKB_KEY_DOWN
                        }
                    },
                    frame,
                },
                .events_count = 2
            },
            .up = {
                .events = {
                    {
                        .ctx = ctx,
                        .type = XKB_EVENT_TYPE_KEY,
                        .key = {
                            .keycode = KEY_A + EVDEV_OFFSET,
                            .direction = XKB_KEY_UP
                        }
                    },
                    frame,
                },
                .events_count = 2
            }
        },
        {
            .keycode = KEY_D + EVDEV_OFFSET,
            .repeats = true,
            .down = {
                .events = {
                    {
                        .ctx = ctx,
                        .type = XKB_EVENT_TYPE_STATE_COMPONENTS,
                        .components = {
                            .components = {
                                .base_mods = shift,
                                .latched_mods = shift,
                                .locked_mods = shift,
                                .mods = shift,
                            },
                            .changed = XKB_STATE_MODS_DEPRESSED
                                     | XKB_STATE_MODS_LATCHED
                                     | XKB_STATE_MODS_LOCKED
                                     | XKB_STATE_MODS_EFFECTIVE
                        }
                    },
                    frame,
                    {
                        .ctx = ctx,
                        .type = XKB_EVENT_TYPE_KEY,
                        .key = {
                            .keycode = KEY_S + EVDEV_OFFSET,
                            .direction = XKB_KEY_DOWN
                        }
                    },
                    {
                        .ctx = ctx,
                        .type = XKB_EVENT_TYPE_STATE_COMPONENTS,
                        .components = {
                            .components = {
                                .base_mods = 0,
                                .latched_mods = 0,
                                .locked_mods = ctrl,
                                .mods = ctrl,
                            },
                            .changed = XKB_STATE_MODS_DEPRESSED
                                     | XKB_STATE_MODS_LATCHED
                                     | XKB_STATE_MODS_LOCKED
                                     | XKB_STATE_MODS_EFFECTIVE
                        }
                    },
                    frame,
                },
                .events_count = 5
            },
            .up = {
                .events = {
                    {
                        .ctx = ctx,
                        .type = XKB_EVENT_TYPE_STATE_COMPONENTS,
                        .components = {
                            .components = {
                                .base_mods = shift,
                                .latched_mods = shift,
                                .locked_mods = shift,
                                .mods = shift,
                            },
                            .changed = XKB_STATE_MODS_DEPRESSED
                                     | XKB_STATE_MODS_LATCHED
                                     | XKB_STATE_MODS_LOCKED
                                     | XKB_STATE_MODS_EFFECTIVE
                        }
                    },
                    frame,
                    {
                        .ctx = ctx,
                        .type = XKB_EVENT_TYPE_KEY,
                        .key = {
                            .keycode = KEY_S + EVDEV_OFFSET,
                            .direction = XKB_KEY_UP
                        }
                    },
                    {
                        .ctx = ctx,
                        .type = XKB_EVENT_TYPE_STATE_COMPONENTS,
                        .components = {
                            .components = {
                                .base_mods = 0,
                                .latched_mods = 0,
                                .locked_mods = ctrl,
                                .mods = ctrl,
                            },
                            .changed = XKB_STATE_MODS_DEPRESSED
                                     | XKB_STATE_MODS_LATCHED
                                     | XKB_STATE_MODS_LOCKED
                                     | XKB_STATE_MODS_EFFECTIVE
                        }
                    },
                    frame,
                },
                .events_count = 5
            }
        },
    };

    for (uint8_t t = 0; t < (uint8_t) ARRAY_SIZE(tests); t++) {
        fprintf(stderr, "------\n*** %s: #%u, keycode: %"PRIu32" ***\n",
                __func__, t, tests[t].keycode);
        assert(xkb_keymap_key_repeats(keymap, tests[t].keycode) ==
               tests[t].repeats);
        fprintf(stderr, "+++ Key down +++\n");
        assert(xkb_machine_process_key(sm, tests[t].keycode,
                                       XKB_KEY_DOWN, events) == XKB_SUCCESS);
        assert(check_events(events, tests[t].down.events,
                            tests[t].down.events_count));
        fprintf(stderr, "+++ Key repeat +++\n");
        assert(xkb_machine_process_key(sm, tests[t].keycode,
                                       XKB_KEY_REPEATED, events) == XKB_SUCCESS);
        if (tests[t].repeats) {
            struct xkb_event ref[ARRAY_SIZE(tests->down.events)] = {0};
            memcpy(ref, tests[t].down.events, sizeof(tests->down.events));
            unsigned event_idx =
                (tests[t].down.events_count == ARRAY_SIZE(tests[t].down.events))
                    ? 2 /* has state events */
                    : 0;
            ref[event_idx].key.direction =
                XKB_KEY_REPEATED;
            assert(check_events(events, ref, tests[t].down.events_count));
        } else {
            assert(check_events(events, NULL, 0));
        }
        fprintf(stderr, "+++ Key up +++\n");
        assert(xkb_machine_process_key(sm, tests[t].keycode,
                                       XKB_KEY_UP, events) == XKB_SUCCESS);
        assert(check_events(events, tests[t].up.events,
                            tests[t].up.events_count));
    }

    xkb_events_destroy(events);
    xkb_machine_unref(sm);
    xkb_keymap_unref(keymap);
}

static void
test_mouse_keys(struct xkb_context *ctx)
{
    struct xkb_keymap * const keymap =
        test_compile_rules(ctx, XKB_KEYMAP_FORMAT_TEXT_V2,
                           "evdev", "pc104", "us", "",
                           "keypad:pointer-extra,lv3:ralt_latch");
    assert(keymap);

    struct xkb_machine_builder * const builder =
        xkb_machine_builder_new(keymap, NULL, NULL);
    assert(builder);

    struct xkb_machine * const sm = xkb_machine_new(builder, NULL);
    assert(sm);
    xkb_machine_builder_unref(builder);

    struct xkb_events *events = xkb_events_new(ctx, NULL, NULL);
    assert(events);

    const xkb_mod_mask_t level3 =
        _xkb_keymap_mod_get_mask(keymap, XKB_VMOD_NAME_LEVEL3);

    const xkb_led_index_t mouse_keys_idx =
        _xkb_keymap_led_get_index(keymap, "Mouse Keys");
    const xkb_led_mask_t mouse_keys = (UINT32_C(1) << mouse_keys_idx);

    const struct xkb_event frame = {
        .ctx = ctx,
        .type = XKB_EVENT_TYPE_FRAME,
    };

    const struct {
        xkb_keycode_t keycode;
        enum key_directions directions;
        bool repeats;
        struct test_events {
            struct xkb_event events[3];
            unsigned int events_count;
        } down;
        struct test_events repeat;
        struct test_events up;
    } tests[] = {
        /*
         * Mouse keys: off
         */

        /* Latch LevelThree */
        {
            .keycode = KEY_RIGHTALT + EVDEV_OFFSET,
            .repeats = false,
            .directions = XKB_KEY_TAP | XKB_KEY_REPEAT,
            .down = {
                .events = {
                    {
                        .ctx = ctx,
                        .type = XKB_EVENT_TYPE_KEY,
                        .key = {
                            .keycode = KEY_RIGHTALT + EVDEV_OFFSET,
                            .direction = XKB_KEY_DOWN
                        }
                    },
                    {
                        .ctx = ctx,
                        .type = XKB_EVENT_TYPE_STATE_COMPONENTS,
                        .components = {
                            .changed = XKB_STATE_MODS_DEPRESSED
                                     | XKB_STATE_MODS_EFFECTIVE,
                            .components = {
                                .base_mods = level3,
                                .latched_mods = 0,
                                .mods = level3,
                            }
                        }
                    },
                    frame,
                },
                .events_count = 3
            },
            .repeat = {
                .events = {
                    {
                        .ctx = ctx,
                        .type = XKB_EVENT_TYPE_KEY,
                        .key = {
                            .keycode = KEY_RIGHTALT + EVDEV_OFFSET,
                            .direction = XKB_KEY_REPEATED
                        }
                    },
                    frame,
                },
                .events_count = 2
            },
            .up = {
                .events = {
                    {
                        .ctx = ctx,
                        .type = XKB_EVENT_TYPE_KEY,
                        .key = {
                            .keycode = KEY_RIGHTALT + EVDEV_OFFSET,
                            .direction = XKB_KEY_UP
                        }
                    },
                    {
                        .ctx = ctx,
                        .type = XKB_EVENT_TYPE_STATE_COMPONENTS,
                        .components = {
                            .changed = XKB_STATE_MODS_DEPRESSED
                                     | XKB_STATE_MODS_LATCHED,
                            .components = {
                                .base_mods = 0,
                                .latched_mods = level3,
                                .mods = level3,
                            }
                        }
                    },
                    frame,
                },
                .events_count = 3
            }
        },

        /* Deactivated: move pointer (breaks latch) */
        {
            .keycode = KEY_KP7 + EVDEV_OFFSET,
            .repeats = true,
            .directions = XKB_KEY_TAP | XKB_KEY_REPEAT,
            .down = {
                .events = {
                    {
                        .ctx = ctx,
                        .type = XKB_EVENT_TYPE_KEY,
                        .key = {
                            .keycode = KEY_KP7 + EVDEV_OFFSET,
                            .direction = XKB_KEY_DOWN
                        }
                    },
                    {
                        .ctx = ctx,
                        .type = XKB_EVENT_TYPE_STATE_COMPONENTS,
                        .components = {
                            .changed = XKB_STATE_MODS_LATCHED
                                     | XKB_STATE_MODS_EFFECTIVE,
                            .components = {
                                .latched_mods = 0,
                                .mods = 0,
                            }
                        }
                    },
                    frame,
                },
                .events_count = 3
            },
            .repeat = {
                .events = {
                    {
                        .ctx = ctx,
                        .type = XKB_EVENT_TYPE_KEY,
                        .key = {
                            .keycode = KEY_KP7 + EVDEV_OFFSET,
                            .direction = XKB_KEY_REPEATED
                        }
                    },
                    frame,
                },
                .events_count = 2
            },
            .up = {
                .events = {
                    {
                        .ctx = ctx,
                        .type = XKB_EVENT_TYPE_KEY,
                        .key = {
                            .keycode = KEY_KP7 + EVDEV_OFFSET,
                            .direction = XKB_KEY_UP
                        }
                    },
                    frame,
                },
                .events_count = 2
            }
        },

        /* Latch LevelThree */
        {
            .keycode = KEY_RIGHTALT + EVDEV_OFFSET,
            .repeats = false,
            .directions = XKB_KEY_TAP,
            .down = {
                .events = {
                    {
                        .ctx = ctx,
                        .type = XKB_EVENT_TYPE_KEY,
                        .key = {
                            .keycode = KEY_RIGHTALT + EVDEV_OFFSET,
                            .direction = XKB_KEY_DOWN
                        }
                    },
                    {
                        .ctx = ctx,
                        .type = XKB_EVENT_TYPE_STATE_COMPONENTS,
                        .components = {
                            .changed = XKB_STATE_MODS_DEPRESSED
                                     | XKB_STATE_MODS_EFFECTIVE,
                            .components = {
                                .base_mods = level3,
                                .latched_mods = 0,
                                .mods = level3,
                            }
                        }
                    },
                    frame,
                },
                .events_count = 3
            },
            .repeat = { .events_count = 0 },
            .up = {
                .events = {
                    {
                        .ctx = ctx,
                        .type = XKB_EVENT_TYPE_KEY,
                        .key = {
                            .keycode = KEY_RIGHTALT + EVDEV_OFFSET,
                            .direction = XKB_KEY_UP
                        }
                    },
                    {
                        .ctx = ctx,
                        .type = XKB_EVENT_TYPE_STATE_COMPONENTS,
                        .components = {
                            .changed = XKB_STATE_MODS_DEPRESSED
                                     | XKB_STATE_MODS_LATCHED,
                            .components = {
                                .base_mods = 0,
                                .latched_mods = level3,
                                .mods = level3,
                            }
                        }
                    },
                    frame,
                },
                .events_count = 3
            }
        },

        /* Deactivated: button (breaks latch) */
        {
            .keycode = KEY_KP5 + EVDEV_OFFSET,
            .repeats = true,
            .directions = XKB_KEY_TAP | XKB_KEY_REPEAT,
            .down = {
                .events = {
                    {
                        .ctx = ctx,
                        .type = XKB_EVENT_TYPE_KEY,
                        .key = {
                            .keycode = KEY_KP5 + EVDEV_OFFSET,
                            .direction = XKB_KEY_DOWN
                        }
                    },
                    {
                        .ctx = ctx,
                        .type = XKB_EVENT_TYPE_STATE_COMPONENTS,
                        .components = {
                            .changed = XKB_STATE_MODS_LATCHED
                                     | XKB_STATE_MODS_EFFECTIVE,
                            .components = {
                                .latched_mods = 0,
                                .mods = 0,
                            }
                        }
                    },
                    frame,
                },
                .events_count = 3
            },
            .repeat = {
                .events = {
                    {
                        .ctx = ctx,
                        .type = XKB_EVENT_TYPE_KEY,
                        .key = {
                            .keycode = KEY_KP5 + EVDEV_OFFSET,
                            .direction = XKB_KEY_REPEATED
                        }
                    },
                    frame,
                },
                .events_count = 2
            },
            .up = {
                .events = {
                    {
                        .ctx = ctx,
                        .type = XKB_EVENT_TYPE_KEY,
                        .key = {
                            .keycode = KEY_KP5 + EVDEV_OFFSET,
                            .direction = XKB_KEY_UP
                        }
                    },
                    frame,
                },
                .events_count = 2
            }
        },

        /* Latch LevelThree */
        {
            .keycode = KEY_RIGHTALT + EVDEV_OFFSET,
            .repeats = false,
            .directions = XKB_KEY_TAP,
            .down = {
                .events = {
                    {
                        .ctx = ctx,
                        .type = XKB_EVENT_TYPE_KEY,
                        .key = {
                            .keycode = KEY_RIGHTALT + EVDEV_OFFSET,
                            .direction = XKB_KEY_DOWN
                        }
                    },
                    {
                        .ctx = ctx,
                        .type = XKB_EVENT_TYPE_STATE_COMPONENTS,
                        .components = {
                            .changed = XKB_STATE_MODS_DEPRESSED
                                     | XKB_STATE_MODS_EFFECTIVE,
                            .components = {
                                .base_mods = level3,
                                .latched_mods = 0,
                                .mods = level3,
                            }
                        }
                    },
                    frame,
                },
                .events_count = 3
            },
            .repeat = { .events_count = 0 },
            .up = {
                .events = {
                    {
                        .ctx = ctx,
                        .type = XKB_EVENT_TYPE_KEY,
                        .key = {
                            .keycode = KEY_RIGHTALT + EVDEV_OFFSET,
                            .direction = XKB_KEY_UP
                        }
                    },
                    {
                        .ctx = ctx,
                        .type = XKB_EVENT_TYPE_STATE_COMPONENTS,
                        .components = {
                            .changed = XKB_STATE_MODS_DEPRESSED
                                     | XKB_STATE_MODS_LATCHED,
                            .components = {
                                .base_mods = 0,
                                .latched_mods = level3,
                                .mods = level3,
                            }
                        }
                    },
                    frame,
                },
                .events_count = 3
            }
        },

        /* Deactivated: lock button (breaks latch) */
        {
            .keycode = KEY_KP0 + EVDEV_OFFSET,
            .repeats = true,
            .directions = XKB_KEY_TAP | XKB_KEY_REPEAT,
            .down = {
                .events = {
                    {
                        .ctx = ctx,
                        .type = XKB_EVENT_TYPE_KEY,
                        .key = {
                            .keycode = KEY_KP0 + EVDEV_OFFSET,
                            .direction = XKB_KEY_DOWN
                        }
                    },
                    {
                        .ctx = ctx,
                        .type = XKB_EVENT_TYPE_STATE_COMPONENTS,
                        .components = {
                            .changed = XKB_STATE_MODS_LATCHED
                                     | XKB_STATE_MODS_EFFECTIVE,
                            .components = {
                                .latched_mods = 0,
                                .mods = 0,
                            }
                        }
                    },
                    frame,
                },
                .events_count = 3
            },
            .repeat = {
                .events = {
                    {
                        .ctx = ctx,
                        .type = XKB_EVENT_TYPE_KEY,
                        .key = {
                            .keycode = KEY_KP0 + EVDEV_OFFSET,
                            .direction = XKB_KEY_REPEATED
                        }
                    },
                    frame,
                },
                .events_count = 2
            },
            .up = {
                .events = {
                    {
                        .ctx = ctx,
                        .type = XKB_EVENT_TYPE_KEY,
                        .key = {
                            .keycode = KEY_KP0 + EVDEV_OFFSET,
                            .direction = XKB_KEY_UP
                        }
                    },
                    frame,
                },
                .events_count = 2
            }
        },

        /* Latch LevelThree */
        {
            .keycode = KEY_RIGHTALT + EVDEV_OFFSET,
            .repeats = false,
            .directions = XKB_KEY_TAP,
            .down = {
                .events = {
                    {
                        .ctx = ctx,
                        .type = XKB_EVENT_TYPE_KEY,
                        .key = {
                            .keycode = KEY_RIGHTALT + EVDEV_OFFSET,
                            .direction = XKB_KEY_DOWN
                        }
                    },
                    {
                        .ctx = ctx,
                        .type = XKB_EVENT_TYPE_STATE_COMPONENTS,
                        .components = {
                            .changed = XKB_STATE_MODS_DEPRESSED
                                     | XKB_STATE_MODS_EFFECTIVE,
                            .components = {
                                .base_mods = level3,
                                .latched_mods = 0,
                                .mods = level3,
                            }
                        }
                    },
                    frame,
                },
                .events_count = 3
            },
            .repeat = { .events_count = 0 },
            .up = {
                .events = {
                    {
                        .ctx = ctx,
                        .type = XKB_EVENT_TYPE_KEY,
                        .key = {
                            .keycode = KEY_RIGHTALT + EVDEV_OFFSET,
                            .direction = XKB_KEY_UP
                        }
                    },
                    {
                        .ctx = ctx,
                        .type = XKB_EVENT_TYPE_STATE_COMPONENTS,
                        .components = {
                            .changed = XKB_STATE_MODS_DEPRESSED
                                     | XKB_STATE_MODS_LATCHED,
                            .components = {
                                .base_mods = 0,
                                .latched_mods = level3,
                                .mods = level3,
                            }
                        }
                    },
                    frame,
                },
                .events_count = 3
            }
        },

        /* Deactivated: set default button (breaks latch) */
        {
            .keycode = KEY_KPASTERISK + EVDEV_OFFSET,
            .repeats = true,
            .directions = XKB_KEY_TAP | XKB_KEY_REPEAT,
            .down = {
                .events = {
                    {
                        .ctx = ctx,
                        .type = XKB_EVENT_TYPE_KEY,
                        .key = {
                            .keycode = KEY_KPASTERISK + EVDEV_OFFSET,
                            .direction = XKB_KEY_DOWN
                        }
                    },
                    {
                        .ctx = ctx,
                        .type = XKB_EVENT_TYPE_STATE_COMPONENTS,
                        .components = {
                            .changed = XKB_STATE_MODS_LATCHED
                                     | XKB_STATE_MODS_EFFECTIVE,
                            .components = {
                                .latched_mods = 0,
                                .mods = 0,
                            }
                        }
                    },
                    frame,
                },
                .events_count = 3
            },
            .repeat = {
                .events = {
                    {
                        .ctx = ctx,
                        .type = XKB_EVENT_TYPE_KEY,
                        .key = {
                            .keycode = KEY_KPASTERISK + EVDEV_OFFSET,
                            .direction = XKB_KEY_REPEATED
                        }
                    },
                    frame,
                },
                .events_count = 2
            },
            .up = {
                .events = {
                    {
                        .ctx = ctx,
                        .type = XKB_EVENT_TYPE_KEY,
                        .key = {
                            .keycode = KEY_KPASTERISK + EVDEV_OFFSET,
                            .direction = XKB_KEY_UP
                        }
                    },
                    frame,
                },
                .events_count = 2
            }
        },

        /*
         * Enable mouse keys
         */
        {
            .keycode = KEY_KPPLUSMINUS + EVDEV_OFFSET,
            .repeats = false,
            .directions = XKB_KEY_TAP,
            .down = {
                .events = {
                    {
                        .ctx = ctx,
                        .type = XKB_EVENT_TYPE_KEY,
                        .key = {
                            .keycode = KEY_KPPLUSMINUS + EVDEV_OFFSET,
                            .direction = XKB_KEY_DOWN
                        }
                    },
                    {
                        .ctx = ctx,
                        .type = XKB_EVENT_TYPE_STATE_COMPONENTS,
                        .components = {
                            .changed = XKB_STATE_CONTROLS_EFFECTIVE
                                     | XKB_STATE_LEDS,
                            .components = {
                                .controls = CONTROL_MOUSE_KEYS,
                                .leds = mouse_keys,
                            },
                        }
                    },
                    frame,
                },
                .events_count = 3
            },
            .up = {
                .events = {
                    {
                        .ctx = ctx,
                        .type = XKB_EVENT_TYPE_KEY,
                        .key = {
                            .keycode = KEY_KPPLUSMINUS + EVDEV_OFFSET,
                            .direction = XKB_KEY_UP
                        }
                    },
                    frame,
                },
                .events_count = 2
            },
        },

        /* Latch LevelThree */
        {
            .keycode = KEY_RIGHTALT + EVDEV_OFFSET,
            .repeats = false,
            .directions = XKB_KEY_TAP | XKB_KEY_REPEAT,
            .down = {
                .events = {
                    {
                        .ctx = ctx,
                        .type = XKB_EVENT_TYPE_KEY,
                        .key = {
                            .keycode = KEY_RIGHTALT + EVDEV_OFFSET,
                            .direction = XKB_KEY_DOWN
                        }
                    },
                    {
                        .ctx = ctx,
                        .type = XKB_EVENT_TYPE_STATE_COMPONENTS,
                        .components = {
                            .changed = XKB_STATE_MODS_DEPRESSED
                                     | XKB_STATE_MODS_EFFECTIVE,
                            .components = {
                                .base_mods = level3,
                                .mods = level3,
                                .controls = CONTROL_MOUSE_KEYS,
                                .leds = mouse_keys,
                            }
                        }
                    },
                    frame,
                },
                .events_count = 3
            },
            .repeat = {
                .events = {
                    {
                        .ctx = ctx,
                        .type = XKB_EVENT_TYPE_KEY,
                        .key = {
                            .keycode = KEY_RIGHTALT + EVDEV_OFFSET,
                            .direction = XKB_KEY_REPEATED
                        }
                    },
                    frame,
                },
                .events_count = 2
            },
            .up = {
                .events = {
                    {
                        .ctx = ctx,
                        .type = XKB_EVENT_TYPE_KEY,
                        .key = {
                            .keycode = KEY_RIGHTALT + EVDEV_OFFSET,
                            .direction = XKB_KEY_UP
                        }
                    },
                    {
                        .ctx = ctx,
                        .type = XKB_EVENT_TYPE_STATE_COMPONENTS,
                        .components = {
                            .changed = XKB_STATE_MODS_DEPRESSED
                                     | XKB_STATE_MODS_LATCHED,
                            .components = {
                                .base_mods = 0,
                                .latched_mods = level3,
                                .mods = level3,
                                .controls = CONTROL_MOUSE_KEYS,
                                .leds = mouse_keys,
                            }
                        }
                    },
                    frame,
                },
                .events_count = 3
            }
        },

        /*
         * Mouse keys: on
         */

        /* Motion */
        {
            .keycode = KEY_KP7 + EVDEV_OFFSET,
            .repeats = true,
            .directions = XKB_KEY_TAP | XKB_KEY_REPEAT,
            .down = {
                .events = {
                    {
                        .ctx = ctx,
                        .type = XKB_EVENT_TYPE_POINTER_MOTION,
                        .pointer_motion = {
                            .size = sizeof(tests->down.events->pointer_motion),
                            .flags = XKB_POINTER_MOTION_REPEATS,
                            .x = -1,
                            .y = -1,
                        }
                    },
                    frame,
                },
                .events_count = 2
            },
            .repeat = {
                .events = {
                    {
                        .ctx = ctx,
                        .type = XKB_EVENT_TYPE_POINTER_MOTION,
                        .pointer_motion = {
                            .size = sizeof(tests->down.events->pointer_motion),
                            .flags = XKB_POINTER_MOTION_REPEATS,
                            .x = -1,
                            .y = -1,
                        }
                    },
                    frame,
                },
                .events_count = 2
            },
            .up = { .events_count = 0 }
        },

        /* Button: separate press/release */
        {
            .keycode = KEY_KP5 + EVDEV_OFFSET,
            .repeats = true,
            .directions = XKB_KEY_TAP | XKB_KEY_REPEAT,
            .down = {
                .events = {
                    {
                        .ctx = ctx,
                        .type = XKB_EVENT_TYPE_POINTER_BUTTON,
                        .pointer_button = {
                            .size = sizeof(tests->down.events->pointer_button),
                            .button = 1,
                            .state = XKB_POINTER_BUTTON_PRESSED,
                            .count = 0,
                        }
                    },
                    {
                        .ctx = ctx,
                        .type = XKB_EVENT_TYPE_STATE_COMPONENTS,
                        .components = {
                            .changed = XKB_STATE_MODS_LATCHED
                                     | XKB_STATE_MODS_EFFECTIVE,
                            .components = {
                                .latched_mods = 0,
                                .mods = 0,
                                .controls = CONTROL_MOUSE_KEYS,
                                .leds = mouse_keys,
                            }
                        }
                    },
                    frame,
                },
                .events_count = 3
            },
            .repeat = { .events_count = 0 },
            .up = {
                .events = {
                    {
                        .ctx = ctx,
                        .type = XKB_EVENT_TYPE_POINTER_BUTTON,
                        .pointer_button = {
                            .size = sizeof(tests->down.events->pointer_button),
                            .button = 1,
                            .state = XKB_POINTER_BUTTON_RELEASED,
                            .count = 0,
                        }
                    },
                    frame,
                },
                .events_count = 2
            }
        },

        /* Latch LevelThree */
        {
            .keycode = KEY_RIGHTALT + EVDEV_OFFSET,
            .repeats = false,
            .directions = XKB_KEY_TAP,
            .down = {
                .events = {
                    {
                        .ctx = ctx,
                        .type = XKB_EVENT_TYPE_KEY,
                        .key = {
                            .keycode = KEY_RIGHTALT + EVDEV_OFFSET,
                            .direction = XKB_KEY_DOWN
                        }
                    },
                    {
                        .ctx = ctx,
                        .type = XKB_EVENT_TYPE_STATE_COMPONENTS,
                        .components = {
                            .changed = XKB_STATE_MODS_DEPRESSED
                                     | XKB_STATE_MODS_EFFECTIVE,
                            .components = {
                                .base_mods = level3,
                                .mods = level3,
                                .controls = CONTROL_MOUSE_KEYS,
                                .leds = mouse_keys,
                            }
                        }
                    },
                    frame,
                },
                .events_count = 3
            },
            .repeat = { .events_count = 0 },
            .up = {
                .events = {
                    {
                        .ctx = ctx,
                        .type = XKB_EVENT_TYPE_KEY,
                        .key = {
                            .keycode = KEY_RIGHTALT + EVDEV_OFFSET,
                            .direction = XKB_KEY_UP
                        }
                    },
                    {
                        .ctx = ctx,
                        .type = XKB_EVENT_TYPE_STATE_COMPONENTS,
                        .components = {
                            .changed = XKB_STATE_MODS_DEPRESSED
                                     | XKB_STATE_MODS_LATCHED,
                            .components = {
                                .base_mods = 0,
                                .latched_mods = level3,
                                .mods = level3,
                                .controls = CONTROL_MOUSE_KEYS,
                                .leds = mouse_keys,
                            }
                        }
                    },
                    frame,
                },
                .events_count = 3
            }
        },

        /* Button: double click */
        {
            .keycode = KEY_KPPLUS + EVDEV_OFFSET,
            .repeats = true,
            .directions = XKB_KEY_TAP | XKB_KEY_REPEAT,
            .down = {
                .events = {
                    {
                        .ctx = ctx,
                        .type = XKB_EVENT_TYPE_POINTER_BUTTON,
                        .pointer_button = {
                            .size = sizeof(tests->down.events->pointer_button),
                            .button = 1,
                            .state = XKB_POINTER_BUTTON_CLICK,
                            .count = 2,
                        }
                    },
                    {
                        .ctx = ctx,
                        .type = XKB_EVENT_TYPE_STATE_COMPONENTS,
                        .components = {
                            .changed = XKB_STATE_MODS_LATCHED
                                     | XKB_STATE_MODS_EFFECTIVE,
                            .components = {
                                .latched_mods = 0,
                                .mods = 0,
                                .controls = CONTROL_MOUSE_KEYS,
                                .leds = mouse_keys,
                            }
                        }
                    },
                    frame,
                },
                .events_count = 3
            },
            .repeat = { .events_count = 0 },
            .up = { .events_count = 0 },
        },

        /* Latch LevelThree */
        {
            .keycode = KEY_RIGHTALT + EVDEV_OFFSET,
            .repeats = false,
            .directions = XKB_KEY_TAP,
            .down = {
                .events = {
                    {
                        .ctx = ctx,
                        .type = XKB_EVENT_TYPE_KEY,
                        .key = {
                            .keycode = KEY_RIGHTALT + EVDEV_OFFSET,
                            .direction = XKB_KEY_DOWN
                        }
                    },
                    {
                        .ctx = ctx,
                        .type = XKB_EVENT_TYPE_STATE_COMPONENTS,
                        .components = {
                            .changed = XKB_STATE_MODS_DEPRESSED
                                     | XKB_STATE_MODS_EFFECTIVE,
                            .components = {
                                .base_mods = level3,
                                .mods = level3,
                                .controls = CONTROL_MOUSE_KEYS,
                                .leds = mouse_keys,
                            }
                        }
                    },
                    frame,
                },
                .events_count = 3
            },
            .repeat = { .events_count = 0 },
            .up = {
                .events = {
                    {
                        .ctx = ctx,
                        .type = XKB_EVENT_TYPE_KEY,
                        .key = {
                            .keycode = KEY_RIGHTALT + EVDEV_OFFSET,
                            .direction = XKB_KEY_UP
                        }
                    },
                    {
                        .ctx = ctx,
                        .type = XKB_EVENT_TYPE_STATE_COMPONENTS,
                        .components = {
                            .changed = XKB_STATE_MODS_DEPRESSED
                                     | XKB_STATE_MODS_LATCHED,
                            .components = {
                                .base_mods = 0,
                                .latched_mods = level3,
                                .mods = level3,
                                .controls = CONTROL_MOUSE_KEYS,
                                .leds = mouse_keys,
                            }
                        }
                    },
                    frame,
                },
                .events_count = 3
            }
        },

        /* Button: lock 1 */
        {
            .keycode = KEY_KP0 + EVDEV_OFFSET,
            .repeats = true,
            .directions = XKB_KEY_TAP | XKB_KEY_REPEAT,
            .down = {
                .events = {
                    {
                        .ctx = ctx,
                        .type = XKB_EVENT_TYPE_POINTER_BUTTON,
                        .pointer_button = {
                            .size = sizeof(tests->down.events->pointer_button),
                            .button = 1,
                            .state = XKB_POINTER_BUTTON_PRESSED,
                            .count = 0,
                        }
                    },
                    {
                        .ctx = ctx,
                        .type = XKB_EVENT_TYPE_STATE_COMPONENTS,
                        .components = {
                            .changed = XKB_STATE_MODS_LATCHED
                                     | XKB_STATE_MODS_EFFECTIVE,
                            .components = {
                                .latched_mods = 0,
                                .mods = 0,
                                .controls = CONTROL_MOUSE_KEYS,
                                .leds = mouse_keys,
                            }
                        }
                    },
                    frame,
                },
                .events_count = 3
            },
            .repeat = { .events_count = 0 },
            .up = { .events_count = 0 },
        },

        /* Latch LevelThree */
        {
            .keycode = KEY_RIGHTALT + EVDEV_OFFSET,
            .repeats = false,
            .directions = XKB_KEY_TAP,
            .down = {
                .events = {
                    {
                        .ctx = ctx,
                        .type = XKB_EVENT_TYPE_KEY,
                        .key = {
                            .keycode = KEY_RIGHTALT + EVDEV_OFFSET,
                            .direction = XKB_KEY_DOWN
                        }
                    },
                    {
                        .ctx = ctx,
                        .type = XKB_EVENT_TYPE_STATE_COMPONENTS,
                        .components = {
                            .changed = XKB_STATE_MODS_DEPRESSED
                                     | XKB_STATE_MODS_EFFECTIVE,
                            .components = {
                                .base_mods = level3,
                                .mods = level3,
                                .controls = CONTROL_MOUSE_KEYS,
                                .leds = mouse_keys,
                            }
                        }
                    },
                    frame,
                },
                .events_count = 3
            },
            .repeat = { .events_count = 0 },
            .up = {
                .events = {
                    {
                        .ctx = ctx,
                        .type = XKB_EVENT_TYPE_KEY,
                        .key = {
                            .keycode = KEY_RIGHTALT + EVDEV_OFFSET,
                            .direction = XKB_KEY_UP
                        }
                    },
                    {
                        .ctx = ctx,
                        .type = XKB_EVENT_TYPE_STATE_COMPONENTS,
                        .components = {
                            .changed = XKB_STATE_MODS_DEPRESSED
                                     | XKB_STATE_MODS_LATCHED,
                            .components = {
                                .base_mods = 0,
                                .latched_mods = level3,
                                .mods = level3,
                                .controls = CONTROL_MOUSE_KEYS,
                                .leds = mouse_keys,
                            }
                        }
                    },
                    frame,
                },
                .events_count = 3
            }
        },

        /* Button: unlock 1 */
        {
            .keycode = KEY_KPDOT + EVDEV_OFFSET,
            .repeats = true,
            .directions = XKB_KEY_TAP | XKB_KEY_REPEAT,
            .down = {
                .events = {
                    {
                        .ctx = ctx,
                        .type = XKB_EVENT_TYPE_STATE_COMPONENTS,
                        .components = {
                            .changed = XKB_STATE_MODS_LATCHED
                                     | XKB_STATE_MODS_EFFECTIVE,
                            .components = {
                                .latched_mods = 0,
                                .mods = 0,
                                .controls = CONTROL_MOUSE_KEYS,
                                .leds = mouse_keys,
                            }
                        }
                    },
                    frame,
                },
                .events_count = 2
            },
            .repeat = { .events_count = 0 },
            .up = {
                .events = {
                    {
                        .ctx = ctx,
                        .type = XKB_EVENT_TYPE_POINTER_BUTTON,
                        .pointer_button = {
                            .size = sizeof(tests->down.events->pointer_button),
                            .button = 1,
                            .state = XKB_POINTER_BUTTON_RELEASED,
                            .count = 0,
                        }
                    },
                    frame,
                },
                .events_count = 2
            },
        },

        /* Button drag */
        {
            .keycode = KEY_KPEQUAL + EVDEV_OFFSET,
            .repeats = false,
            .directions = XKB_KEY_TAP | XKB_KEY_REPEAT,
            .down = {
                .events = {
                    {
                        .ctx = ctx,
                        .type = XKB_EVENT_TYPE_POINTER_BUTTON,
                        .pointer_button = {
                            .size = sizeof(tests->down.events->pointer_button),
                            .button = 1,
                            .state = XKB_POINTER_BUTTON_PRESSED,
                            .count = 0,
                        }
                    },
                    frame,
                },
                .events_count = 2
            },
            .repeat = { .events_count = 0 },
            .up = { .events_count = 0 },
        },
        {
            .keycode = KEY_KPEQUAL + EVDEV_OFFSET,
            .repeats = false,
            .directions = XKB_KEY_TAP | XKB_KEY_REPEAT,
            .down = { .events_count = 0 },
            .repeat = { .events_count = 0 },
            .up = {
                .events = {
                    {
                        .ctx = ctx,
                        .type = XKB_EVENT_TYPE_POINTER_BUTTON,
                        .pointer_button = {
                            .size = sizeof(tests->down.events->pointer_button),
                            .button = 1,
                            .state = XKB_POINTER_BUTTON_RELEASED,
                            .count = 0,
                        }
                    },
                    frame,
                },
                .events_count = 2
            },
        },

        /* Latch LevelThree */
        {
            .keycode = KEY_RIGHTALT + EVDEV_OFFSET,
            .repeats = false,
            .directions = XKB_KEY_TAP,
            .down = {
                .events = {
                    {
                        .ctx = ctx,
                        .type = XKB_EVENT_TYPE_KEY,
                        .key = {
                            .keycode = KEY_RIGHTALT + EVDEV_OFFSET,
                            .direction = XKB_KEY_DOWN
                        }
                    },
                    {
                        .ctx = ctx,
                        .type = XKB_EVENT_TYPE_STATE_COMPONENTS,
                        .components = {
                            .changed = XKB_STATE_MODS_DEPRESSED
                                     | XKB_STATE_MODS_EFFECTIVE,
                            .components = {
                                .base_mods = level3,
                                .mods = level3,
                                .controls = CONTROL_MOUSE_KEYS,
                                .leds = mouse_keys,
                            }
                        }
                    },
                    frame,
                },
                .events_count = 3
            },
            .repeat = { .events_count = 0 },
            .up = {
                .events = {
                    {
                        .ctx = ctx,
                        .type = XKB_EVENT_TYPE_KEY,
                        .key = {
                            .keycode = KEY_RIGHTALT + EVDEV_OFFSET,
                            .direction = XKB_KEY_UP
                        }
                    },
                    {
                        .ctx = ctx,
                        .type = XKB_EVENT_TYPE_STATE_COMPONENTS,
                        .components = {
                            .changed = XKB_STATE_MODS_DEPRESSED
                                     | XKB_STATE_MODS_LATCHED,
                            .components = {
                                .base_mods = 0,
                                .latched_mods = level3,
                                .mods = level3,
                                .controls = CONTROL_MOUSE_KEYS,
                                .leds = mouse_keys,
                            }
                        }
                    },
                    frame,
                },
                .events_count = 3
            }
        },

        /* Button: set default to 2 */
        {
            .keycode = KEY_KPASTERISK + EVDEV_OFFSET,
            .repeats = true,
            .directions = XKB_KEY_TAP | XKB_KEY_REPEAT,
            .down = { .events_count = 0 },
            .repeat = { .events_count = 0 },
            .up = { .events_count = 0 },
        },
        {
            .keycode = KEY_KPPLUS + EVDEV_OFFSET,
            .repeats = true,
            .directions = XKB_KEY_TAP | XKB_KEY_REPEAT,
            .down = {
                .events = {
                    {
                        .ctx = ctx,
                        .type = XKB_EVENT_TYPE_POINTER_BUTTON,
                        .pointer_button = {
                            .size = sizeof(tests->down.events->pointer_button),
                            .button = 2,
                            .state = XKB_POINTER_BUTTON_CLICK,
                            .count = 2,
                        }
                    },
                    {
                        .ctx = ctx,
                        .type = XKB_EVENT_TYPE_STATE_COMPONENTS,
                        .components = {
                            .changed = XKB_STATE_MODS_LATCHED
                                     | XKB_STATE_MODS_EFFECTIVE,
                            .components = {
                                .latched_mods = 0,
                                .mods = 0,
                                .controls = CONTROL_MOUSE_KEYS,
                                .leds = mouse_keys,
                            }
                        }
                    },
                    frame,
                },
                .events_count = 3
            },
            .repeat = { .events_count = 0 },
            .up = { .events_count = 0 },
        },
        {
            .keycode = KEY_KP0 + EVDEV_OFFSET,
            .repeats = true,
            .directions = XKB_KEY_TAP | XKB_KEY_REPEAT,
            .down = {
                .events = {
                    {
                        .ctx = ctx,
                        .type = XKB_EVENT_TYPE_POINTER_BUTTON,
                        .pointer_button = {
                            .size = sizeof(tests->down.events->pointer_button),
                            .button = 2,
                            .state = XKB_POINTER_BUTTON_PRESSED,
                            .count = 0,
                        }
                    },
                    frame,
                },
                .events_count = 2
            },
            .repeat = { .events_count = 0 },
            .up = { .events_count = 0 },
        },

        /* Button: set default to 3 */
        {
            .keycode = KEY_KPMINUS + EVDEV_OFFSET,
            .repeats = true,
            .directions = XKB_KEY_TAP | XKB_KEY_REPEAT,
            .down = { .events_count = 0 },
            .repeat = { .events_count = 0 },
            .up = { .events_count = 0 },
        },
        {
            .keycode = KEY_KPPLUS + EVDEV_OFFSET,
            .repeats = true,
            .directions = XKB_KEY_TAP | XKB_KEY_REPEAT,
            .down = {
                .events = {
                    {
                        .ctx = ctx,
                        .type = XKB_EVENT_TYPE_POINTER_BUTTON,
                        .pointer_button = {
                            .size = sizeof(tests->down.events->pointer_button),
                            .button = 3,
                            .state = XKB_POINTER_BUTTON_CLICK,
                            .count = 2,
                        }
                    },
                    frame,
                },
                .events_count = 2
            },
            .repeat = { .events_count = 0 },
            .up = { .events_count = 0 },
        },
        {
            .keycode = KEY_KPDOT + EVDEV_OFFSET,
            .repeats = true,
            .directions = XKB_KEY_TAP | XKB_KEY_REPEAT,
            .down = { .events_count = 0 },
            .repeat = { .events_count = 0 },
            .up = { .events_count = 0 }, /* Cannot unlock button 3 */
        },
        {
            .keycode = KEY_KP0 + EVDEV_OFFSET,
            .repeats = true,
            .directions = XKB_KEY_TAP | XKB_KEY_REPEAT,
            .down = {
                .events = {
                    {
                        .ctx = ctx,
                        .type = XKB_EVENT_TYPE_POINTER_BUTTON,
                        .pointer_button = {
                            .size = sizeof(tests->down.events->pointer_button),
                            .button = 3,
                            .state = XKB_POINTER_BUTTON_PRESSED,
                            .count = 0,
                        }
                    },
                    frame,
                },
                .events_count = 2
            },
            .repeat = { .events_count = 0 },
            .up = { .events_count = 0 },
        },

        /* Button: set default to 2 */
        {
            .keycode = KEY_KPASTERISK + EVDEV_OFFSET,
            .repeats = true,
            .directions = XKB_KEY_TAP | XKB_KEY_REPEAT,
            .down = { .events_count = 0 },
            .repeat = { .events_count = 0 },
            .up = { .events_count = 0 },
        },
        {
            .keycode = KEY_KPDOT + EVDEV_OFFSET,
            .repeats = true,
            .directions = XKB_KEY_TAP | XKB_KEY_REPEAT,
            .down = { .events_count = 0 },
            .repeat = { .events_count = 0 },
            .up = {
                .events = {
                    {
                        .ctx = ctx,
                        .type = XKB_EVENT_TYPE_POINTER_BUTTON,
                        .pointer_button = {
                            .size = sizeof(tests->down.events->pointer_button),
                            .button = 2,
                            .state = XKB_POINTER_BUTTON_RELEASED,
                            .count = 0,
                        }
                    },
                    frame,
                },
                .events_count = 2
            },
        },
        {
            .keycode = KEY_KPPLUS + EVDEV_OFFSET,
            .repeats = true,
            .directions = XKB_KEY_TAP | XKB_KEY_REPEAT,
            .down = {
                .events = {
                    {
                        .ctx = ctx,
                        .type = XKB_EVENT_TYPE_POINTER_BUTTON,
                        .pointer_button = {
                            .size = sizeof(tests->down.events->pointer_button),
                            .button = 2,
                            .state = XKB_POINTER_BUTTON_CLICK,
                            .count = 2,
                        }
                    },
                    frame,
                },
                .events_count = 2
            },
            .repeat = { .events_count = 0 },
            .up = { .events_count = 0 },
        },

        /*
         * Check disabling mouse keys control: press keys with pointer actions
         */
        {
            .keycode = KEY_KP7 + EVDEV_OFFSET,
            .repeats = true,
            .directions = XKB_KEY_PRESS,
            .down = {
                .events = {
                    {
                        .ctx = ctx,
                        .type = XKB_EVENT_TYPE_POINTER_MOTION,
                        .pointer_motion = {
                            .size = sizeof(tests->down.events->pointer_motion),
                            .flags = XKB_POINTER_MOTION_REPEATS,
                            .x = -1,
                            .y = -1,
                        }
                    },
                    frame,
                },
                .events_count = 2
            },
            .repeat = { .events_count = 0 },
            .up = { .events_count = 0 }
        },
        {
            .keycode = KEY_KP5 + EVDEV_OFFSET,
            .repeats = true,
            .directions = XKB_KEY_PRESS,
            .down = {
                .events = {
                    {
                        .ctx = ctx,
                        .type = XKB_EVENT_TYPE_POINTER_BUTTON,
                        .pointer_button = {
                            .size = sizeof(tests->down.events->pointer_button),
                            .button = 2,
                            .state = XKB_POINTER_BUTTON_PRESSED,
                            .count = 0,
                        }
                    },
                    frame,
                },
                .events_count = 2
            },
            .repeat = { .events_count = 0 },
            .up = { .events_count = 0 }
        },
        {
            .keycode = KEY_KPEQUAL + EVDEV_OFFSET,
            .repeats = false,
            .directions = XKB_KEY_TAP | XKB_KEY_REPEAT,
            .down = {
                .events = {
                    {
                        .ctx = ctx,
                        .type = XKB_EVENT_TYPE_POINTER_BUTTON,
                        .pointer_button = {
                            .size = sizeof(tests->down.events->pointer_button),
                            .button = 2,
                            .state = XKB_POINTER_BUTTON_PRESSED,
                            .count = 0,
                        }
                    },
                    frame,
                },
                .events_count = 2
            },
            .repeat = { .events_count = 0 },
            .up = { .events_count = 0 },
        },
        {
            .keycode = KEY_KPEQUAL + EVDEV_OFFSET,
            .repeats = false,
            .directions = XKB_KEY_PRESS,
            .down = { .events_count = 0 },
            .repeat = { .events_count = 0 },
            .up = { .events_count = 0 },
        },
        {
            /*
             * This key is only tapped before deactivating mouse keys, in order
             * to check that locked buttons are reset at mouse key reactivation.
             */
            .keycode = KEY_KPLEFTPAREN + EVDEV_OFFSET,
            .repeats = false,
            .directions = XKB_KEY_TAP | XKB_KEY_REPEAT,
            .down = {
                .events = {
                    {
                        .ctx = ctx,
                        .type = XKB_EVENT_TYPE_POINTER_BUTTON,
                        .pointer_button = {
                            .size = sizeof(tests->down.events->pointer_button),
                            .button = 1,
                            .state = XKB_POINTER_BUTTON_PRESSED,
                            .count = 0,
                        }
                    },
                    frame,
                },
                .events_count = 2
            },
            .repeat = { .events_count = 0 },
            .up = { .events_count = 0 },
        },

        /*
         * Check disabling mouse keys control: switch mouse keys off
         */
        {
            .keycode = KEY_KPPLUSMINUS + EVDEV_OFFSET,
            .repeats = false,
            .directions = XKB_KEY_TAP,
            .down = {
                .events = {
                    {
                        .ctx = ctx,
                        .type = XKB_EVENT_TYPE_KEY,
                        .key = {
                            .keycode = KEY_KPPLUSMINUS + EVDEV_OFFSET,
                            .direction = XKB_KEY_DOWN
                        }
                    },
                    frame,
                },
                .events_count = 2
            },
            .up = {
                .events = {
                    {
                        .ctx = ctx,
                        .type = XKB_EVENT_TYPE_KEY,
                        .key = {
                            .keycode = KEY_KPPLUSMINUS + EVDEV_OFFSET,
                            .direction = XKB_KEY_UP
                        }
                    },
                    {
                        .ctx = ctx,
                        .type = XKB_EVENT_TYPE_STATE_COMPONENTS,
                        .components = {
                            .changed = XKB_STATE_CONTROLS_EFFECTIVE
                                     | XKB_STATE_LEDS,
                            .components = {
                                .controls = 0,
                                .leds = 0,
                            },
                        }
                    },
                    frame,
                },
                .events_count = 3
            },
        },

        /*
         * Check disabling mouse keys control: release keys with pointer actions
         */
        {
            .keycode = KEY_KP7 + EVDEV_OFFSET,
            .repeats = true,
            .directions = XKB_KEY_RELEASE,
            .down = { .events_count = 0 },
            .repeat = { .events_count = 0 },
            .up = { .events_count = 0 }
        },
        {
            .keycode = KEY_KP5 + EVDEV_OFFSET,
            .repeats = true,
            .directions = XKB_KEY_RELEASE,
            .down = { .events_count = 0 },
            .repeat = { .events_count = 0 },
            .up = {
                .events = {
                    {
                        .ctx = ctx,
                        .type = XKB_EVENT_TYPE_POINTER_BUTTON,
                        .pointer_button = {
                            .size = sizeof(tests->down.events->pointer_button),
                            .button = 2,
                            .state = XKB_POINTER_BUTTON_RELEASED,
                            .count = 0,
                        }
                    },
                    frame,
                },
                .events_count = 2
            }
        },
        {
            .keycode = KEY_KPEQUAL + EVDEV_OFFSET,
            .repeats = false,
            .directions = XKB_KEY_RELEASE,
            .down = { .events_count = 0 },
            .repeat = { .events_count = 0 },
            .up = {
                .events = {
                    {
                        .ctx = ctx,
                        .type = XKB_EVENT_TYPE_POINTER_BUTTON,
                        .pointer_button = {
                            .size = sizeof(tests->down.events->pointer_button),
                            .button = 2,
                            .state = XKB_POINTER_BUTTON_RELEASED,
                            .count = 0,
                        }
                    },
                    frame,
                },
                .events_count = 2
            },
        },

        /*
         * Check disabling mouse keys control: switch mouse keys on
         */
        {
            .keycode = KEY_KPPLUSMINUS + EVDEV_OFFSET,
            .repeats = false,
            .directions = XKB_KEY_TAP,
            .down = {
                .events = {
                    {
                        .ctx = ctx,
                        .type = XKB_EVENT_TYPE_KEY,
                        .key = {
                            .keycode = KEY_KPPLUSMINUS + EVDEV_OFFSET,
                            .direction = XKB_KEY_DOWN
                        }
                    },
                    {
                        .ctx = ctx,
                        .type = XKB_EVENT_TYPE_STATE_COMPONENTS,
                        .components = {
                            .changed = XKB_STATE_CONTROLS_EFFECTIVE
                                     | XKB_STATE_LEDS,
                            .components = {
                                .controls = CONTROL_MOUSE_KEYS,
                                .leds = mouse_keys,
                            },
                        }
                    },
                    frame,
                },
                .events_count = 3
            },
            .up = {
                .events = {
                    {
                        .ctx = ctx,
                        .type = XKB_EVENT_TYPE_KEY,
                        .key = {
                            .keycode = KEY_KPPLUSMINUS + EVDEV_OFFSET,
                            .direction = XKB_KEY_UP
                        }
                    },
                    frame,
                },
                .events_count = 2
            },
        },

        /*
         * Check disabling mouse keys control: locked controls value
         */
        {
            .keycode = KEY_KPLEFTPAREN + EVDEV_OFFSET,
            .repeats = false,
            .directions = XKB_KEY_TAP | XKB_KEY_REPEAT,
            .down = { .events_count = 0 },
            .repeat = { .events_count = 0 },
            .up = {
                .events = {
                    {
                        .ctx = ctx,
                        .type = XKB_EVENT_TYPE_POINTER_BUTTON,
                        .pointer_button = {
                            .size = sizeof(tests->down.events->pointer_button),
                            .button = 1,
                            .state = XKB_POINTER_BUTTON_RELEASED,
                            .count = 0,
                        }
                    },
                    frame,
                },
                .events_count = 2
            },
        },
    };

    for (size_t t = 0; t < ARRAY_SIZE(tests); t++) {
        fprintf(stderr, "------\n*** %s: #%zu, keycode: %"PRIu32" ***\n",
                __func__, t, tests[t].keycode);
        assert(xkb_keymap_key_repeats(keymap, tests[t].keycode) ==
               tests[t].repeats);
        if (tests[t].directions & XKB_KEY_PRESS) {
            fprintf(stderr, "+++ Press +++\n");
            assert(xkb_machine_process_key(sm, tests[t].keycode,
                                        XKB_KEY_DOWN, events) == XKB_SUCCESS);
            assert(check_events(events, tests[t].down.events,
                                tests[t].down.events_count));
        }
        if (tests[t].directions & XKB_KEY_REPEAT) {
            fprintf(stderr, "+++ Repeat +++\n");
            assert(xkb_machine_process_key(sm, tests[t].keycode,
                                        XKB_KEY_REPEATED, events) == XKB_SUCCESS);
            if (tests[t].repeats) {
                assert(check_events(events, tests[t].repeat.events,
                                    tests[t].repeat.events_count));
            } else {
                assert(check_events(events, NULL, 0));
            }
        }
        if (tests[t].directions & XKB_KEY_RELEASE) {
            fprintf(stderr, "+++ Release +++\n");
            assert(xkb_machine_process_key(sm, tests[t].keycode,
                                        XKB_KEY_UP, events) == XKB_SUCCESS);
            assert(check_events(events, tests[t].up.events,
                                tests[t].up.events_count));
        }
    }

    xkb_events_destroy(events);
    xkb_machine_unref(sm);
    xkb_keymap_unref(keymap);
}


static void
test_server_actions(struct xkb_context *ctx)
{
    struct xkb_keymap * const keymap =
        test_compile_rules(ctx, XKB_KEYMAP_FORMAT_TEXT_V2,
                           "evdev", "pc104", "us", "",
                           "terminate:ctrl_alt_bksp");
    assert(keymap);

    const struct xkb_machine_builder_config config = {
        .size = sizeof(config),
        .builder_flags = XKB_MACHINE_BUILDER_NO_FLAGS,
        .machine_flags = XKB_MACHINE_SERVER_ACTIONS,
    };
    struct xkb_machine_builder * const builder =
        xkb_machine_builder_new(keymap, &config, NULL);
    assert(builder);

    struct xkb_machine * const sm = xkb_machine_new(builder, NULL);
    assert(sm);
    xkb_machine_builder_unref(builder);

    struct xkb_events *events = xkb_events_new(ctx, NULL, NULL);
    assert(events);

    const xkb_mod_mask_t ctrl =
        _xkb_keymap_mod_get_mask(keymap, XKB_MOD_NAME_CTRL);
    const xkb_mod_mask_t alt =
        _xkb_keymap_mod_get_mask(keymap, XKB_VMOD_NAME_ALT);

    const struct xkb_event frame = {
        .ctx = ctx,
        .type = XKB_EVENT_TYPE_FRAME,
    };

    const struct {
        xkb_keycode_t keycode;
        enum key_directions directions;
        bool repeats;
        struct test_events {
            struct xkb_event events[3];
            unsigned int events_count;
        } down;
        struct test_events repeat;
        struct test_events up;
    } tests[] = {
        /*
         * Terminate server
         */

        {
            .keycode = KEY_RIGHTCTRL + EVDEV_OFFSET,
            .repeats = false,
            .directions = XKB_KEY_PRESS,
            .down = {
                .events = {
                    {
                        .ctx = ctx,
                        .type = XKB_EVENT_TYPE_KEY,
                        .key = {
                            .keycode = KEY_RIGHTCTRL + EVDEV_OFFSET,
                            .direction = XKB_KEY_DOWN
                        }
                    },
                    {
                        .ctx = ctx,
                        .type = XKB_EVENT_TYPE_STATE_COMPONENTS,
                        .components = {
                            .changed = XKB_STATE_MODS_DEPRESSED
                                     | XKB_STATE_MODS_EFFECTIVE,
                            .components = {
                                .base_mods = ctrl,
                                .mods = ctrl,
                            }
                        }
                    },
                    frame,
                },
                .events_count = 3
            },
            .repeat = { .events_count = 0 },
            .up = { .events_count = 0 }
        },
        {
            .keycode = KEY_RIGHTALT + EVDEV_OFFSET,
            .repeats = false,
            .directions = XKB_KEY_PRESS,
            .down = {
                .events = {
                    {
                        .ctx = ctx,
                        .type = XKB_EVENT_TYPE_KEY,
                        .key = {
                            .keycode = KEY_RIGHTALT + EVDEV_OFFSET,
                            .direction = XKB_KEY_DOWN
                        }
                    },
                    {
                        .ctx = ctx,
                        .type = XKB_EVENT_TYPE_STATE_COMPONENTS,
                        .components = {
                            .changed = XKB_STATE_MODS_DEPRESSED
                                     | XKB_STATE_MODS_EFFECTIVE,
                            .components = {
                                .base_mods = (ctrl | alt),
                                .mods = (ctrl | alt),
                            }
                        }
                    },
                    frame,
                },
                .events_count = 3
            },
            .repeat = { .events_count = 0 },
            .up = { .events_count = 0 }
        },
        {
            .keycode = KEY_BACKSPACE + EVDEV_OFFSET,
            .repeats = true,
            .directions = XKB_KEY_TAP | XKB_KEY_REPEATED,
            .down = {
                .events = {
                    {
                        .ctx = ctx,
                        .type = XKB_EVENT_TYPE_TERMINATE_DISPLAY_SERVER,
                    },
                    frame,
                },
                .events_count = 2
            },
            .repeat = { .events_count = 0 },
            .up = { .events_count = 0 }
        },
        {
            .keycode = KEY_F1 + EVDEV_OFFSET,
            .repeats = true,
            .directions = XKB_KEY_TAP | XKB_KEY_REPEATED,
            .down = {
                .events = {
                    {
                        .ctx = ctx,
                        .type = XKB_EVENT_TYPE_SWITCH_VIRTUAL_CONSOLE,
                        .virtual_console = {
                            .index_or_offset = 1,
                            .is_offset = false
                        }
                    },
                    frame,
                },
                .events_count = 2
            },
            .repeat = { .events_count = 0 },
            .up = { .events_count = 0 }
        },
    };

    for (size_t t = 0; t < ARRAY_SIZE(tests); t++) {
        fprintf(stderr, "------\n*** %s: #%zu, keycode: %"PRIu32" ***\n",
                __func__, t, tests[t].keycode);
        assert(xkb_keymap_key_repeats(keymap, tests[t].keycode) ==
               tests[t].repeats);
        if (tests[t].directions & XKB_KEY_PRESS) {
            fprintf(stderr, "+++ Press +++\n");
            assert(xkb_machine_process_key(sm, tests[t].keycode,
                                        XKB_KEY_DOWN, events) == XKB_SUCCESS);
            assert(check_events(events, tests[t].down.events,
                                tests[t].down.events_count));
        }
        if (tests[t].directions & XKB_KEY_REPEAT) {
            fprintf(stderr, "+++ Repeat +++\n");
            assert(xkb_machine_process_key(sm, tests[t].keycode,
                                        XKB_KEY_REPEATED, events) == XKB_SUCCESS);
            if (tests[t].repeats) {
                assert(check_events(events, tests[t].repeat.events,
                                    tests[t].repeat.events_count));
            } else {
                assert(check_events(events, NULL, 0));
            }
        }
        if (tests[t].directions & XKB_KEY_RELEASE) {
            fprintf(stderr, "+++ Release +++\n");
            assert(xkb_machine_process_key(sm, tests[t].keycode,
                                        XKB_KEY_UP, events) == XKB_SUCCESS);
            assert(check_events(events, tests[t].up.events,
                                tests[t].up.events_count));
        }
    }

    xkb_events_destroy(events);
    xkb_machine_unref(sm);
    xkb_keymap_unref(keymap);
}

static void
test_shortcuts_tweak(struct xkb_context *context)
{
    struct xkb_keymap * const keymap =
        test_compile_rules(context, XKB_KEYMAP_FORMAT_TEXT_V2,
                           "evdev", "pc104", "us,il,de,ru", ",,neo,",
                           "grp:menu_toggle,grp:win_switch,ctrl:rctrl_latch,ctrl:copy");
    assert(keymap);

    const xkb_mod_mask_t ctrl = _xkb_keymap_mod_get_mask(keymap, XKB_MOD_NAME_CTRL);
    const xkb_mod_mask_t alt = _xkb_keymap_mod_get_mask(keymap, XKB_VMOD_NAME_ALT);
    const xkb_mod_mask_t level3 = _xkb_keymap_mod_get_mask(keymap, XKB_VMOD_NAME_LEVEL3);
    const xkb_mod_mask_t level5 = _xkb_keymap_mod_get_mask(keymap, XKB_VMOD_NAME_LEVEL5);

    struct xkb_machine_builder *builder =
        xkb_machine_builder_new(keymap, NULL, NULL);
    assert(builder);

    struct xkb_machine_builder_shortcut_override_update update = {
        .size = sizeof(update),
    };
    update.source = 1;
    update.target = 2;
    assert(xkb_machine_builder_update_shortcut_override(builder, &update) == XKB_SUCCESS);
    update.source = 3;
    update.target = 0;
    assert(xkb_machine_builder_update_shortcut_override(builder, &update) == XKB_SUCCESS);
    update.source = XKB_LAYOUT_INVALID;
    update.affect_mods = ctrl;
    update.mods = ctrl;
    assert(xkb_machine_builder_update_shortcut_override(builder, &update) == XKB_SUCCESS);

    struct xkb_machine * sm = xkb_machine_new(builder, NULL);
    assert(sm);

    struct xkb_events * const events = xkb_events_new(context, NULL, NULL);
    assert(events);

    const struct xkb_event frame = {
        .ctx = context,
        .type = XKB_EVENT_TYPE_FRAME,
    };

    /*
     * xkb_machine_process_key
     */

    assert(test_key_seq2(
        keymap, sm, events,
        KEY_Q       , BOTH, XKB_KEY_q             , NEXT,
        KEY_Z       , BOTH, XKB_KEY_z             , NEXT,
        KEY_C       , BOTH, XKB_KEY_c             , NEXT,
        KEY_LEFTCTRL, DOWN, XKB_KEY_Control_L     , NEXT,
        KEY_Q       , BOTH, XKB_KEY_q             , NEXT,
        KEY_Z       , BOTH, XKB_KEY_z             , NEXT,
        KEY_C       , BOTH, XKB_KEY_XF86Copy      , NEXT,
        KEY_LEFTCTRL, UP  , XKB_KEY_Control_L     , NEXT,
        KEY_LEFTALT , DOWN, XKB_KEY_Alt_L         , NEXT,
        KEY_Q       , BOTH, XKB_KEY_q             , NEXT,
        KEY_Z       , BOTH, XKB_KEY_z             , NEXT,
        KEY_LEFTALT , UP  , XKB_KEY_Alt_L         , NEXT,

        /* Layout 2: set */

        KEY_LEFTMETA, DOWN, XKB_KEY_ISO_Group_Shift, NEXT,
        KEY_Q       , BOTH, XKB_KEY_slash          , NEXT, /* Layout 2 */
        KEY_Z       , BOTH, XKB_KEY_hebrew_zain    , NEXT,
        KEY_LEFTMETA, UP  , XKB_KEY_ISO_Group_Shift, NEXT,

        KEY_LEFTCTRL, DOWN, XKB_KEY_Control_L      , NEXT,
        KEY_Q       , BOTH, XKB_KEY_q              , NEXT, /* Layout 1 (unchanged) */
        KEY_Z       , BOTH, XKB_KEY_z              , NEXT,
        KEY_LEFTMETA, DOWN, XKB_KEY_ISO_Group_Shift, NEXT, /* Layout 2 */
        KEY_Q       , BOTH, XKB_KEY_x              , NEXT, /* Redirect to layout 3 */
        KEY_Z       , BOTH, XKB_KEY_udiaeresis     , NEXT,
        KEY_LEFTCTRL, UP  , XKB_KEY_Control_L      , NEXT,
        KEY_Q       , BOTH, XKB_KEY_slash          , NEXT, /* Layout 2 */
        KEY_Z       , BOTH, XKB_KEY_hebrew_zain    , NEXT,
        KEY_LEFTALT , DOWN, XKB_KEY_Alt_L          , NEXT,
        KEY_Q       , BOTH, XKB_KEY_slash          , NEXT, /* No redirection with Alt */
        KEY_Z       , BOTH, XKB_KEY_hebrew_zain    , NEXT,
        KEY_LEFTALT , UP  , XKB_KEY_Alt_L          , NEXT,
        KEY_LEFTMETA, UP  , XKB_KEY_ISO_Group_Shift, NEXT, /* Layout 1 */

        /* Layout 2: lock */

        KEY_COMPOSE , BOTH, XKB_KEY_ISO_Next_Group, NEXT,
        KEY_Q       , BOTH, XKB_KEY_slash         , NEXT,
        KEY_Z       , BOTH, XKB_KEY_hebrew_zain   , NEXT,
        KEY_102ND   , BOTH, XKB_KEY_less          , NEXT,
        /* Match mask: redirect to layout 3 */
        KEY_LEFTCTRL, DOWN, XKB_KEY_Control_L     , NEXT,
        KEY_Q       , BOTH, XKB_KEY_x             , NEXT,
        KEY_Q       , DOWN, XKB_KEY_x             , NEXT,
        KEY_Q       , REPEAT, XKB_KEY_x           , NEXT,
        KEY_Q       , UP  , XKB_KEY_x             , NEXT,
        KEY_Z       , BOTH, XKB_KEY_udiaeresis    , NEXT,
        KEY_102ND   , DOWN, XKB_KEY_ISO_Level5_Shift, NEXT,
        KEY_102ND   , UP  , XKB_KEY_ISO_Level5_Lock, NEXT,
        KEY_LEFTCTRL, UP  , XKB_KEY_Control_L     , NEXT,
        KEY_Q       , BOTH, XKB_KEY_slash         , NEXT,
        KEY_Z       , BOTH, XKB_KEY_hebrew_zain   , NEXT,
        /* No match: no redirect */
        KEY_LEFTALT , DOWN, XKB_KEY_Alt_L         , NEXT,
        KEY_Q       , BOTH, XKB_KEY_slash         , NEXT,
        KEY_Z       , BOTH, XKB_KEY_hebrew_zain   , NEXT,
        KEY_102ND   , BOTH, XKB_KEY_less          , NEXT,
        /* Match mask: redirect to layout 3 */
        KEY_LEFTCTRL, DOWN, XKB_KEY_Control_L     , NEXT,
        KEY_Q       , BOTH, XKB_KEY_x             , NEXT,
        KEY_Z       , BOTH, XKB_KEY_udiaeresis    , NEXT,
        KEY_102ND   , DOWN, XKB_KEY_ISO_Level5_Shift, NEXT,
        KEY_102ND   , UP  , XKB_KEY_ISO_Level5_Lock, NEXT,
        KEY_LEFTCTRL, UP  , XKB_KEY_Control_L     , NEXT,
        KEY_Q       , BOTH, XKB_KEY_slash         , NEXT,
        KEY_Z       , BOTH, XKB_KEY_hebrew_zain   , NEXT,
        KEY_102ND   , BOTH, XKB_KEY_less          , NEXT,
        KEY_LEFTALT , UP  , XKB_KEY_Alt_L         , NEXT,
        KEY_COMPOSE , BOTH, XKB_KEY_ISO_Next_Group, NEXT,

        /* Layout 3 */

        KEY_Q       , BOTH, XKB_KEY_x             , NEXT,
        KEY_Z       , BOTH, XKB_KEY_udiaeresis    , NEXT,
        KEY_C       , BOTH, XKB_KEY_adiaeresis    , NEXT,
        KEY_102ND   , DOWN, XKB_KEY_ISO_Level5_Shift, NEXT,
        KEY_102ND   , UP  , XKB_KEY_ISO_Level5_Lock, NEXT,
        KEY_LEFTCTRL, DOWN, XKB_KEY_Control_L     , NEXT,
        KEY_Q       , BOTH, XKB_KEY_x             , NEXT,
        KEY_Z       , BOTH, XKB_KEY_udiaeresis    , NEXT,
        KEY_C       , BOTH, XKB_KEY_adiaeresis    , NEXT,
        KEY_102ND   , DOWN, XKB_KEY_ISO_Level5_Shift, NEXT,
        KEY_102ND   , UP  , XKB_KEY_ISO_Level5_Lock, NEXT,
        KEY_LEFTCTRL, UP  , XKB_KEY_Control_L     , NEXT,
        KEY_LEFTALT , DOWN, XKB_KEY_Alt_L         , NEXT,
        KEY_Q       , BOTH, XKB_KEY_x             , NEXT,
        KEY_Z       , BOTH, XKB_KEY_udiaeresis    , NEXT,
        KEY_102ND   , DOWN, XKB_KEY_ISO_Level5_Shift, NEXT,
        KEY_102ND   , UP  , XKB_KEY_ISO_Level5_Lock, NEXT,
        KEY_LEFTCTRL, DOWN, XKB_KEY_Control_L     , NEXT,
        KEY_Q       , BOTH, XKB_KEY_x             , NEXT,
        KEY_Z       , BOTH, XKB_KEY_udiaeresis    , NEXT,
        KEY_C       , BOTH, XKB_KEY_adiaeresis    , NEXT,
        KEY_102ND   , DOWN, XKB_KEY_ISO_Level5_Shift, NEXT,
        KEY_102ND   , UP  , XKB_KEY_ISO_Level5_Lock, NEXT,
        KEY_LEFTCTRL, UP  , XKB_KEY_Control_L     , NEXT,
        KEY_LEFTALT , UP  , XKB_KEY_Alt_L         , NEXT,
        KEY_COMPOSE , BOTH, XKB_KEY_ISO_Next_Group, NEXT,

        /* Layout 4 */

        KEY_Q       , BOTH, XKB_KEY_Cyrillic_shorti, NEXT,
        KEY_Z       , BOTH, XKB_KEY_Cyrillic_ya    , NEXT,
        KEY_C       , BOTH, XKB_KEY_Cyrillic_es    , NEXT,
        KEY_LEFTCTRL, DOWN, XKB_KEY_Control_L      , NEXT,
        KEY_Q       , BOTH, XKB_KEY_q              , NEXT,
        KEY_Z       , BOTH, XKB_KEY_z              , NEXT,
        KEY_C       , BOTH, XKB_KEY_XF86Copy       , NEXT,
        KEY_LEFTCTRL, UP  , XKB_KEY_Control_L      , NEXT,
        KEY_LEFTALT , DOWN, XKB_KEY_Alt_L          , NEXT,
        KEY_Q       , BOTH, XKB_KEY_Cyrillic_shorti, NEXT,
        KEY_Z       , BOTH, XKB_KEY_Cyrillic_ya    , NEXT,
        KEY_C       , BOTH, XKB_KEY_Cyrillic_es    , NEXT,
        KEY_LEFTCTRL, DOWN, XKB_KEY_Control_L      , NEXT,
        KEY_Q       , BOTH, XKB_KEY_q              , NEXT,
        KEY_Z       , BOTH, XKB_KEY_z              , NEXT,
        KEY_C       , BOTH, XKB_KEY_XF86Copy       , NEXT,
        KEY_LEFTCTRL, UP  , XKB_KEY_Control_L      , NEXT,
        KEY_LEFTALT , UP  , XKB_KEY_Alt_L          , NEXT,
        KEY_COMPOSE , BOTH, XKB_KEY_ISO_Next_Group , NEXT,

        /* Layout 1 */

        KEY_Q       , BOTH, XKB_KEY_q             , NEXT,
        KEY_Z       , BOTH, XKB_KEY_z             , NEXT,

        /* Layout 2 */

        KEY_COMPOSE , BOTH, XKB_KEY_ISO_Next_Group, NEXT,
        KEY_Q       , BOTH, XKB_KEY_slash         , NEXT,
        KEY_Z       , BOTH, XKB_KEY_hebrew_zain   , NEXT,
        KEY_102ND   , BOTH, XKB_KEY_less          , NEXT,
        KEY_RIGHTCTRL,BOTH, XKB_KEY_Control_R     , FINISH
    ));

    const xkb_led_mask_t group2 =
        UINT32_C(1) << xkb_keymap_led_get_index(keymap, "Group 2");

    /*
     * xkb_machine_process_key
     */
    assert(xkb_machine_process_key(sm, KEY_Q + EVDEV_OFFSET,
                                   XKB_KEY_DOWN, events) == 0);
    check_events_(
        events,
        {
            .ctx = context,
            .type = XKB_EVENT_TYPE_STATE_COMPONENTS,
            .components = {
                .changed = XKB_STATE_LAYOUT_DEPRESSED | XKB_STATE_LAYOUT_EFFECTIVE,
                .components = {
                    .latched_mods = ctrl,
                    .locked_mods = 0,
                    .mods = ctrl,
                    .base_group = 1,
                    .latched_group = 0,
                    .locked_group = 1,
                    .group = 2,
                    .leds = group2,
                }
            }
        },
        frame,
        {
            .ctx = context,
            .type = XKB_EVENT_TYPE_KEY,
            .key = {
                .keycode = KEY_Q + EVDEV_OFFSET,
                .direction = XKB_KEY_DOWN
            }
        },
        {
            .ctx = context,
            .type = XKB_EVENT_TYPE_STATE_COMPONENTS,
            .components = {
                .changed = XKB_STATE_LAYOUT_DEPRESSED | XKB_STATE_LAYOUT_EFFECTIVE,
                .components = {
                    .latched_mods = ctrl,
                    .locked_mods = 0,
                    .mods = ctrl,
                    .base_group = 0,
                    .latched_group = 0,
                    .locked_group = 1,
                    .group = 1,
                    .leds = group2,
                }
            }
        },
        {
            .ctx = context,
            .type = XKB_EVENT_TYPE_STATE_COMPONENTS,
            .components = {
                .changed = XKB_STATE_MODS_LATCHED | XKB_STATE_MODS_EFFECTIVE,
                .components = {
                    .latched_mods = 0,
                    .locked_mods = 0,
                    .mods = 0,
                    .base_group = 0,
                    .latched_group = 0,
                    .locked_group = 1,
                    .group = 1,
                    .leds = group2,
                }
            }
        },
        frame,
    );

    assert(xkb_machine_process_key(sm, KEY_Q + EVDEV_OFFSET,
                                   XKB_KEY_REPEATED, events) == 0);
    check_events_(
        events,
        {
            .ctx = context,
            .type = XKB_EVENT_TYPE_KEY,
            .key = {
                .keycode = KEY_Q + EVDEV_OFFSET,
                .direction = XKB_KEY_REPEATED
            }
        },
        frame,
    );

    assert(xkb_machine_process_key(sm, KEY_Q + EVDEV_OFFSET,
                                   XKB_KEY_UP, events) == 0);
    check_events_(
        events,
        {
            .ctx = context,
            .type = XKB_EVENT_TYPE_KEY,
            .key = {
                .keycode = KEY_Q + EVDEV_OFFSET,
                .direction = XKB_KEY_UP
            }
        },
        frame,
    );

    assert(xkb_machine_process_key(sm, KEY_RIGHTCTRL + EVDEV_OFFSET,
                                   XKB_KEY_DOWN, events) == 0);
    check_events_(
        events,
        {
            .ctx = context,
            .type = XKB_EVENT_TYPE_KEY,
            .key = {
                .keycode = KEY_RIGHTCTRL + EVDEV_OFFSET,
                .direction = XKB_KEY_DOWN
            }
        },
        {
            .ctx = context,
            .type = XKB_EVENT_TYPE_STATE_COMPONENTS,
            .components = {
                .changed = XKB_STATE_MODS_DEPRESSED | XKB_STATE_MODS_EFFECTIVE,
                .components = {
                    .base_mods = ctrl,
                    .latched_mods = 0,
                    .locked_mods = 0,
                    .mods = ctrl,
                    .base_group = 0,
                    .latched_group = 0,
                    .locked_group = 1,
                    .group = 1,
                    .leds = group2,
                }
            }
        },
        frame,
    );

    assert(xkb_machine_process_key(sm, KEY_RIGHTCTRL + EVDEV_OFFSET,
                                   XKB_KEY_REPEATED, events) == 0);
    check_events_(
        events,
        { .ctx = context, .type = XKB_EVENT_TYPE_NONE }, /* does not repeat */
    );

    assert(xkb_machine_process_key(sm, KEY_RIGHTCTRL + EVDEV_OFFSET,
                                   XKB_KEY_UP, events) == 0);
    check_events_(
        events,
        {
            .ctx = context,
            .type = XKB_EVENT_TYPE_STATE_COMPONENTS,
            .components = {
                .changed = XKB_STATE_LAYOUT_DEPRESSED | XKB_STATE_LAYOUT_EFFECTIVE,
                .components = {
                    .base_mods = ctrl,
                    .latched_mods = 0,
                    .locked_mods = 0,
                    .mods = ctrl,
                    .base_group = 1,
                    .latched_group = 0,
                    .locked_group = 1,
                    .group = 2,
                    .leds = group2,
                }
            }
        },
        frame,
        {
            .ctx = context,
            .type = XKB_EVENT_TYPE_KEY,
            .key = {
                .keycode = KEY_RIGHTCTRL + EVDEV_OFFSET,
                .direction = XKB_KEY_UP
            }
        },
        {
            .ctx = context,
            .type = XKB_EVENT_TYPE_STATE_COMPONENTS,
            .components = {
                .changed = XKB_STATE_LAYOUT_DEPRESSED | XKB_STATE_LAYOUT_EFFECTIVE,
                .components = {
                    .base_mods = ctrl,
                    .latched_mods = 0,
                    .locked_mods = 0,
                    .mods = ctrl,
                    .base_group = 0,
                    .latched_group = 0,
                    .locked_group = 1,
                    .group = 1,
                    .leds = group2,
                }
            }
        },
        {
            .ctx = context,
            .type = XKB_EVENT_TYPE_STATE_COMPONENTS,
            .components = {
                .changed = XKB_STATE_MODS_DEPRESSED | XKB_STATE_MODS_LATCHED,
                .components = {
                    .base_mods = 0,
                    .latched_mods = ctrl,
                    .locked_mods = 0,
                    .mods = ctrl,
                    .base_group = 0,
                    .latched_group = 0,
                    .locked_group = 1,
                    .group = 1,
                    .leds = group2,
                }
            }
        },
        frame,
    );

    assert(xkb_machine_process_key(sm, KEY_102ND + EVDEV_OFFSET,
                                   XKB_KEY_DOWN, events) == 0);
    check_events_(
        events,
        {
            .ctx = context,
            .type = XKB_EVENT_TYPE_STATE_COMPONENTS,
            .components = {
                .changed = XKB_STATE_LAYOUT_DEPRESSED | XKB_STATE_LAYOUT_EFFECTIVE,
                .components = {
                    .latched_mods = ctrl,
                    .locked_mods = 0,
                    .mods = ctrl,
                    .base_group = 1,
                    .latched_group = 0,
                    .locked_group = 1,
                    .group = 2,
                    .leds = group2,
                }
            }
        },
        frame,
        {
            .ctx = context,
            .type = XKB_EVENT_TYPE_KEY,
            .key = {
                .keycode = KEY_102ND + EVDEV_OFFSET,
                .direction = XKB_KEY_DOWN
            }
        },
        {
            .ctx = context,
            .type = XKB_EVENT_TYPE_STATE_COMPONENTS,
            .components = {
                .changed = XKB_STATE_LAYOUT_DEPRESSED | XKB_STATE_LAYOUT_EFFECTIVE,
                .components = {
                    .base_mods = 0,
                    .latched_mods = ctrl,
                    .locked_mods = 0,
                    .mods = ctrl,
                    .base_group = 0,
                    .latched_group = 0,
                    .locked_group = 1,
                    .group = 1,
                    .leds = group2,
                }
            }
        },
        {
            .ctx = context,
            .type = XKB_EVENT_TYPE_STATE_COMPONENTS,
            .components = {
                .changed = XKB_STATE_MODS_DEPRESSED | XKB_STATE_MODS_EFFECTIVE,
                .components = {
                    .base_mods = level5,
                    .latched_mods = ctrl,
                    .locked_mods = 0,
                    .mods = ctrl | level5,
                    .base_group = 0,
                    .latched_group = 0,
                    .locked_group = 1,
                    .group = 1,
                    .leds = group2,
                }
            }
        },
        frame,
    );

    assert(xkb_machine_process_key(sm, KEY_Q + EVDEV_OFFSET,
                                   XKB_KEY_DOWN, events) == 0);
    check_events_(
        events,
        {
            .ctx = context,
            .type = XKB_EVENT_TYPE_STATE_COMPONENTS,
            .components = {
                .changed = XKB_STATE_LAYOUT_DEPRESSED | XKB_STATE_LAYOUT_EFFECTIVE,
                .components = {
                    .base_mods = level5,
                    .latched_mods = ctrl,
                    .locked_mods = 0,
                    .mods = ctrl | level5,
                    .base_group = 1,
                    .latched_group = 0,
                    .locked_group = 1,
                    .group = 2,
                    .leds = group2,
                }
            }
        },
        frame,
        {
            .ctx = context,
            .type = XKB_EVENT_TYPE_KEY,
            .key = {
                .keycode = KEY_Q + EVDEV_OFFSET,
                .direction = XKB_KEY_DOWN
            }
        },
        {
            .ctx = context,
            .type = XKB_EVENT_TYPE_STATE_COMPONENTS,
            .components = {
                .changed = XKB_STATE_LAYOUT_DEPRESSED | XKB_STATE_LAYOUT_EFFECTIVE,
                .components = {
                    .base_mods = level5,
                    .latched_mods = ctrl,
                    .locked_mods = 0,
                    .mods = ctrl | level5,
                    .base_group = 0,
                    .latched_group = 0,
                    .locked_group = 1,
                    .group = 1,
                    .leds = group2,
                }
            }
        },
        {
            .ctx = context,
            .type = XKB_EVENT_TYPE_STATE_COMPONENTS,
            .components = {
                .changed = XKB_STATE_MODS_LATCHED | XKB_STATE_MODS_EFFECTIVE,
                .components = {
                    .base_mods = level5,
                    .latched_mods = 0,
                    .locked_mods = 0,
                    .mods = level5,
                    .base_group = 0,
                    .latched_group = 0,
                    .locked_group = 1,
                    .group = 1,
                    .leds = group2,
                }
            }
        },
        frame,
    );

    assert(xkb_machine_process_key(sm, KEY_Q + EVDEV_OFFSET,
                                   XKB_KEY_UP, events) == 0);
    check_events_(
        events,
        {
            .ctx = context,
            .type = XKB_EVENT_TYPE_KEY,
            .key = {
                .keycode = KEY_Q + EVDEV_OFFSET,
                .direction = XKB_KEY_UP
            }
        },
        frame,
    );

    assert(xkb_machine_process_key(sm, KEY_102ND + EVDEV_OFFSET,
                                   XKB_KEY_UP, events) == 0);
    check_events_(
        events,
        {
            .ctx = context,
            .type = XKB_EVENT_TYPE_KEY,
            .key = {
                .keycode = KEY_102ND + EVDEV_OFFSET,
                .direction = XKB_KEY_UP
            }
        },
        {
            .ctx = context,
            .type = XKB_EVENT_TYPE_STATE_COMPONENTS,
            .components = {
                .changed = XKB_STATE_MODS_DEPRESSED | XKB_STATE_MODS_EFFECTIVE,
                .components = {
                    .base_mods = 0,
                    .latched_mods = 0,
                    .locked_mods = 0,
                    .mods = 0,
                    .base_group = 0,
                    .latched_group = 0,
                    .locked_group = 1,
                    .group = 1,
                    .leds = group2,
                }
            }
        },
        frame,
    );

    /*
     * xkb_machine_update_latched_locked
     */

    /* Layout 1 locked, Ctrl latched */
    assert(xkb_machine_update_latched_locked(sm, events,
                                             ctrl, ctrl, false, 0,
                                             0, 0, true, 1) == XKB_SUCCESS);
    check_events_(
        events,
        {
            .ctx = context,
            .type = XKB_EVENT_TYPE_STATE_COMPONENTS,
            .components = {
                .changed = XKB_STATE_MODS_LATCHED | XKB_STATE_MODS_EFFECTIVE,
                .components = {
                    .latched_mods = ctrl,
                    .locked_mods = 0,
                    .mods = ctrl,
                    .base_group = 0,
                    .latched_group = 0,
                    .locked_group = 1,
                    .group = 1,
                    .leds = group2,
                }
            }
        },
        frame,
    );

    /* Layout 1 locked, Ctrl locked */
    assert(xkb_machine_update_latched_locked(sm, events,
                                             ctrl, 0, false, 0,
                                             ctrl, ctrl, false, 0) == XKB_SUCCESS);
    check_events_(
        events,
        {
            .ctx = context,
            .type = XKB_EVENT_TYPE_STATE_COMPONENTS,
            .components = {
                .changed = XKB_STATE_MODS_LATCHED | XKB_STATE_MODS_LOCKED,
                .components = {
                    .latched_mods = 0,
                    .locked_mods = ctrl,
                    .mods = ctrl,
                    .base_group = 0,
                    .latched_group = 0,
                    .locked_group = 1,
                    .group = 1,
                    .leds = group2,
                }
            }
        },
        frame,
    );

    assert(xkb_machine_process_key(sm, KEY_Q + EVDEV_OFFSET,
                                   XKB_KEY_DOWN, events) == 0);
    check_events_(
        events,
        {
            .ctx = context,
            .type = XKB_EVENT_TYPE_STATE_COMPONENTS,
            .components = {
                .changed = XKB_STATE_LAYOUT_DEPRESSED | XKB_STATE_LAYOUT_EFFECTIVE,
                .components = {
                    .base_mods = 0,
                    .latched_mods = 0,
                    .locked_mods = ctrl,
                    .mods = ctrl,
                    .base_group = 1,
                    .latched_group = 0,
                    .locked_group = 1,
                    .group = 2,
                    .leds = group2,
                }
            }
        },
        frame,
        {
            .ctx = context,
            .type = XKB_EVENT_TYPE_KEY,
            .key = {
                .keycode = KEY_Q + EVDEV_OFFSET,
                .direction = XKB_KEY_DOWN
            }
        },
        {
            .ctx = context,
            .type = XKB_EVENT_TYPE_STATE_COMPONENTS,
            .components = {
                .changed = XKB_STATE_LAYOUT_DEPRESSED | XKB_STATE_LAYOUT_EFFECTIVE,
                .components = {
                    .base_mods = 0,
                    .latched_mods = 0,
                    .locked_mods = ctrl,
                    .mods = ctrl,
                    .base_group = 0,
                    .latched_group = 0,
                    .locked_group = 1,
                    .group = 1,
                    .leds = group2,
                }
            }
        },
        frame,
    );

    assert(xkb_machine_process_key(sm, KEY_Q + EVDEV_OFFSET,
                                   XKB_KEY_REPEATED, events) == 0);
    check_events_(
        events,
        {
            .ctx = context,
            .type = XKB_EVENT_TYPE_STATE_COMPONENTS,
            .components = {
                .changed = XKB_STATE_LAYOUT_DEPRESSED | XKB_STATE_LAYOUT_EFFECTIVE,
                .components = {
                    .base_mods = 0,
                    .latched_mods = 0,
                    .locked_mods = ctrl,
                    .mods = ctrl,
                    .base_group = 1,
                    .latched_group = 0,
                    .locked_group = 1,
                    .group = 2,
                    .leds = group2,
                }
            }
        },
        frame,
        {
            .ctx = context,
            .type = XKB_EVENT_TYPE_KEY,
            .key = {
                .keycode = KEY_Q + EVDEV_OFFSET,
                .direction = XKB_KEY_REPEATED
            }
        },
        {
            .ctx = context,
            .type = XKB_EVENT_TYPE_STATE_COMPONENTS,
            .components = {
                .changed = XKB_STATE_LAYOUT_DEPRESSED | XKB_STATE_LAYOUT_EFFECTIVE,
                .components = {
                    .base_mods = 0,
                    .latched_mods = 0,
                    .locked_mods = ctrl,
                    .mods = ctrl,
                    .base_group = 0,
                    .latched_group = 0,
                    .locked_group = 1,
                    .group = 1,
                    .leds = group2,
                }
            }
        },
        frame,
    );

    assert(xkb_machine_process_key(sm, KEY_Q + EVDEV_OFFSET,
                                   XKB_KEY_UP, events) == 0);
    check_events_(
        events,
        {
            .ctx = context,
            .type = XKB_EVENT_TYPE_STATE_COMPONENTS,
            .components = {
                .changed = XKB_STATE_LAYOUT_DEPRESSED | XKB_STATE_LAYOUT_EFFECTIVE,
                .components = {
                    .base_mods = 0,
                    .latched_mods = 0,
                    .locked_mods = ctrl,
                    .mods = ctrl,
                    .base_group = 1,
                    .latched_group = 0,
                    .locked_group = 1,
                    .group = 2,
                    .leds = group2,
                }
            }
        },
        frame,
        {
            .ctx = context,
            .type = XKB_EVENT_TYPE_KEY,
            .key = {
                .keycode = KEY_Q + EVDEV_OFFSET,
                .direction = XKB_KEY_UP
            }
        },
        {
            .ctx = context,
            .type = XKB_EVENT_TYPE_STATE_COMPONENTS,
            .components = {
                .changed = XKB_STATE_LAYOUT_DEPRESSED | XKB_STATE_LAYOUT_EFFECTIVE,
                .components = {
                    .base_mods = 0,
                    .latched_mods = 0,
                    .locked_mods = ctrl,
                    .mods = ctrl,
                    .base_group = 0,
                    .latched_group = 0,
                    .locked_group = 1,
                    .group = 1,
                    .leds = group2,
                }
            }
        },
        frame,
    );

    /* Layout 1 latched, layout 2 locked, Ctrl locked */
    assert(xkb_machine_update_latched_locked(sm, events,
                                             0, 0, true, 1,
                                             0, 0, true, 2) == XKB_SUCCESS);
    check_events_(
        events,
        {
            .ctx = context,
            .type = XKB_EVENT_TYPE_STATE_COMPONENTS,
            .components = {
                .changed = XKB_STATE_LAYOUT_LATCHED | XKB_STATE_LAYOUT_LOCKED
                         | XKB_STATE_LAYOUT_EFFECTIVE,
                .components = {
                    .latched_mods = 0,
                    .locked_mods = ctrl,
                    .mods = ctrl,
                    .base_group = 0,
                    .latched_group = 1,
                    .locked_group = 2,
                    .group = 3,
                    .leds = group2,
                }
            }
        },
        frame,
    );

    /* Layout 1 latched, layout 2 locked, Ctrl disabled */
    assert(xkb_machine_update_latched_locked(sm, events,
                                             0, 0, false, 0,
                                             ctrl, 0, false, 0) == XKB_SUCCESS);
    check_events_(
        events,
        {
            .ctx = context,
            .type = XKB_EVENT_TYPE_STATE_COMPONENTS,
            .components = {
                .changed = XKB_STATE_MODS_LOCKED | XKB_STATE_MODS_EFFECTIVE,
                .components = {
                    .latched_mods = 0,
                    .locked_mods = 0,
                    .mods = 0,
                    .base_group = 0,
                    .latched_group = 1,
                    .locked_group = 2,
                    .group = 3,
                    .leds = group2,
                }
            }
        },
        frame,
    );

    /* Layout 1 latched, layout 2 locked, Ctrl latched */
    assert(xkb_machine_update_latched_locked(sm, events,
                                             ctrl, ctrl, false, 0,
                                             0, 0, false, 0) == XKB_SUCCESS);
    check_events_(
        events,
        {
            .ctx = context,
            .type = XKB_EVENT_TYPE_STATE_COMPONENTS,
            .components = {
                .changed = XKB_STATE_MODS_LATCHED | XKB_STATE_MODS_EFFECTIVE,
                .components = {
                    .latched_mods = ctrl,
                    .locked_mods = 0,
                    .mods = ctrl,
                    .base_group = 0,
                    .latched_group = 1,
                    .locked_group = 2,
                    .group = 3,
                    .leds = group2,
                }
            }
        },
        frame,
    );

    /*
     * xkb_machine_update_enabled_controls
     */

    const enum xkb_keyboard_control_flags controls =
        XKB_KEYBOARD_CONTROL_A11Y_STICKY_KEYS;

    /* Disable already disabled sticky keys: no change */
    assert(xkb_machine_update_enabled_controls(sm, events, controls, 0)
           == XKB_SUCCESS);
    check_events_(events, { .type = XKB_EVENT_TYPE_NONE });

    /* Enable disabled sticky keys: no change */
    assert(xkb_machine_update_enabled_controls(sm, events, controls, controls)
           == XKB_SUCCESS);
    check_events_(
        events,
        {
            .ctx = context,
            .type = XKB_EVENT_TYPE_STATE_COMPONENTS,
            .components = {
                .changed = XKB_STATE_CONTROLS_EFFECTIVE,
                .components = {
                    .latched_mods = ctrl,
                    .locked_mods = 0,
                    .mods = ctrl,
                    .base_group = 0,
                    .latched_group = 1,
                    .locked_group = 2,
                    .group = 3,
                    .leds = group2,
                    .controls = CONTROL_STICKY_KEYS,
                }
            }
        },
        frame,
    );

    /* Enable already enabled sticky keys: no change */
    assert(xkb_machine_update_enabled_controls(sm, events, controls, controls)
           == XKB_SUCCESS);
    check_events_(events, { .ctx = context, .type = XKB_EVENT_TYPE_NONE });

    /* Disable sticky keys: clear latches & locks */
    assert(xkb_machine_update_enabled_controls(sm, events, controls, 0)
           == XKB_SUCCESS);
    check_events_(
        events,
        {
            .ctx = context,
            .type = XKB_EVENT_TYPE_STATE_COMPONENTS,
            .components = {
                .changed = XKB_STATE_MODS_LATCHED | XKB_STATE_MODS_EFFECTIVE
                         | XKB_STATE_LAYOUT_LATCHED | XKB_STATE_LAYOUT_LOCKED
                         | XKB_STATE_LAYOUT_EFFECTIVE | XKB_STATE_CONTROLS_EFFECTIVE
                         | XKB_STATE_LEDS,
                .components = {
                    .latched_mods = 0,
                    .locked_mods = 0,
                    .mods = 0,
                    .base_group = 0,
                    .latched_group = 0,
                    .locked_group = 0,
                    .group = 0,
                    .leds = 0,
                    .controls = 0,
                }
            }
        },
        frame,
    );

    assert(xkb_machine_update_enabled_controls(sm, events, controls, 0)
           == XKB_SUCCESS);

    /*
     * Check RedirectKey()
     */

    /* Layout 4 locked, Ctrl locked */
    assert(xkb_machine_update_latched_locked(sm, events,
                                             0, 0, false, 0,
                                             ctrl, ctrl, true, 3) == XKB_SUCCESS);
    check_events_(
        events,
        {
            .ctx = context,
            .type = XKB_EVENT_TYPE_STATE_COMPONENTS,
            .components = {
                .changed = XKB_STATE_MODS_LOCKED | XKB_STATE_MODS_EFFECTIVE
                         | XKB_STATE_LAYOUT_LOCKED | XKB_STATE_LAYOUT_EFFECTIVE
                         | XKB_STATE_LEDS,
                .components = {
                    .latched_mods = 0,
                    .locked_mods = ctrl,
                    .mods = ctrl,
                    .base_group = 0,
                    .latched_group = 0,
                    .locked_group = 3,
                    .group = 3,
                    .leds = group2,
                }
            }
        },
        frame,
    );

    assert(xkb_machine_process_key(sm, KEY_C + EVDEV_OFFSET,
                                   XKB_KEY_DOWN, events) == 0);
    check_events_(
        events,
        {
            .ctx = context,
            .type = XKB_EVENT_TYPE_STATE_COMPONENTS,
            .components = {
                .changed = XKB_STATE_LAYOUT_DEPRESSED | XKB_STATE_LAYOUT_EFFECTIVE
                         | XKB_STATE_LEDS,
                .components = {
                    .latched_mods = 0,
                    .locked_mods = ctrl,
                    .mods = ctrl,
                    .base_group = -3,
                    .latched_group = 0,
                    .locked_group = 3,
                    .group = 0,
                    .leds = 0,
                }
            }
        },
        frame,
        {
            .ctx = context,
            .type = XKB_EVENT_TYPE_STATE_COMPONENTS,
            .components = {
                .changed = XKB_STATE_MODS_LOCKED | XKB_STATE_MODS_EFFECTIVE,
                .components = {
                    .latched_mods = 0,
                    .locked_mods = 0,
                    .mods = 0,
                    .base_group = -3,
                    .latched_group = 0,
                    .locked_group = 3,
                    .group = 0,
                    .leds = 0,
                }
            }
        },
        frame,
        {
            .ctx = context,
            .type = XKB_EVENT_TYPE_KEY,
            .key = {
                .keycode = KEY_COPY + EVDEV_OFFSET,
                .direction = XKB_KEY_DOWN
            }
        },
        {
            .ctx = context,
            .type = XKB_EVENT_TYPE_STATE_COMPONENTS,
            .components = {
                .changed = XKB_STATE_MODS_LOCKED | XKB_STATE_MODS_EFFECTIVE,
                .components = {
                    .latched_mods = 0,
                    .locked_mods = ctrl,
                    .mods = ctrl,
                    .base_group = -3,
                    .latched_group = 0,
                    .locked_group = 3,
                    .group = 0,
                    .leds = 0,
                }
            }
        },
        {
            .ctx = context,
            .type = XKB_EVENT_TYPE_STATE_COMPONENTS,
            .components = {
                .changed = XKB_STATE_LAYOUT_DEPRESSED | XKB_STATE_LAYOUT_EFFECTIVE
                         | XKB_STATE_LEDS,
                .components = {
                    .latched_mods = 0,
                    .locked_mods = ctrl,
                    .mods = ctrl,
                    .base_group = 0,
                    .latched_group = 0,
                    .locked_group = 3,
                    .group = 3,
                    .leds = group2,
                }
            }
        },
        frame,
    );

    xkb_machine_unref(sm);

    /*
     * Use modifiers tweak in addition to the shortcuts tweak
     */

    const struct xkb_machine_builder_mods_remap_update mods_remap_update = {
        .size = sizeof(mods_remap_update),
        .source = ctrl | alt,
        .target = level3
    };
    assert(xkb_machine_builder_update_mods_remap(builder, &mods_remap_update) ==
           XKB_SUCCESS);

    sm = xkb_machine_new(builder, NULL);
    assert(sm);

    assert(xkb_machine_update_latched_locked(sm, events,
                                             0, 0, false, 0,
                                             ctrl, ctrl, true, 3) == XKB_SUCCESS);

    assert(xkb_machine_process_key(sm, KEY_Q + EVDEV_OFFSET,
                                   XKB_KEY_DOWN, events) == 0);
    check_events_(
        events,
        {
            .ctx = context,
            .type = XKB_EVENT_TYPE_STATE_COMPONENTS,
            .components = {
                .changed = XKB_STATE_LAYOUT_DEPRESSED | XKB_STATE_LAYOUT_EFFECTIVE
                         | XKB_STATE_LEDS,
                .components = {
                    .latched_mods = 0,
                    .locked_mods = ctrl,
                    .mods = ctrl,
                    .base_group = -3,
                    .latched_group = 0,
                    .locked_group = 3,
                    .group = 0,
                    .leds = 0,
                }
            }
        },
        frame,
        {
            .ctx = context,
            .type = XKB_EVENT_TYPE_KEY,
            .key = {
                .keycode = KEY_Q + EVDEV_OFFSET,
                .direction = XKB_KEY_DOWN
            }
        },
        {
            .ctx = context,
            .type = XKB_EVENT_TYPE_STATE_COMPONENTS,
            .components = {
                .changed = XKB_STATE_LAYOUT_DEPRESSED | XKB_STATE_LAYOUT_EFFECTIVE
                         | XKB_STATE_LEDS,
                .components = {
                    .latched_mods = 0,
                    .locked_mods = ctrl,
                    .mods = ctrl,
                    .base_group = 0,
                    .latched_group = 0,
                    .locked_group = 3,
                    .group = 3,
                    .leds = group2,
                }
            }
        },
        frame,
    );

    assert(xkb_machine_process_key(sm, KEY_C + EVDEV_OFFSET,
                                   XKB_KEY_DOWN, events) == 0);
    check_events_(
        events,
        {
            .ctx = context,
            .type = XKB_EVENT_TYPE_STATE_COMPONENTS,
            .components = {
                .changed = XKB_STATE_LAYOUT_DEPRESSED | XKB_STATE_LAYOUT_EFFECTIVE
                         | XKB_STATE_LEDS,
                .components = {
                    .latched_mods = 0,
                    .locked_mods = ctrl,
                    .mods = ctrl,
                    .base_group = -3,
                    .latched_group = 0,
                    .locked_group = 3,
                    .group = 0,
                    .leds = 0,
                }
            }
        },
        frame,
        {
            .ctx = context,
            .type = XKB_EVENT_TYPE_STATE_COMPONENTS,
            .components = {
                .changed = XKB_STATE_MODS_LOCKED | XKB_STATE_MODS_EFFECTIVE,
                .components = {
                    .latched_mods = 0,
                    .locked_mods = 0,
                    .mods = 0,
                    .base_group = -3,
                    .latched_group = 0,
                    .locked_group = 3,
                    .group = 0,
                    .leds = 0,
                }
            }
        },
        frame,
        {
            .ctx = context,
            .type = XKB_EVENT_TYPE_KEY,
            .key = {
                .keycode = KEY_COPY + EVDEV_OFFSET,
                .direction = XKB_KEY_DOWN
            }
        },
        {
            .ctx = context,
            .type = XKB_EVENT_TYPE_STATE_COMPONENTS,
            .components = {
                .changed = XKB_STATE_MODS_LOCKED | XKB_STATE_MODS_EFFECTIVE,
                .components = {
                    .latched_mods = 0,
                    .locked_mods = ctrl,
                    .mods = ctrl,
                    .base_group = -3,
                    .latched_group = 0,
                    .locked_group = 3,
                    .group = 0,
                    .leds = 0,
                }
            }
        },
        {
            .ctx = context,
            .type = XKB_EVENT_TYPE_STATE_COMPONENTS,
            .components = {
                .changed = XKB_STATE_LAYOUT_DEPRESSED | XKB_STATE_LAYOUT_EFFECTIVE
                         | XKB_STATE_LEDS,
                .components = {
                    .latched_mods = 0,
                    .locked_mods = ctrl,
                    .mods = ctrl,
                    .base_group = 0,
                    .latched_group = 0,
                    .locked_group = 3,
                    .group = 3,
                    .leds = group2,
                }
            }
        },
        frame,
    );

    assert(xkb_machine_update_latched_locked(sm, events,
                                             0, 0, false, 0,
                                             alt, alt, false, 0) == XKB_SUCCESS);

    check_events_(
        events,
        {
            .ctx = context,
            .type = XKB_EVENT_TYPE_STATE_COMPONENTS,
            .components = {
                .changed = XKB_STATE_MODS_LOCKED | XKB_STATE_MODS_EFFECTIVE,
                .components = {
                    .latched_mods = 0,
                    .locked_mods = ctrl | alt,
                    .mods = ctrl | alt,
                    .base_group = 0,
                    .latched_group = 0,
                    .locked_group = 3,
                    .group = 3,
                    .leds = group2,
                }
            }
        },
        frame,
    );

    assert(xkb_machine_process_key(sm, KEY_Q + EVDEV_OFFSET,
                                   XKB_KEY_DOWN, events) == 0);
    check_events_(
        events,
        {
            .ctx = context,
            .type = XKB_EVENT_TYPE_STATE_COMPONENTS,
            .components = {
                .changed = XKB_STATE_MODS_DEPRESSED | XKB_STATE_MODS_LOCKED
                         | XKB_STATE_MODS_EFFECTIVE,
                .components = {
                    .base_mods = level3,
                    .latched_mods = 0,
                    .locked_mods = 0,
                    .mods = level3,
                    .base_group = 0,
                    .latched_group = 0,
                    .locked_group = 3,
                    .group = 3,
                    .leds = group2,
                }
            }
        },
        frame,
        {
            .ctx = context,
            .type = XKB_EVENT_TYPE_KEY,
            .key = {
                .keycode = KEY_Q + EVDEV_OFFSET,
                .direction = XKB_KEY_DOWN
            }
        },
        {
            .ctx = context,
            .type = XKB_EVENT_TYPE_STATE_COMPONENTS,
            .components = {
                .changed = XKB_STATE_MODS_DEPRESSED | XKB_STATE_MODS_LOCKED
                         | XKB_STATE_MODS_EFFECTIVE,
                .components = {
                    .base_mods = 0,
                    .latched_mods = 0,
                    .locked_mods = ctrl | alt,
                    .mods = ctrl | alt,
                    .base_group = 0,
                    .latched_group = 0,
                    .locked_group = 3,
                    .group = 3,
                    .leds = group2,
                }
            }
        },
        frame,
    );

    assert(xkb_machine_update_latched_locked(sm, events,
                                             0, 0, false, 0,
                                             0, 0, true, 0) == XKB_SUCCESS);

    assert(xkb_machine_process_key(sm, KEY_Q + EVDEV_OFFSET,
                                   XKB_KEY_DOWN, events) == 0);
    check_events_(
        events,
        {
            .ctx = context,
            .type = XKB_EVENT_TYPE_STATE_COMPONENTS,
            .components = {
                .changed = XKB_STATE_MODS_DEPRESSED | XKB_STATE_MODS_LOCKED
                         | XKB_STATE_MODS_EFFECTIVE,
                .components = {
                    .base_mods = level3,
                    .latched_mods = 0,
                    .locked_mods = 0,
                    .mods = level3,
                    .base_group = 0,
                    .latched_group = 0,
                    .locked_group = 0,
                    .group = 0,
                    .leds = 0,
                }
            }
        },
        frame,
        {
            .ctx = context,
            .type = XKB_EVENT_TYPE_KEY,
            .key = {
                .keycode = KEY_Q + EVDEV_OFFSET,
                .direction = XKB_KEY_DOWN
            }
        },
        {
            .ctx = context,
            .type = XKB_EVENT_TYPE_STATE_COMPONENTS,
            .components = {
                .changed = XKB_STATE_MODS_DEPRESSED | XKB_STATE_MODS_LOCKED
                         | XKB_STATE_MODS_EFFECTIVE,
                .components = {
                    .base_mods = 0,
                    .latched_mods = 0,
                    .locked_mods = ctrl | alt,
                    .mods = ctrl | alt,
                    .base_group = 0,
                    .latched_group = 0,
                    .locked_group = 0,
                    .group = 0,
                    .leds = 0,
                }
            }
        },
        frame,
    );

    assert(xkb_machine_process_key(sm, KEY_C + EVDEV_OFFSET,
                                   XKB_KEY_DOWN, events) == 0);
    check_events_(
        events,
        {
            .ctx = context,
            .type = XKB_EVENT_TYPE_STATE_COMPONENTS,
            .components = {
                .changed = XKB_STATE_MODS_LOCKED | XKB_STATE_MODS_EFFECTIVE,
                .components = {
                    .latched_mods = 0,
                    .locked_mods = alt,
                    .mods = alt,
                    .base_group = 0,
                    .latched_group = 0,
                    .locked_group = 0,
                    .group = 0,
                    .leds = 0,
                }
            }
        },
        frame,
        {
            .ctx = context,
            .type = XKB_EVENT_TYPE_KEY,
            .key = {
                .keycode = KEY_COPY + EVDEV_OFFSET,
                .direction = XKB_KEY_DOWN
            }
        },
        {
            .ctx = context,
            .type = XKB_EVENT_TYPE_STATE_COMPONENTS,
            .components = {
                .changed = XKB_STATE_MODS_LOCKED | XKB_STATE_MODS_EFFECTIVE,
                .components = {
                    .latched_mods = 0,
                    .locked_mods = ctrl | alt,
                    .mods = ctrl | alt,
                    .base_group = 0,
                    .latched_group = 0,
                    .locked_group = 0,
                    .group = 0,
                    .leds = 0,
                }
            }
        },
        frame,
    );

    xkb_machine_unref(sm);
    xkb_events_destroy(events);
    xkb_machine_builder_unref(builder);
    xkb_keymap_unref(keymap);
}

static void
test_overlays(struct xkb_context *context)
{
    /*
     * Check controls → overlay mask conversion
     */
    static const struct {
        enum xkb_action_controls controls;
        xkb_overlay_mask_t overlays;
    } controls_tests[] = {
        { 0, 0x0 },
        { CONTROL_BELL, 0x0 },
        { CONTROL_OVERLAY1, 0x1 },
        { CONTROL_OVERLAY1 | CONTROL_OVERLAY2, 0x3 },
        { CONTROL_OVERLAY3, (1u << 2) },
        { CONTROL_OVERLAY8, (1u << 7) },
        { CONTROL_ALL, 0xff },
        { CONTROL_ALL_V1, 0x3 },
        { CONTROL_ALL_BOOLEAN, 0xff },
        { CONTROL_ALL_BOOLEAN_V1, 0x3 },
    };

    for (size_t t = 0; t < ARRAY_SIZE(controls_tests); t++) {
        fprintf(stderr, "------\n*** %s: controls #%zu ***\n", __func__, t);
        const xkb_overlay_mask_t overlays =
            overlays_from_controls(controls_tests[t].controls);
        assert_eq("", controls_tests[t].overlays, overlays, "0x%02x");
        enum xkb_action_controls controls = overlays_to_controls(overlays);
        assert_eq("", (controls & controls_tests[t].controls), controls, "0x%02x");
    }

    /*
     * Check overlapping overlays
     */
    struct xkb_keymap * const keymap = test_compile_file(
        context, XKB_KEYMAP_FORMAT_TEXT_V2,
        GOLDEN_TESTS_OUTPUTS "overlays-v2-2.xkb");
    assert(keymap);

    struct xkb_machine_builder *builder =
        xkb_machine_builder_new(keymap, NULL, NULL);
    assert(builder);
    struct xkb_machine * const sm = xkb_machine_new(builder, NULL);
    assert(sm);
    xkb_machine_builder_unref(builder);
    struct xkb_events * events = xkb_events_new(context, NULL, NULL);
    assert(events);

    /*
     * Updates via key actions
     */
    static const struct {
        uint32_t overlays;
        xkb_keycode_t kc_in;
        xkb_keycode_t kc_out;
        enum key_directions direction;
    } actions_tests[] = {
        /* No overlay */
        { 0x00, KEY_J, KEY_J, XKB_KEY_TAP },
        { 0x00, KEY_J, KEY_J, XKB_KEY_PRESS },
        /* Overlay enabled while key pressed: no effect */
        { 0x01, KEY_1, KEY_1, XKB_KEY_TAP },
        { 0x01, KEY_J, KEY_J, XKB_KEY_RELEASE },
        /* Overlay enabled before and after key press: effectual */
        { 0x01, KEY_J, KEY_KP1, XKB_KEY_TAP },
        /* Overlay enabled before key press and disable before release : effectual */
        { 0x01, KEY_J, KEY_KP1, XKB_KEY_PRESS },
        { 0x00, KEY_1, KEY_1, XKB_KEY_TAP },
        { 0x00, KEY_J, KEY_KP1, XKB_KEY_RELEASE },
        /* Key does not belong to overlay: not effect */
        // TODO
        // { 0x80, KEY_J, KEY_J, XKB_KEY_TAP },
        /* Overlay activation order matters */
        { 0x01, KEY_1, KEY_1, XKB_KEY_TAP },
        { 0x03, KEY_2, KEY_2, XKB_KEY_TAP },
        { 0x03, KEY_J, KEY_LEFT, XKB_KEY_TAP },
        { 0x03, KEY_J, KEY_LEFT, XKB_KEY_PRESS },
        { 0x01, KEY_2, KEY_2, XKB_KEY_TAP },
        { 0x01, KEY_J, KEY_LEFT, XKB_KEY_RELEASE },
        { 0x03, KEY_2, KEY_2, XKB_KEY_TAP },
        { 0x03, KEY_J, KEY_LEFT, XKB_KEY_PRESS },
        { 0x02, KEY_1, KEY_1, XKB_KEY_TAP },
        { 0x02, KEY_J, KEY_LEFT, XKB_KEY_RELEASE },
        { 0x03, KEY_1, KEY_1, XKB_KEY_TAP },
        { 0x03, KEY_J, KEY_KP1, XKB_KEY_TAP },
        { 0x07, KEY_3, KEY_3, XKB_KEY_TAP },
        { 0x07, KEY_J, KEY_F1, XKB_KEY_TAP },
        { 0x0f, KEY_4, KEY_4, XKB_KEY_TAP },
        { 0x0f, KEY_J, KEY_F10, XKB_KEY_TAP },
        { 0x0b, KEY_3, KEY_3, XKB_KEY_TAP },
        { 0x0b, KEY_J, KEY_F10, XKB_KEY_TAP },
        { 0x09, KEY_2, KEY_2, XKB_KEY_TAP },
        { 0x09, KEY_J, KEY_F10, XKB_KEY_TAP },
        { 0x01, KEY_4, KEY_4, XKB_KEY_TAP },
        { 0x01, KEY_J, KEY_KP1, XKB_KEY_TAP },
        /* Multiple physical keys with same keycode */
        { 0x01, KEY_J, KEY_KP1, XKB_KEY_PRESS },
        { 0x01, KEY_J, KEY_KP1, XKB_KEY_PRESS },   /* key still uses overlay 1 */
        { 0x00, KEY_1, KEY_1, XKB_KEY_TAP },
        { 0x00, KEY_J, KEY_KP1, XKB_KEY_RELEASE }, /* key still uses overlay 1 */
        { 0x00, KEY_J, KEY_KP1, XKB_KEY_RELEASE }, /* key still uses overlay 1 */
        { 0x00, KEY_J, KEY_J, XKB_KEY_PRESS },
        { 0x01, KEY_1, KEY_1, XKB_KEY_TAP },
        { 0x01, KEY_J, KEY_J, XKB_KEY_PRESS },     /* No effect: key already down */
        { 0x01, KEY_J, KEY_J, XKB_KEY_RELEASE },   /* No effect: all keys must be epressed */
        { 0x01, KEY_J, KEY_J, XKB_KEY_RELEASE },   /* No effect: all keys must be epressed */
        { 0x01, KEY_J, KEY_KP1, XKB_KEY_PRESS },
        { 0x00, KEY_1, KEY_1, XKB_KEY_TAP },
        { 0x02, KEY_2, KEY_2, XKB_KEY_TAP },
        { 0x02, KEY_J, KEY_KP1, XKB_KEY_PRESS },   /* key still uses overlay 1 */
        { 0x02, KEY_J, KEY_KP1, XKB_KEY_RELEASE }, /* key still uses overlay 1 */
        { 0x02, KEY_J, KEY_KP1, XKB_KEY_RELEASE }, /* key still uses overlay 1 */
        { 0x00, KEY_2, KEY_2, XKB_KEY_TAP },
    };
    const struct xkb_event frame = {
        .ctx = context,
        .type = XKB_EVENT_TYPE_FRAME,
    };
    uint32_t previous = 0x00;
    for (size_t t = 0; t < ARRAY_SIZE(actions_tests); t++) {
        fprintf(stderr, "------\n*** %s: key actions #%zu ***\n", __func__, t);

        const bool changed = (actions_tests[t].overlays != previous);

        struct xkb_event event1 = {
            .ctx = context,
            .type = XKB_EVENT_TYPE_KEY,
            .key = {
                .keycode = actions_tests[t].kc_out + EVDEV_OFFSET,
                .direction = XKB_KEY_DOWN
            }
        };
        const struct xkb_event event2 = {
            .ctx = context,
            .type = XKB_EVENT_TYPE_STATE_COMPONENTS,
            .components = {
                .changed = XKB_STATE_CONTROLS_EFFECTIVE,
                .components = {
                    .controls = overlays_to_controls(actions_tests[t].overlays),
                },
            }
        };

        const uint32_t added = (actions_tests[t].overlays & ~previous);

        if (actions_tests[t].direction & XKB_KEY_PRESS) {
            assert(xkb_machine_process_key(
                sm, actions_tests[t].kc_in + EVDEV_OFFSET, XKB_KEY_DOWN, events
            ) == XKB_SUCCESS);
            if (changed && added) {
                check_events_(events, event1, event2, frame);
            } else {
                check_events_(events, event1, frame);
            }
        }

        assert(!(actions_tests[t].direction & XKB_KEY_REPEAT));

        if (actions_tests[t].direction & XKB_KEY_RELEASE) {
            assert(xkb_machine_process_key(
                sm, actions_tests[t].kc_in + EVDEV_OFFSET, XKB_KEY_UP, events
            ) == XKB_SUCCESS);
            event1.key.direction = XKB_KEY_UP;
            if (changed && !added) {
                check_events_(events, event1, event2, frame);
            } else {
                check_events_(events, event1, frame);
            }
        }

        previous = actions_tests[t].overlays;
    }

    /*
     * Updates via API
     */
    static const struct {
        xkb_overlay_mask_t overlays;
        xkb_keycode_t kc;
        enum xkb_key_direction direction;
    } api_tests[] = {
        /* No overlay */
        { 0x00, KEY_J, XKB_KEY_DOWN },
        { 0x00, KEY_J, XKB_KEY_UP },
        { 0x00, KEY_J, XKB_KEY_DOWN },
        /* Overlay enabled while key pressed: no effect */
        { 0x01, KEY_J, XKB_KEY_UP },
        /* Overlay enabled before and after key press: effectual */
        { 0x01, KEY_KP1, XKB_KEY_DOWN },
        { 0x01, KEY_KP1, XKB_KEY_UP },
        /* Overlay enabled before key press and disable before release : effectual */
        { 0x01, KEY_KP1, XKB_KEY_DOWN },
        { 0x00, KEY_KP1, XKB_KEY_UP },
        /* Key does not belong to overlay: not effect */
        { 0x80, KEY_J, XKB_KEY_DOWN },
        { 0x80, KEY_J, XKB_KEY_UP },
        /* Overlay activation order matters */
        { 0x01, 0, 0 },
        { 0x03, KEY_LEFT, XKB_KEY_DOWN },
        { 0x03, KEY_LEFT, XKB_KEY_UP },
        { 0x03, KEY_LEFT, XKB_KEY_DOWN },
        { 0x01, KEY_LEFT, XKB_KEY_UP },
        { 0x03, KEY_LEFT, XKB_KEY_DOWN },
        { 0x02, KEY_LEFT, XKB_KEY_UP },
        /* If multiple overlays are activated simultaneously, they are stacked
         * in ascending order */
        { 0x03, KEY_KP1, XKB_KEY_DOWN },
        { 0x03, KEY_KP1, XKB_KEY_UP },
        { 0x02, KEY_LEFT, XKB_KEY_DOWN },
        { 0x02, KEY_LEFT, XKB_KEY_UP },
        { 0x8f, KEY_F10, XKB_KEY_DOWN },
        { 0x8f, KEY_F10, XKB_KEY_UP },
        { 0x8e, KEY_F10, XKB_KEY_DOWN },
        { 0x8e, KEY_F10, XKB_KEY_UP },
        { 0x87, KEY_KP1, XKB_KEY_DOWN },
        { 0x87, KEY_KP1, XKB_KEY_UP },
        { 0x06, KEY_F1, XKB_KEY_DOWN },
        { 0x06, KEY_F1, XKB_KEY_UP },
        { 0x0e, 0, 0},
        { 0x0f, KEY_KP1, XKB_KEY_DOWN },
        { 0x0f, KEY_KP1, XKB_KEY_UP },
        /* Multiple physical keys with same keycode */
        { 0x01, KEY_KP1, XKB_KEY_DOWN },
        { 0x00, KEY_KP1, XKB_KEY_DOWN }, /* key still uses overlay 1 */
        { 0x00, KEY_KP1, XKB_KEY_UP },   /* key still uses overlay 1 */
        { 0x00, KEY_KP1, XKB_KEY_UP },   /* key still uses overlay 1 */
        { 0x00, KEY_J, XKB_KEY_DOWN },
        { 0x01, KEY_J, XKB_KEY_DOWN }, /* No effect: key already down */
        { 0x01, KEY_J, XKB_KEY_UP },   /* No effect: all keys must be depressed */
        { 0x01, KEY_J, XKB_KEY_UP },   /* No effect: all keys must be depressed */
        { 0x01, KEY_KP1, XKB_KEY_DOWN },
        { 0x02, KEY_KP1, XKB_KEY_DOWN }, /* key still uses overlay 1 */
        { 0x02, KEY_KP1, XKB_KEY_UP },   /* key still uses overlay 1 */
        { 0x02, KEY_KP1, XKB_KEY_UP },   /* key still uses overlay 1 */
    };
    previous = 0x00;
    for (size_t t = 0; t < ARRAY_SIZE(api_tests); t++) {
        fprintf(stderr, "------\n*** %s: API #%zu ***\n", __func__, t);

        const enum xkb_action_controls controls =
            overlays_to_controls(api_tests[t].overlays);

        const struct xkb_state_components_update components_update = {
            .size = sizeof(components_update),
            .components = XKB_STATE_CONTROLS_EFFECTIVE,
            .affect_controls = UINT32_MAX,
            .controls = (uint32_t)controls,
        };
        const struct xkb_synthetic_update state_update = {
            .size = sizeof(state_update),
            .components = &components_update,
        };
        assert(xkb_machine_process_synthetic(sm, &state_update, events) ==
               XKB_SUCCESS);

        const bool changed = (api_tests[t].overlays != previous);
        struct xkb_event event = {
            .ctx = context,
            .type = changed ? XKB_EVENT_TYPE_STATE_COMPONENTS : XKB_EVENT_TYPE_NONE,
            .components = {
                .changed = changed ? XKB_STATE_CONTROLS_EFFECTIVE : 0,
                .components = { .controls = controls },
            },
        };
        check_events_(events, event, frame);
        if (xkb_event_get_type(&event) == XKB_EVENT_TYPE_STATE_COMPONENTS) {
            assert(changed);
            struct xkb_event_components components = {
                .size = sizeof(components),
            };
            assert(xkb_event_get_components(&event, &components) ==
                   XKB_SUCCESS);
            assert_eq("controls component", components.controls,
                      (uint32_t)controls, "%08"PRIx32);
        } else {
            assert(!changed);
        }

        previous = api_tests[t].overlays;

        if (!api_tests[t].kc)
            continue;

        assert(xkb_machine_process_key(
            sm, KEY_J + EVDEV_OFFSET, api_tests[t].direction, events
        ) == XKB_SUCCESS);
        event = (struct xkb_event) {
            .ctx = context,
            .type = XKB_EVENT_TYPE_KEY,
            .key = {
                .keycode = api_tests[t].kc + EVDEV_OFFSET,
                .direction = api_tests[t].direction,
            },
        };
        check_events_(events, event, frame);
    }

    xkb_events_destroy(events);
    xkb_machine_unref(sm);
    xkb_keymap_unref(keymap);
}

static void
test_overlays_counters(struct xkb_context *ctx)
{
    static const char keymap_str[] =
        "xkb_keymap {\n"
        "  xkb_keycodes { <AE01> = 10; <KP1> = 87; };\n"
        "  xkb_symbols { key <AE01> { overlay1 = <KP1> }; };\n"
        "};";
    struct xkb_keymap * const keymap = xkb_keymap_new_from_buffer(
        ctx, keymap_str, sizeof(keymap_str),
        XKB_KEYMAP_FORMAT_TEXT_V1, XKB_KEYMAP_COMPILE_NO_FLAGS
    );
    assert(keymap);
    struct xkb_machine_builder *builder =
        xkb_machine_builder_new(keymap, NULL, NULL);
    assert(builder);
    xkb_keymap_unref(keymap);
    struct xkb_machine *sm = xkb_machine_new(builder, NULL);
    assert(sm);
    xkb_machine_builder_unref(builder);
    struct xkb_state *state = xkb_machine_get_state(sm);
    assert(state);

    assert(xkb_state_get_refcnt(state) == 1);

    const enum xkb_action_controls overlay1 = overlays_to_controls(0x1);
    const struct xkb_state_components_update components_update = {
        .size = sizeof(components_update),
        .components = XKB_STATE_CONTROLS_EFFECTIVE,
        .affect_controls = UINT32_MAX,
        .controls = (uint32_t)overlay1,
    };
    const struct xkb_synthetic_update state_update = {
        .size = sizeof(state_update),
        .components = &components_update,
    };
    struct xkb_events *events = xkb_events_new(ctx, NULL, NULL);
    assert(events);
    assert(xkb_machine_process_synthetic(sm, &state_update, events) ==
            XKB_SUCCESS);
    assert(xkb_machine_process_key
           (sm, KEY_1 + EVDEV_OFFSET, XKB_KEY_DOWN, events) == XKB_SUCCESS);
    const struct xkb_event *event = xkb_events_next(events);
    assert(event);
    assert(xkb_event_get_type(event) == XKB_EVENT_TYPE_KEY);
    xkb_keycode_t keycode;
    enum xkb_key_direction direction;
    assert(xkb_event_get_keycode(event, &keycode, &direction) == XKB_SUCCESS);
    assert(keycode == KEY_KP1 + EVDEV_OFFSET);
    size_t num_overlay_keys = 0;
    /* Overflow is unreachable in practice; this only exercises the expected behavior */
    assert(xkb_overlaid_key_saturate_all(sm, &num_overlay_keys) ==
           XKB_SUCCESS);
    assert(num_overlay_keys == 1);
    assert(xkb_machine_process_key
           (sm, KEY_1 + EVDEV_OFFSET, XKB_KEY_DOWN, events) == XKB_SUCCESS);
    event = xkb_events_next(events);
    assert(event);
    assert(xkb_event_get_type(event) == XKB_EVENT_TYPE_KEY);
    assert(xkb_event_get_keycode(event, &keycode, &direction) == XKB_SUCCESS);
    assert(keycode == KEY_KP1 + EVDEV_OFFSET);
    /* Following key release is unbalanced after overflow */
    assert(xkb_machine_process_key
           (sm, KEY_1 + EVDEV_OFFSET, XKB_KEY_UP, events) == XKB_SUCCESS);
    event = xkb_events_next(events);
    assert(event);
    assert(xkb_event_get_type(event) == XKB_EVENT_TYPE_KEY);
    assert(xkb_event_get_keycode(event, &keycode, &direction) == XKB_SUCCESS);
    assert(keycode == KEY_1 + EVDEV_OFFSET);

    xkb_events_destroy(events);
    xkb_machine_unref(sm);
}

static void
test_modifiers_tweak(struct xkb_context *context)
{
    struct xkb_keymap * const keymap =
        test_compile_rules(context, XKB_KEYMAP_FORMAT_TEXT_V2,
                           "evdev", "pc104", "us,de", ",T3",
                           "grp:menu_toggle,grp:alt_caps_toggle,"
                           "terminate:ctrl_alt_bksp,ctrl:copy");
    assert(keymap);

    const xkb_mod_mask_t shift = _xkb_keymap_mod_get_mask(keymap, XKB_MOD_NAME_SHIFT);
    const xkb_mod_mask_t ctrl = _xkb_keymap_mod_get_mask(keymap, XKB_MOD_NAME_CTRL);
    const xkb_mod_mask_t alt = _xkb_keymap_mod_get_mask(keymap, XKB_VMOD_NAME_ALT);
    const xkb_mod_mask_t super = _xkb_keymap_mod_get_mask(keymap, XKB_VMOD_NAME_SUPER);
    const xkb_mod_mask_t scroll = _xkb_keymap_mod_get_mask(keymap, XKB_VMOD_NAME_SCROLL);
    const xkb_mod_mask_t level3 = _xkb_keymap_mod_get_mask(keymap, XKB_VMOD_NAME_LEVEL3);
    const xkb_mod_mask_t level5 = _xkb_keymap_mod_get_mask(keymap, XKB_VMOD_NAME_LEVEL5);
    const xkb_mod_mask_t num = _xkb_keymap_mod_get_mask(keymap, XKB_VMOD_NAME_NUM);

    struct xkb_machine_builder *builder =
        xkb_machine_builder_new(keymap, NULL, NULL);
    assert(builder);

    struct xkb_machine_builder_mods_remap_update update = {
        .size = sizeof(update)
    };

    assert(xkb_machine_builder_update_mods_remap(builder, &update) == XKB_SUCCESS);
    update.source = 0;
    update.target = level3;
    assert(xkb_machine_builder_update_mods_remap(builder, &update) ==
           XKB_ERROR_UNSUPPORTED_MODIFIER_MASK);
    update.source = scroll;
    update.target = alt;
    assert(xkb_machine_builder_update_mods_remap(builder, &update) == XKB_SUCCESS);
    update.source = super;
    update.target = level3;
    assert(xkb_machine_builder_update_mods_remap(builder, &update) == XKB_SUCCESS);
    update.source = alt;
    update.target = level5;
    assert(xkb_machine_builder_update_mods_remap(builder, &update) == XKB_SUCCESS);
    update.source = ctrl | alt;
    update.target = level3;
    assert(xkb_machine_builder_update_mods_remap(builder, &update) == XKB_SUCCESS);

    update.source = ctrl;
    update.target = shift;
    assert(xkb_machine_builder_update_mods_remap(builder, &update) == XKB_SUCCESS);
    update.source = ctrl;
    update.target = 0;
    assert(xkb_machine_builder_update_mods_remap(builder, &update) == XKB_SUCCESS);

    struct xkb_machine * const sm = xkb_machine_new(builder, NULL);
    assert(sm);
    xkb_machine_builder_unref(builder);

    struct xkb_events * const events = xkb_events_new(context, NULL, NULL);
    assert(events);

    const struct xkb_event frame = {
        .ctx = context,
        .type = XKB_EVENT_TYPE_FRAME,
    };

    assert(test_key_seq2(
        keymap, sm, events,

        /* Layout: US */
        KEY_Y       , BOTH, XKB_KEY_y             , NEXT,
        KEY_C       , BOTH, XKB_KEY_c             , NEXT,
        KEY_LEFTCTRL, DOWN, XKB_KEY_Control_L     , NEXT,
        KEY_Y       , BOTH, XKB_KEY_y             , NEXT,
        KEY_C       , BOTH, XKB_KEY_XF86Copy      , NEXT,
        KEY_LEFTCTRL, UP  , XKB_KEY_Control_L     , NEXT,
        KEY_LEFTMETA, DOWN, XKB_KEY_Super_L       , NEXT,
        KEY_Y       , BOTH, XKB_KEY_y             , NEXT,
        KEY_C       , BOTH, XKB_KEY_c             , NEXT,
        KEY_LEFTMETA, UP  , XKB_KEY_Super_L       , NEXT,
        KEY_LEFTALT , DOWN, XKB_KEY_Alt_L         , NEXT,
        KEY_Y       , BOTH, XKB_KEY_y             , NEXT,
        KEY_LEFTMETA, DOWN, XKB_KEY_Super_L       , NEXT,
        KEY_Y       , BOTH, XKB_KEY_y             , NEXT,
        KEY_LEFTMETA, UP  , XKB_KEY_Super_L       , NEXT,
        KEY_LEFTCTRL, DOWN, XKB_KEY_Control_L     , NEXT,
        KEY_Y       , BOTH, XKB_KEY_y             , NEXT,
        KEY_C       , BOTH, XKB_KEY_XF86Copy      , NEXT,
        KEY_BACKSPACE,BOTH, XKB_KEY_Terminate_Server, NEXT, /* No remap */
        KEY_LEFTALT , UP  , XKB_KEY_Alt_L         , NEXT,
        KEY_Y       , BOTH, XKB_KEY_y             , NEXT,
        KEY_C       , BOTH, XKB_KEY_XF86Copy      , NEXT,
        KEY_LEFTCTRL, UP  , XKB_KEY_Control_L     , NEXT,

        KEY_COMPOSE , BOTH, XKB_KEY_ISO_Next_Group, NEXT,

        /* Layout: T3 */
        KEY_Y       , BOTH, XKB_KEY_z             , NEXT,
        KEY_LEFTCTRL, DOWN, XKB_KEY_Control_L     , NEXT,
        KEY_Y       , BOTH, XKB_KEY_z             , NEXT,
        KEY_Y       , DOWN, XKB_KEY_z             , NEXT,
        KEY_Y       , REPEAT, XKB_KEY_z           , NEXT,
        KEY_Y       , UP,   XKB_KEY_z             , NEXT,
        KEY_LEFTCTRL, UP  , XKB_KEY_Control_L     , NEXT,
        KEY_LEFTMETA, DOWN, XKB_KEY_Super_L       , NEXT,
        KEY_Y       , BOTH, XKB_KEY_dead_doubleacute, NEXT,
        KEY_Y       , DOWN, XKB_KEY_dead_doubleacute, NEXT,
        KEY_Y       , REPEAT, XKB_KEY_dead_doubleacute, NEXT,
        KEY_Y       , UP,   XKB_KEY_dead_doubleacute, NEXT,
        KEY_LEFTMETA, UP  , XKB_KEY_Super_L       , NEXT,
        KEY_LEFTALT , DOWN, XKB_KEY_Alt_L         , NEXT,
        KEY_Y       , BOTH, U(0x027C)             , NEXT,
        KEY_LEFTMETA, DOWN, XKB_KEY_Super_L       , NEXT,
        KEY_Y       , BOTH, XKB_KEY_dead_invertedbreve, NEXT,
        KEY_LEFTMETA, UP  , XKB_KEY_Super_L       , NEXT,
        KEY_LEFTCTRL, DOWN, XKB_KEY_Control_L     , NEXT,
        KEY_Y       , BOTH, XKB_KEY_dead_doubleacute, NEXT,
        KEY_BACKSPACE,BOTH, XKB_KEY_Terminate_Server, NEXT, /* No remap */
        KEY_LEFTALT , UP  , XKB_KEY_Alt_L         , NEXT,
        KEY_Y       , BOTH, XKB_KEY_z             , NEXT,
        KEY_LEFTCTRL, UP  , XKB_KEY_Control_L     , FINISH
    ));

    const xkb_led_mask_t num_led =
        UINT32_C(1) << xkb_keymap_led_get_index(keymap, XKB_LED_NAME_NUM);
    const xkb_led_mask_t scroll_led =
        UINT32_C(1) << xkb_keymap_led_get_index(keymap, XKB_LED_NAME_SCROLL);
    const xkb_led_mask_t group2_led =
        UINT32_C(1) << xkb_keymap_led_get_index(keymap, "Group 2");

    assert(xkb_machine_process_key(sm, KEY_LEFTALT + EVDEV_OFFSET,
                                   XKB_KEY_DOWN, events) == 0);
    check_events_(
        events,
        {
            .ctx = context,
            .type = XKB_EVENT_TYPE_KEY,
            .key = {
                .keycode = KEY_LEFTALT + EVDEV_OFFSET,
                .direction = XKB_KEY_DOWN
            }
        },
        {
            .ctx = context,
            .type = XKB_EVENT_TYPE_STATE_COMPONENTS,
            .components = {
                .changed = XKB_STATE_MODS_DEPRESSED | XKB_STATE_MODS_EFFECTIVE,
                .components = {
                    .base_mods = alt,
                    .mods = alt,
                    .locked_group = 1,
                    .group = 1,
                    .leds = group2_led,
                }
            }
        },
        frame,
    );

    assert(xkb_machine_process_key(sm, KEY_Y + EVDEV_OFFSET,
                                   XKB_KEY_DOWN, events) == 0);
    check_events_(
        events,
        {
            .ctx = context,
            .type = XKB_EVENT_TYPE_STATE_COMPONENTS,
            .components = {
                .changed = XKB_STATE_MODS_DEPRESSED | XKB_STATE_MODS_EFFECTIVE,
                .components = {
                    .base_mods = level5,
                    .mods = level5,
                    .locked_group = 1,
                    .group = 1,
                    .leds = group2_led,
                }
            }
        },
        frame,
        {
            .ctx = context,
            .type = XKB_EVENT_TYPE_KEY,
            .key = {
                .keycode = KEY_Y + EVDEV_OFFSET,
                .direction = XKB_KEY_DOWN
            }
        },
        {
            .ctx = context,
            .type = XKB_EVENT_TYPE_STATE_COMPONENTS,
            .components = {
                .changed = XKB_STATE_MODS_DEPRESSED | XKB_STATE_MODS_EFFECTIVE,
                .components = {
                    .base_mods = alt,
                    .mods = alt,
                    .locked_group = 1,
                    .group = 1,
                    .leds = group2_led,
                }
            }
        },
        frame,
    );

    assert(xkb_machine_process_key(sm, KEY_Y + EVDEV_OFFSET,
                                   XKB_KEY_REPEATED, events) == 0);
    check_events_(
        events,
        {
            .ctx = context,
            .type = XKB_EVENT_TYPE_STATE_COMPONENTS,
            .components = {
                .changed = XKB_STATE_MODS_DEPRESSED | XKB_STATE_MODS_EFFECTIVE,
                .components = {
                    .base_mods = level5,
                    .mods = level5,
                    .locked_group = 1,
                    .group = 1,
                    .leds = group2_led,
                }
            }
        },
        frame,
        {
            .ctx = context,
            .type = XKB_EVENT_TYPE_KEY,
            .key = {
                .keycode = KEY_Y + EVDEV_OFFSET,
                .direction = XKB_KEY_REPEATED
            }
        },
        {
            .ctx = context,
            .type = XKB_EVENT_TYPE_STATE_COMPONENTS,
            .components = {
                .changed = XKB_STATE_MODS_DEPRESSED | XKB_STATE_MODS_EFFECTIVE,
                .components = {
                    .base_mods = alt,
                    .mods = alt,
                    .locked_group = 1,
                    .group = 1,
                    .leds = group2_led,
                }
            }
        },
        frame,
    );

    assert(xkb_machine_process_key(sm, KEY_Y + EVDEV_OFFSET,
                                   XKB_KEY_UP, events) == 0);
    check_events_(
        events,
        {
            .ctx = context,
            .type = XKB_EVENT_TYPE_STATE_COMPONENTS,
            .components = {
                .changed = XKB_STATE_MODS_DEPRESSED | XKB_STATE_MODS_EFFECTIVE,
                .components = {
                    .base_mods = level5,
                    .mods = level5,
                    .locked_group = 1,
                    .group = 1,
                    .leds = group2_led,
                }
            }
        },
        frame,
        {
            .ctx = context,
            .type = XKB_EVENT_TYPE_KEY,
            .key = {
                .keycode = KEY_Y + EVDEV_OFFSET,
                .direction = XKB_KEY_UP
            }
        },
        {
            .ctx = context,
            .type = XKB_EVENT_TYPE_STATE_COMPONENTS,
            .components = {
                .changed = XKB_STATE_MODS_DEPRESSED | XKB_STATE_MODS_EFFECTIVE,
                .components = {
                    .base_mods = alt,
                    .mods = alt,
                    .locked_group = 1,
                    .group = 1,
                    .leds = group2_led,
                }
            }
        },
        frame,
    );

    assert(xkb_machine_update_latched_locked(sm, events,
                                             0, 0, false, 0,
                                             ctrl | num, ctrl | num,
                                             false, 0) == XKB_SUCCESS);
    check_events_(
        events,
        {
            .ctx = context,
            .type = XKB_EVENT_TYPE_STATE_COMPONENTS,
            .components = {
                .changed = XKB_STATE_MODS_LOCKED | XKB_STATE_MODS_EFFECTIVE
                         | XKB_STATE_LEDS,
                .components = {
                    .base_mods = alt,
                    .locked_mods = ctrl | num,
                    .mods = ctrl | alt | num,
                    .locked_group = 1,
                    .group = 1,
                    .leds = group2_led | num_led,
                }
            }
        },
        frame
    );

    assert(xkb_machine_process_key(sm, KEY_Y + EVDEV_OFFSET,
                                   XKB_KEY_DOWN, events) == 0);
    check_events_(
        events,
        {
            .ctx = context,
            .type = XKB_EVENT_TYPE_STATE_COMPONENTS,
            .components = {
                .changed = XKB_STATE_MODS_DEPRESSED | XKB_STATE_MODS_LOCKED
                         | XKB_STATE_MODS_EFFECTIVE,
                .components = {
                    .base_mods = level3,
                    .locked_mods = num,
                    .mods = level3 | num,
                    .locked_group = 1,
                    .group = 1,
                    .leds = group2_led | num_led,
                }
            }
        },
        frame,
        {
            .ctx = context,
            .type = XKB_EVENT_TYPE_KEY,
            .key = {
                .keycode = KEY_Y + EVDEV_OFFSET,
                .direction = XKB_KEY_DOWN
            }
        },
        {
            .ctx = context,
            .type = XKB_EVENT_TYPE_STATE_COMPONENTS,
            .components = {
                .changed = XKB_STATE_MODS_DEPRESSED | XKB_STATE_MODS_LOCKED
                         | XKB_STATE_MODS_EFFECTIVE,
                .components = {
                    .base_mods = alt,
                    .locked_mods = ctrl | num,
                    .mods = ctrl | alt | num,
                    .locked_group = 1,
                    .group = 1,
                    .leds = group2_led | num_led,
                }
            }
        },
        frame,
    );

    assert(xkb_machine_process_key(sm, KEY_Y + EVDEV_OFFSET,
                                   XKB_KEY_UP, events) == 0);

    check_events_(
        events,
        {
            .ctx = context,
            .type = XKB_EVENT_TYPE_STATE_COMPONENTS,
            .components = {
                .changed = XKB_STATE_MODS_DEPRESSED | XKB_STATE_MODS_LOCKED
                         | XKB_STATE_MODS_EFFECTIVE,
                .components = {
                    .base_mods = level3,
                    .locked_mods = num,
                    .mods = level3 | num,
                    .locked_group = 1,
                    .group = 1,
                    .leds = group2_led | num_led,
                }
            }
        },
        frame,
        {
            .ctx = context,
            .type = XKB_EVENT_TYPE_KEY,
            .key = {
                .keycode = KEY_Y + EVDEV_OFFSET,
                .direction = XKB_KEY_UP
            }
        },
        {
            .ctx = context,
            .type = XKB_EVENT_TYPE_STATE_COMPONENTS,
            .components = {
                .changed = XKB_STATE_MODS_DEPRESSED | XKB_STATE_MODS_LOCKED
                         | XKB_STATE_MODS_EFFECTIVE,
                .components = {
                    .base_mods = alt,
                    .locked_mods = ctrl | num,
                    .mods = ctrl | alt | num,
                    .locked_group = 1,
                    .group = 1,
                    .leds = group2_led | num_led,
                }
            }
        },
        frame,
    );

    /* Key type `CTRL+ALT` partially matches the remapping source: no remap */
    assert(xkb_machine_process_key(sm, KEY_BACKSPACE + EVDEV_OFFSET,
                                   XKB_KEY_DOWN, events) == 0);
    check_events_(
        events,
        {
            .ctx = context,
            .type = XKB_EVENT_TYPE_KEY,
            .key = {
                .keycode = KEY_BACKSPACE + EVDEV_OFFSET,
                .direction = XKB_KEY_DOWN
            }
        },
        frame,
    );

    assert(xkb_machine_process_key(sm, KEY_LEFTALT + EVDEV_OFFSET,
                                   XKB_KEY_UP, events) == 0);
    check_events_(
        events,
        {
            .ctx = context,
            .type = XKB_EVENT_TYPE_STATE_COMPONENTS,
            .components = {
                .changed = XKB_STATE_MODS_DEPRESSED | XKB_STATE_MODS_LOCKED
                         | XKB_STATE_MODS_EFFECTIVE,
                .components = {
                    .base_mods = level3,
                    .locked_mods = num,
                    .mods = level3 | num,
                    .locked_group = 1,
                    .group = 1,
                    .leds = group2_led | num_led,
                }
            }
        },
        frame,
        {
            .ctx = context,
            .type = XKB_EVENT_TYPE_KEY,
            .key = {
                .keycode = KEY_LEFTALT + EVDEV_OFFSET,
                .direction = XKB_KEY_UP
            }
        },
        {
            .ctx = context,
            .type = XKB_EVENT_TYPE_STATE_COMPONENTS,
            .components = {
                .changed = XKB_STATE_MODS_DEPRESSED | XKB_STATE_MODS_LOCKED
                         | XKB_STATE_MODS_EFFECTIVE,
                .components = {
                    .base_mods = alt,
                    .locked_mods = ctrl | num,
                    .mods = ctrl | alt | num,
                    .locked_group = 1,
                    .group = 1,
                    .leds = group2_led | num_led,
                }
            }
        },
        {
            .ctx = context,
            .type = XKB_EVENT_TYPE_STATE_COMPONENTS,
            .components = {
                .changed = XKB_STATE_MODS_DEPRESSED | XKB_STATE_MODS_EFFECTIVE,
                .components = {
                    .base_mods = 0,
                    .locked_mods = ctrl | num,
                    .mods = ctrl | num,
                    .locked_group = 1,
                    .group = 1,
                    .leds = group2_led | num_led,
                }
            }
        },
        frame
    );

    assert(xkb_machine_update_latched_locked(sm, events,
                                             0, 0, false, 0,
                                             ctrl | scroll, scroll,
                                             false, 0) == XKB_SUCCESS);
    check_events_(
        events,
        {
            .ctx = context,
            .type = XKB_EVENT_TYPE_STATE_COMPONENTS,
            .components = {
                .changed = XKB_STATE_MODS_LOCKED | XKB_STATE_MODS_EFFECTIVE
                         | XKB_STATE_LEDS,
                .components = {
                    .base_mods = 0,
                    .locked_mods = num | scroll,
                    .mods = num | scroll,
                    .locked_group = 1,
                    .group = 1,
                    .leds = group2_led | num_led | scroll_led,
                }
            }
        },
        frame,
    );

    /* Ensure <CAPS> action is triggered */
    assert(xkb_machine_process_key(sm, KEY_CAPSLOCK + EVDEV_OFFSET,
                                   XKB_KEY_DOWN, events) == 0);
    check_events_(
        events,
        {
            .ctx = context,
            .type = XKB_EVENT_TYPE_STATE_COMPONENTS,
            .components = {
                .changed = XKB_STATE_MODS_DEPRESSED | XKB_STATE_MODS_LOCKED
                         | XKB_STATE_MODS_EFFECTIVE | XKB_STATE_LEDS,
                .components = {
                    .base_mods = alt,
                    .locked_mods = num,
                    .mods = alt | num,
                    .locked_group = 1,
                    .group = 1,
                    .leds = group2_led | num_led,
                }
            }
        },
        frame,
        {
            .ctx = context,
            .type = XKB_EVENT_TYPE_KEY,
            .key = {
                .keycode = KEY_CAPSLOCK + EVDEV_OFFSET,
                .direction = XKB_KEY_DOWN
            }
        },
        {
            .ctx = context,
            .type = XKB_EVENT_TYPE_STATE_COMPONENTS,
            .components = {
                .changed = XKB_STATE_MODS_DEPRESSED | XKB_STATE_MODS_LOCKED
                         | XKB_STATE_MODS_EFFECTIVE | XKB_STATE_LEDS,
                .components = {
                    .base_mods = 0,
                    .locked_mods = num | scroll,
                    .mods = num | scroll,
                    .locked_group = 1,
                    .group = 1,
                    .leds = group2_led | num_led | scroll_led,
                }
            }
        },
        {
            .ctx = context,
            .type = XKB_EVENT_TYPE_STATE_COMPONENTS,
            .components = {
                .changed = XKB_STATE_LAYOUT_LOCKED | XKB_STATE_LAYOUT_EFFECTIVE
                         | XKB_STATE_LEDS,
                .components = {
                    .base_mods = 0,
                    .locked_mods = num | scroll,
                    .mods = num | scroll,
                    .locked_group = 0,
                    .group = 0,
                    .leds = num_led | scroll_led,
                }
            }
        },
        frame,
    );

    assert(xkb_machine_process_key(sm, KEY_CAPSLOCK + EVDEV_OFFSET,
                                   XKB_KEY_UP, events) == 0);
    check_events_(
        events,
        {
            .ctx = context,
            .type = XKB_EVENT_TYPE_STATE_COMPONENTS,
            .components = {
                .changed = XKB_STATE_MODS_DEPRESSED | XKB_STATE_MODS_LOCKED
                         | XKB_STATE_MODS_EFFECTIVE | XKB_STATE_LEDS,
                .components = {
                    .base_mods = alt,
                    .locked_mods = num,
                    .mods = alt | num,
                    .locked_group = 0,
                    .group = 0,
                    .leds = num_led,
                }
            }
        },
        frame,
        {
            .ctx = context,
            .type = XKB_EVENT_TYPE_KEY,
            .key = {
                .keycode = KEY_CAPSLOCK + EVDEV_OFFSET,
                .direction = XKB_KEY_UP
            }
        },
        {
            .ctx = context,
            .type = XKB_EVENT_TYPE_STATE_COMPONENTS,
            .components = {
                .changed = XKB_STATE_MODS_DEPRESSED | XKB_STATE_MODS_LOCKED
                         | XKB_STATE_MODS_EFFECTIVE | XKB_STATE_LEDS,
                .components = {
                    .base_mods = 0,
                    .locked_mods = num | scroll,
                    .mods = num | scroll,
                    .locked_group = 0,
                    .group = 0,
                    .leds = num_led | scroll_led,
                }
            }
        },
        frame,
    );

    assert(xkb_machine_update_latched_locked(sm, events,
                                             0, 0, false, 0,
                                             ctrl | alt | scroll, ctrl | alt,
                                             false, 0) == XKB_SUCCESS);

    /* Key redirect */
    assert(xkb_machine_process_key(sm, KEY_C + EVDEV_OFFSET, XKB_KEY_DOWN,
                                   events) == 0);
    check_events_(
        events,
        {
            .ctx = context,
            .type = XKB_EVENT_TYPE_STATE_COMPONENTS,
            .components = {
                .changed = XKB_STATE_MODS_DEPRESSED | XKB_STATE_MODS_LOCKED
                         | XKB_STATE_MODS_EFFECTIVE,
                .components = {
                    .base_mods = level5,
                    .locked_mods = ctrl | num,
                    .mods = ctrl | level5 | num,
                    .locked_group = 0,
                    .group = 0,
                    .leds = num_led,
                }
            }
        },
        frame, // FIXME: merge both state events
        {
            .ctx = context,
            .type = XKB_EVENT_TYPE_STATE_COMPONENTS,
            .components = {
                .changed = XKB_STATE_MODS_LOCKED | XKB_STATE_MODS_EFFECTIVE,
                .components = {
                    .base_mods = level5,
                    .locked_mods = num,
                    .mods = level5 | num,
                    .locked_group = 0,
                    .group = 0,
                    .leds = num_led,
                }
            }
        },
        frame,
        {
            .ctx = context,
            .type = XKB_EVENT_TYPE_KEY,
            .key = {
                .keycode = KEY_COPY + EVDEV_OFFSET,
                .direction = XKB_KEY_DOWN
            }
        },
        {
            .ctx = context,
            .type = XKB_EVENT_TYPE_STATE_COMPONENTS,
            .components = {
                .changed = XKB_STATE_MODS_LOCKED | XKB_STATE_MODS_EFFECTIVE,
                .components = {
                    .base_mods = level5,
                    .locked_mods = ctrl | num,
                    .mods = ctrl | level5 | num,
                    .locked_group = 0,
                    .group = 0,
                    .leds = num_led,
                }
            }
        },
        {
            .ctx = context,
            .type = XKB_EVENT_TYPE_STATE_COMPONENTS,
            .components = {
                .changed = XKB_STATE_MODS_DEPRESSED | XKB_STATE_MODS_LOCKED
                         | XKB_STATE_MODS_EFFECTIVE,
                .components = {
                    .base_mods = 0,
                    .locked_mods = ctrl | alt | num,
                    .mods = ctrl | alt | num,
                    .locked_group = 0,
                    .group = 0,
                    .leds = num_led,
                }
            }
        },
        frame,
    );

    assert(xkb_machine_process_key(sm, KEY_C + EVDEV_OFFSET,
                                   XKB_KEY_REPEATED, events) == 0);
    check_events_(
        events,
        {
            .ctx = context,
            .type = XKB_EVENT_TYPE_STATE_COMPONENTS,
            .components = {
                .changed = XKB_STATE_MODS_DEPRESSED | XKB_STATE_MODS_LOCKED
                         | XKB_STATE_MODS_EFFECTIVE,
                .components = {
                    .base_mods = level5,
                    .locked_mods = ctrl | num,
                    .mods = ctrl | level5 | num,
                    .locked_group = 0,
                    .group = 0,
                    .leds = num_led,
                }
            }
        },
        frame, // FIXME: merge both state events
        {
            .ctx = context,
            .type = XKB_EVENT_TYPE_STATE_COMPONENTS,
            .components = {
                .changed = XKB_STATE_MODS_LOCKED | XKB_STATE_MODS_EFFECTIVE,
                .components = {
                    .base_mods = level5,
                    .locked_mods = num,
                    .mods = level5 | num,
                    .locked_group = 0,
                    .group = 0,
                    .leds = num_led,
                }
            }
        },
        frame,
        {
            .ctx = context,
            .type = XKB_EVENT_TYPE_KEY,
            .key = {
                .keycode = KEY_COPY + EVDEV_OFFSET,
                .direction = XKB_KEY_REPEATED
            }
        },
        {
            .ctx = context,
            .type = XKB_EVENT_TYPE_STATE_COMPONENTS,
            .components = {
                .changed = XKB_STATE_MODS_LOCKED | XKB_STATE_MODS_EFFECTIVE,
                .components = {
                    .base_mods = level5,
                    .locked_mods = ctrl | num,
                    .mods = ctrl | level5 | num,
                    .locked_group = 0,
                    .group = 0,
                    .leds = num_led,
                }
            }
        },
        {
            .ctx = context,
            .type = XKB_EVENT_TYPE_STATE_COMPONENTS,
            .components = {
                .changed = XKB_STATE_MODS_DEPRESSED | XKB_STATE_MODS_LOCKED
                         | XKB_STATE_MODS_EFFECTIVE,
                .components = {
                    .base_mods = 0,
                    .locked_mods = ctrl | alt | num,
                    .mods = ctrl | alt | num,
                    .locked_group = 0,
                    .group = 0,
                    .leds = num_led,
                }
            }
        },
        frame,
    );

    assert(xkb_machine_process_key(sm, KEY_C + EVDEV_OFFSET,
                                   XKB_KEY_UP, events) == 0);

    check_events_(
        events,
        {
            .ctx = context,
            .type = XKB_EVENT_TYPE_STATE_COMPONENTS,
            .components = {
                .changed = XKB_STATE_MODS_DEPRESSED | XKB_STATE_MODS_LOCKED
                         | XKB_STATE_MODS_EFFECTIVE,
                .components = {
                    .base_mods = level5,
                    .locked_mods = ctrl | num,
                    .mods = ctrl | level5 | num,
                    .locked_group = 0,
                    .group = 0,
                    .leds = num_led,
                }
            }
        },
        frame, // FIXME: merge both state events
        {
            .ctx = context,
            .type = XKB_EVENT_TYPE_STATE_COMPONENTS,
            .components = {
                .changed = XKB_STATE_MODS_LOCKED | XKB_STATE_MODS_EFFECTIVE,
                .components = {
                    .base_mods = level5,
                    .locked_mods = num,
                    .mods = level5 | num,
                    .locked_group = 0,
                    .group = 0,
                    .leds = num_led,
                }
            }
        },
        frame,
        {
            .ctx = context,
            .type = XKB_EVENT_TYPE_KEY,
            .key = {
                .keycode = KEY_COPY + EVDEV_OFFSET,
                .direction = XKB_KEY_UP
            }
        },
        {
            .ctx = context,
            .type = XKB_EVENT_TYPE_STATE_COMPONENTS,
            .components = {
                .changed = XKB_STATE_MODS_LOCKED | XKB_STATE_MODS_EFFECTIVE,
                .components = {
                    .base_mods = level5,
                    .locked_mods = ctrl | num,
                    .mods = ctrl | level5 | num,
                    .locked_group = 0,
                    .group = 0,
                    .leds = num_led,
                }
            }
        },
        {
            .ctx = context,
            .type = XKB_EVENT_TYPE_STATE_COMPONENTS,
            .components = {
                .changed = XKB_STATE_MODS_DEPRESSED | XKB_STATE_MODS_LOCKED
                         | XKB_STATE_MODS_EFFECTIVE,
                .components = {
                    .base_mods = 0,
                    .locked_mods = ctrl | alt | num,
                    .mods = ctrl | alt | num,
                    .locked_group = 0,
                    .group = 0,
                    .leds = num_led,
                }
            }
        },
        frame,
    );

    xkb_events_destroy(events);
    xkb_machine_unref(sm);
    xkb_keymap_unref(keymap);
}

/* Example from the public header */
static void
test_xkb_machine_builder_mods_remap_update(struct xkb_context *context)
{
    struct xkb_keymap * const keymap_ =
        test_compile_rules(context, XKB_KEYMAP_FORMAT_TEXT_V2,
                           "evdev", "pc104", "us,de", ",T3",
                           "grp:menu_toggle,grp:alt_caps_toggle,"
                           "terminate:ctrl_alt_bksp,ctrl:copy");
    assert(keymap_);

    struct xkb_machine_builder *builder =
        xkb_machine_builder_new(keymap_, NULL, NULL);
    assert(builder);

    /* Use another variable `keymap` for the snippet */
//! [xkb_machine_builder_mods_remap_update_example]
    struct xkb_keymap *keymap = xkb_machine_builder_get_keymap(builder);

    const xkb_mod_mask_t ctrl = xkb_keymap_mod_get_mask(keymap, XKB_MOD_NAME_CTRL);
    const xkb_mod_mask_t alt = xkb_keymap_mod_get_mask(keymap, XKB_VMOD_NAME_ALT);
    const xkb_mod_mask_t level3 = xkb_keymap_mod_get_mask(keymap, XKB_VMOD_NAME_LEVEL3);

    const struct xkb_machine_builder_mods_remap_update update = {
        .size = sizeof(update),
        .source = ctrl | alt,
        .target = level3
    };
    const enum xkb_status status =
        xkb_machine_builder_update_mods_remap(builder, &update);
    if (status != XKB_SUCCESS) {
        // handle error
        assert(!"error");
    }
//! [xkb_machine_builder_mods_remap_update_example]

    xkb_machine_builder_unref(builder);
    xkb_keymap_unref(keymap_);
}

/* Example from the public header */
static void
test_machine_builder_shortcut_layout_update(struct xkb_context *context)
{
    enum {
        SHORTCUT_LAYOUT_UPDATE_EXAMPLE_1 = 0,
        SHORTCUT_LAYOUT_UPDATE_EXAMPLE_2,
        SHORTCUT_LAYOUT_UPDATE_EXAMPLE_3,
        SHORTCUT_LAYOUT_UPDATE_EXAMPLE_COUNT
    };
    struct xkb_keymap *keymap_ = NULL;
    struct xkb_machine_builder *builder = NULL;
    static const struct {
        xkb_keysym_t unmatched;
        xkb_keysym_t ctrl_alt;
        xkb_keysym_t super;
        xkb_keysym_t some;
    } ys[][2] = {
        [SHORTCUT_LAYOUT_UPDATE_EXAMPLE_1] = {
            {
                .unmatched = XKB_KEY_z,
                .ctrl_alt = XKB_KEY_y,
                .super = XKB_KEY_y,
                .some = XKB_KEY_y,
            },
            {
                .unmatched = XKB_KEY_y,
                .ctrl_alt = XKB_KEY_y,
                .super = XKB_KEY_y,
                .some = XKB_KEY_y,
            }
        },
        [SHORTCUT_LAYOUT_UPDATE_EXAMPLE_2] = {
            {
                .unmatched = XKB_KEY_y,
                .ctrl_alt = XKB_KEY_y,
                .super = XKB_KEY_y,
                .some = XKB_KEY_y,
            },
            {
                .unmatched = XKB_KEY_z,
                .ctrl_alt = XKB_KEY_y,
                .super = XKB_KEY_y,
                .some = XKB_KEY_y,
            }
        },
        [SHORTCUT_LAYOUT_UPDATE_EXAMPLE_3] = {
            {
                .unmatched = XKB_KEY_f,
                .ctrl_alt = XKB_KEY_y,
                .super = XKB_KEY_f,
                .some = XKB_KEY_y,
            },
            {
                .unmatched = XKB_KEY_z,
                .ctrl_alt = XKB_KEY_z,
                .super = U(0x92c),
                .some = U(0x92c),
            }
        },
    };

    for (int example = SHORTCUT_LAYOUT_UPDATE_EXAMPLE_1;
         example < SHORTCUT_LAYOUT_UPDATE_EXAMPLE_COUNT;
         example++) {
        if (example == SHORTCUT_LAYOUT_UPDATE_EXAMPLE_1) {
            keymap_ = test_compile_rules(context, XKB_KEYMAP_FORMAT_TEXT_V2,
                                         "evdev", "pc104", "de,us", NULL,
                                         "grp:menu_toggle");
            assert(keymap_);

            builder = xkb_machine_builder_new(keymap_, NULL, NULL);
            assert(builder);

            /* Use another variable `keymap` for the snippet */
//! [shortcut_layout_update_example_1]
            struct xkb_keymap *keymap = xkb_machine_builder_get_keymap(builder);

            const xkb_mod_mask_t ctrl = xkb_keymap_mod_get_mask(keymap, XKB_MOD_NAME_CTRL);
            const xkb_mod_mask_t alt = xkb_keymap_mod_get_mask(keymap, XKB_VMOD_NAME_ALT);
            const xkb_mod_mask_t super = xkb_keymap_mod_get_mask(keymap, XKB_VMOD_NAME_SUPER);
            const xkb_mod_mask_t mods = ctrl | alt | super;

            const struct xkb_machine_builder_shortcut_override_update update = {
                .size = sizeof(update),
                .source = 0,
                .target = 1,
                .affect_mods = mods,
                .mods = mods,
            };
            const enum xkb_status status =
                xkb_machine_builder_update_shortcut_override(builder, &update);
            if (status != XKB_SUCCESS) {
                // handle error
                assert(!"error");
            }
//! [shortcut_layout_update_example_1]
        }

        if (example == SHORTCUT_LAYOUT_UPDATE_EXAMPLE_2) {
            keymap_ = test_compile_rules(context, XKB_KEYMAP_FORMAT_TEXT_V2,
                                         "evdev", "pc104", "us,de", NULL,
                                         "grp:menu_toggle");
            assert(keymap_);

            builder = xkb_machine_builder_new(keymap_, NULL, NULL);
            assert(builder);

            /* Use another variable `keymap` for the snippet */
//! [shortcut_layout_update_example_2]
            struct xkb_keymap *keymap = xkb_machine_builder_get_keymap(builder);

            const xkb_mod_mask_t ctrl = xkb_keymap_mod_get_mask(keymap, XKB_MOD_NAME_CTRL);
            const xkb_mod_mask_t alt = xkb_keymap_mod_get_mask(keymap, XKB_VMOD_NAME_ALT);
            const xkb_mod_mask_t super = xkb_keymap_mod_get_mask(keymap, XKB_VMOD_NAME_SUPER);
            const xkb_mod_mask_t mods = ctrl | alt | super;

            const xkb_layout_index_t num_layouts = xkb_keymap_num_layouts(keymap);
            for (xkb_layout_index_t source = num_layouts; source-- > 1;) {
                const struct xkb_machine_builder_shortcut_override_update update = {
                    .size = sizeof(update),
                    .source = source,
                    .target = 0,
                    .affect_mods = mods,
                    .mods = mods,
                };
                const enum xkb_status status =
                    xkb_machine_builder_update_shortcut_override(builder, &update);
                if (status != XKB_SUCCESS) {
                    // handle error
                    assert(!"error");
                }
            }
//! [shortcut_layout_update_example_2]
        }

        if (example == SHORTCUT_LAYOUT_UPDATE_EXAMPLE_3) {
            keymap_ = test_compile_rules(context, XKB_KEYMAP_FORMAT_TEXT_V2,
                                         "evdev", "pc104", "us,de,us,in", "dvorak,,,",
                                         "grp:menu_toggle");
            assert(keymap_);

            builder = xkb_machine_builder_new(keymap_, NULL, NULL);
            assert(builder);

            /* Use another variable `keymap` for the snippet */
//! [shortcut_layout_update_example_3]
            struct xkb_keymap *keymap = xkb_machine_builder_get_keymap(builder);

            const xkb_mod_mask_t ctrl = xkb_keymap_mod_get_mask(keymap, XKB_MOD_NAME_CTRL);
            const xkb_mod_mask_t alt = xkb_keymap_mod_get_mask(keymap, XKB_VMOD_NAME_ALT);
            const xkb_mod_mask_t super = xkb_keymap_mod_get_mask(keymap, XKB_VMOD_NAME_SUPER);

            struct xkb_machine_builder_shortcut_override_update update = {
                .size = sizeof(update),
                .source = 0,
                .target = 2,
                .affect_mods = ctrl | alt,
                .mods = ctrl | alt,
            };
            enum xkb_status status =
                xkb_machine_builder_update_shortcut_override(builder, &update);
            if (status != XKB_SUCCESS) {
                // handle error
                assert(!"error");
            }
            update = (struct xkb_machine_builder_shortcut_override_update) {
                .size = sizeof(update),
                .source = 1,
                .target = 3,
                .affect_mods = super,
                .mods = super,
            };
            status = xkb_machine_builder_update_shortcut_override(builder, &update);
            if (status != XKB_SUCCESS) {
                // handle error
                assert(!"error");
            }
//! [shortcut_layout_update_example_3]
        }

        struct xkb_machine * sm = xkb_machine_new(builder, NULL);
        assert(sm);

        struct xkb_events * const events = xkb_events_new(context, NULL, NULL);
        assert(events);

        assert(test_key_seq2(
            keymap_, sm, events,
            /* Layout #0 */
            KEY_Y        , BOTH, ys[example][0].unmatched, NEXT,
            KEY_LEFTSHIFT, DOWN, XKB_KEY_Shift_L         , NEXT,
            KEY_Y        , BOTH, xkb_keysym_to_upper(ys[example][0].unmatched), NEXT,
            KEY_LEFTSHIFT, UP  , XKB_KEY_Shift_L         , NEXT,
            KEY_Y        , BOTH, ys[example][0].unmatched, NEXT,
            KEY_LEFTCTRL , DOWN, XKB_KEY_Control_L       , NEXT,
            KEY_Y        , BOTH, ys[example][0].ctrl_alt , NEXT,
            KEY_LEFTCTRL , UP  , XKB_KEY_Control_L       , NEXT,
            KEY_Y        , BOTH, ys[example][0].unmatched, NEXT,
            KEY_LEFTALT  , DOWN, XKB_KEY_Alt_L           , NEXT,
            KEY_Y        , BOTH, ys[example][0].ctrl_alt , NEXT,
            KEY_LEFTALT  , UP  , XKB_KEY_Alt_L           , NEXT,
            KEY_Y        , BOTH, ys[example][0].unmatched, NEXT,
            KEY_LEFTMETA , DOWN, XKB_KEY_Super_L         , NEXT,
            KEY_Y        , BOTH, ys[example][0].super    , NEXT,
            KEY_LEFTMETA , UP  , XKB_KEY_Super_L         , NEXT,
            KEY_Y        , BOTH, ys[example][0].unmatched, NEXT,
            KEY_LEFTCTRL , DOWN, XKB_KEY_Control_L       , NEXT,
            KEY_Y        , BOTH, ys[example][0].ctrl_alt , NEXT,
            KEY_LEFTSHIFT, DOWN, XKB_KEY_Shift_L         , NEXT,
            KEY_Y        , BOTH, xkb_keysym_to_upper(ys[example][0].ctrl_alt), NEXT,
            KEY_LEFTSHIFT, UP  , XKB_KEY_Shift_L         , NEXT,
            KEY_Y        , BOTH, ys[example][0].ctrl_alt , NEXT,
            KEY_LEFTALT  , DOWN, XKB_KEY_Alt_L           , NEXT,
            KEY_Y        , BOTH, ys[example][0].ctrl_alt , NEXT,
            KEY_LEFTALT  , UP  , XKB_KEY_Alt_L           , NEXT,
            KEY_Y        , BOTH, ys[example][0].ctrl_alt , NEXT,
            KEY_LEFTMETA , DOWN, XKB_KEY_Super_L         , NEXT,
            KEY_Y        , BOTH, ys[example][0].some     , NEXT,
            KEY_LEFTMETA , UP  , XKB_KEY_Super_L         , NEXT,
            KEY_Y        , BOTH, ys[example][0].ctrl_alt , NEXT,
            KEY_LEFTCTRL , UP  , XKB_KEY_Control_L       , NEXT,
            KEY_Y        , BOTH, ys[example][0].unmatched, NEXT,

            KEY_COMPOSE , BOTH, XKB_KEY_ISO_Next_Group, NEXT,

            /* Layout #1 */
            KEY_Y        , BOTH, ys[example][1].unmatched, NEXT,
            KEY_LEFTSHIFT, DOWN, XKB_KEY_Shift_L         , NEXT,
            KEY_Y        , BOTH, xkb_keysym_to_upper(ys[example][1].unmatched), NEXT,
            KEY_LEFTSHIFT, UP  , XKB_KEY_Shift_L         , NEXT,
            KEY_Y        , BOTH, ys[example][1].unmatched, NEXT,
            KEY_LEFTCTRL , DOWN, XKB_KEY_Control_L       , NEXT,
            KEY_Y        , BOTH, ys[example][1].ctrl_alt , NEXT,
            KEY_LEFTCTRL , UP  , XKB_KEY_Control_L       , NEXT,
            KEY_Y        , BOTH, ys[example][1].unmatched, NEXT,
            KEY_LEFTALT  , DOWN, XKB_KEY_Alt_L           , NEXT,
            KEY_Y        , BOTH, ys[example][1].ctrl_alt , NEXT,
            KEY_LEFTALT  , UP  , XKB_KEY_Alt_L           , NEXT,
            KEY_Y        , BOTH, ys[example][1].unmatched, NEXT,
            KEY_LEFTMETA , DOWN, XKB_KEY_Super_L         , NEXT,
            KEY_Y        , BOTH, ys[example][1].super    , NEXT,
            KEY_LEFTMETA , UP  , XKB_KEY_Super_L         , NEXT,
            KEY_Y        , BOTH, ys[example][1].unmatched, NEXT,
            KEY_LEFTCTRL , DOWN, XKB_KEY_Control_L       , NEXT,
            KEY_Y        , BOTH, ys[example][1].ctrl_alt , NEXT,
            KEY_LEFTSHIFT, DOWN, XKB_KEY_Shift_L         , NEXT,
            KEY_Y        , BOTH, xkb_keysym_to_upper(ys[example][1].ctrl_alt), NEXT,
            KEY_LEFTSHIFT, UP  , XKB_KEY_Shift_L         , NEXT,
            KEY_Y        , BOTH, ys[example][1].ctrl_alt , NEXT,
            KEY_LEFTALT  , DOWN, XKB_KEY_Alt_L           , NEXT,
            KEY_Y        , BOTH, ys[example][1].ctrl_alt , NEXT,
            KEY_LEFTALT  , UP  , XKB_KEY_Alt_L           , NEXT,
            KEY_Y        , BOTH, ys[example][1].ctrl_alt , NEXT,
            KEY_LEFTMETA , DOWN, XKB_KEY_Super_L         , NEXT,
            KEY_Y        , BOTH, ys[example][1].some     , NEXT,
            KEY_LEFTMETA , UP  , XKB_KEY_Super_L         , NEXT,
            KEY_Y        , BOTH, ys[example][1].ctrl_alt , NEXT,
            KEY_LEFTCTRL , UP  , XKB_KEY_Control_L       , NEXT,
            KEY_Y        , BOTH, ys[example][1].unmatched, FINISH
        ));

        xkb_events_destroy(events);
        xkb_machine_unref(sm);
        xkb_machine_builder_unref(builder);
        xkb_keymap_unref(keymap_);
    }
}

int
main(void)
{
    test_init();

    struct xkb_context *context = test_get_context(CONTEXT_NO_FLAG);
    assert(context);

    /* Make sure these are allowed. */
    xkb_context_unref(NULL);
    xkb_keymap_unref(NULL);
    xkb_state_unref(NULL);
    xkb_machine_unref(NULL);
    xkb_machine_builder_unref(NULL);
    xkb_events_destroy(NULL);

    test_machine_builder(context);
    test_initial_derived_values(context);

    test_machine_max_refcnt(context);
    test_machine_filter_refcnt(context);

    /* Degenerated keymap */
    static const char degenerated_keymap[] = "xkb_keymap {};";
    struct xkb_keymap *keymap = xkb_keymap_new_from_buffer(
        context, degenerated_keymap, sizeof(degenerated_keymap),
        XKB_KEYMAP_FORMAT_TEXT_V1, XKB_KEYMAP_COMPILE_NO_FLAGS
    );
    assert(keymap);
    struct xkb_machine_builder *builder = xkb_machine_builder_new(keymap, NULL, NULL);
    assert(builder);
    struct xkb_machine *sm = xkb_machine_new(builder, NULL);
    assert(sm);
    xkb_machine_unref(sm);
    xkb_machine_builder_unref(builder);
    xkb_keymap_unref(keymap);

    enum xkb_status status;
    static const struct xkb_events_config config = {
        .size = sizeof(config),
        .flags = UINT32_MAX
    };
    assert(!xkb_events_new(context, &config, NULL));
    assert(!xkb_events_new(context, &config, &status) &&
           status == XKB_ERROR_UNSUPPORTED_EVENTS_FLAGS);
    struct xkb_events *events = xkb_events_new(context, NULL, &status);
    assert(events && status == XKB_SUCCESS);
    assert(!xkb_events_next(events));
    xkb_events_destroy(events);

    test_state_update_abi(context);
    test_state_update_basics(context);
    test_group_wrap(context);
    test_auto_fixes(context);
    test_unlock_caps_on_press(context);
    test_sticky_keys(context);
    test_redirect_key(context);
    test_mouse_keys(context);
    test_server_actions(context);
    test_overlays(context);
    test_overlays_counters(context);
    test_modifiers_tweak(context);
    test_shortcuts_tweak(context);
    test_xkb_machine_builder_mods_remap_update(context);
    test_machine_builder_shortcut_layout_update(context);

    xkb_context_unref(context);
    return EXIT_SUCCESS;
}
