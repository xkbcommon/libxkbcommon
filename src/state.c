/*
 * For HPND:
 * Copyright (c) 1993 by Silicon Graphics Computer Systems, Inc.
 *
 * For MIT:
 * Copyright © 2012 Intel Corporation
 * Copyright © 2012 Ran Benita <ran234@gmail.com>
 *
 * SPDX-License-Identifier: HPND AND MIT
 *
 * Author: Daniel Stone <daniel@fooishbar.org>
 */

/*
 * This is a bastardised version of xkbActions.c from the X server which
 * does not support, for the moment:
 *   - AccessX sticky/debounce/etc (will come later)
 *   - pointer keys (may come later)
 *   - key redirects (unlikely)
 *   - messages (very unlikely)
 */

#include "config.h"

#include <assert.h>
#include <limits.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>

#include "context.h"
#include "xkbcommon/xkbcommon.h"
#include "xkbcommon/xkbcommon-status.h"
#include "xkbcommon/xkbcommon-features.h"
#include "abi-check.h"
#include "darray.h"
#include "features/enums.h"
#include "keymap.h"
#include "keysym.h"
#include "messages-codes.h"
#include "state-priv.h"
#include "text.h"
#include "utf8.h"
#include "utils.h"
#include "util-mem.h"
#include "util-numbers.h"

/*
 * @struct xkb_events
 * Keyboard event collection object.
 *
 * Implements a dynamically-allocated array of [keyboard events](@ref xkb_event)
 * that is reset and refilled atomically on each `process_*` call, then consumed
 * sequentially by the caller via `xkb_events_next()`.
 *
 * The `queue` array is reused across calls to avoid repeated allocation:
 * it grows as needed but never shrinks. The `next` index is reset to 0
 * on each `process_*` call.
 *
 * @warning Not thread-safe. Must only be used from a single thread.
 *
 * @todo For multi-threaded use, we need a future `xkb_event` **queue** to
 * provide a thread-safe implementation (e.g. circular buffer).
 */
struct xkb_events {
    struct xkb_context *ctx;
    darray(struct xkb_event) queue;
    /**
     * Read cursor for `xkb_events_next()`.
     *
     * Reset to 0 on each `process_*` call.
     */
    darray_size_t next;
};

struct xkb_server_state;

struct xkb_filter {
    union xkb_action action;
    const struct xkb_key *key;
    bool (*func)(struct xkb_server_state *state,
                 struct xkb_events *events,
                 struct xkb_filter *filter,
                 const struct xkb_key *key,
                 enum xkb_key_direction direction);
    uint32_t priv;
    /**
     * Counter of #key unbalanced presses.
     *
     * A normal input is a balanced stream of key press/release, so this
     * counter is not expected to grow much. Two stream characteristics
     * are considered bogus:
     * 1. A high number of key presses before their corresponding release,
     *    resulting in the counter overflowing.
     * 2. An unbalanced stream may leave e.g. a modifier or a group stuck.
     *
     * Mitigating 1) requires a counter with a big capacity, while 2) cannot be
     * mitigated: the library cannot know when the final release will arrive.
     *
     * Thus overflow is rejected via `xkb_filter_refcount_try_inc`: the excess
     * press is consumed and the filter is released.
     */
    uint32_t refcnt;
};

enum xkb_state_mode_internal {
    /** `xkb_state`: Client-only state (server API raises errors) */
    CLIENT_STATE = 0,
    /** `xkb_state`: Server query companion */
    SERVER_COMPANION,
    /** `xkb_state`: Legacy unsafe client + server state */
    LEGACY_MIXED_STATE,
    /** `xkb_state`: Legacy server-only state (client-only API raises errors) */
    LEGACY_SERVER_STATE,
    /** `xkb_machine`: Server-only state */
    SERVER_STATE,
    _XKB_STATE_TYPE_NUM_ENTRIES,
};

static_assert(CLIENT_STATE == 0 &&
              CLIENT_STATE == SERVER_COMPANION - 1 &&
              SERVER_COMPANION == LEGACY_MIXED_STATE - 1 &&
              LEGACY_MIXED_STATE == LEGACY_SERVER_STATE - 1 &&
              LEGACY_SERVER_STATE == SERVER_STATE - 1 &&
              SERVER_STATE == _XKB_STATE_TYPE_NUM_ENTRIES - 1 &&
              _XKB_STATE_TYPE_NUM_ENTRIES == 5,
              "Order is used to guard client/server -only APIs: do not change");

static const char* const xkb_state_constructors[_XKB_STATE_TYPE_NUM_ENTRIES] = {
    [CLIENT_STATE] = "xkb_state_new_client",
    [SERVER_COMPANION] = "xkb_state_new_from_machine",
    [LEGACY_MIXED_STATE] = "xkb_state_new",
    [LEGACY_SERVER_STATE] = "xkb_state_new_server",
    [SERVER_STATE] = "xkb_machine_get_state",
};

static const char*
xkb_state_mode_to_constructor(enum xkb_state_mode_internal mode) {
    return ((unsigned)mode < _XKB_STATE_TYPE_NUM_ENTRIES)
        ? xkb_state_constructors[mode]
        : "<unknown>";
}

enum { XKB_LAYOUT_INDEX_T_MIN_WIDTH = 6 };
static_assert(XKB_MAX_GROUPS < (1 << XKB_LAYOUT_INDEX_T_MIN_WIDTH),
              "Cannot encode out_of_range_group_policy::redirect_group");

struct out_of_range_group_policy {
    enum xkb_layout_out_of_range_mode mode :
        (sizeof(enum xkb_layout_out_of_range_mode) * CHAR_BIT -
         XKB_LAYOUT_INDEX_T_MIN_WIDTH);
    xkb_layout_index_t redirect_group : XKB_LAYOUT_INDEX_T_MIN_WIDTH;
};

enum {
    XKB_STATE_MODE_INTERNAL_MIN_WIDTH = 4, /* 3 bits + sign */
    XKB_STATE_REFCOUNT_BITS = (UINT_WIDTH - XKB_STATE_MODE_INTERNAL_MIN_WIDTH),
};
static_assert(_XKB_STATE_TYPE_NUM_ENTRIES <
              (1 << XKB_STATE_MODE_INTERNAL_MIN_WIDTH),
              "Cannot encode xkb_state::mode");

/**
 * Common state
 *
 * `mode` indicates whether the object is casted from a `xkb_server_state` or a
 * `xkb_client_state` struct.
 */
struct xkb_state {
    struct xkb_keymap *keymap;
    /*
     * Before updating the state, we keep a copy of just this struct. This
     * allows us to report which components of the state have changed.
     */
    struct state_components components;
    struct out_of_range_group_policy out_of_range_group;

    enum xkb_state_mode_internal mode : XKB_STATE_MODE_INTERNAL_MIN_WIDTH;
    unsigned int refcnt : XKB_STATE_REFCOUNT_BITS;
};

/**
 * Minimal client state
 *
 * Wrapper for strong typing
 */
struct xkb_client_state {
    /** Inherits from `xkb_state` */
    struct xkb_state base;
};

enum state_flags {
    STATE_NO_FLAGS = 0,
    STATE_REQUIRE_KEY_EVENT = (1 << 0),
    STATE_FIX_LAYOUT_SWITCH_ON_MODIFIER_KEY = (1 << 1),
    STATE_UNLOCK_MODS_ON_PRESS = (1 << 2),
};

/**
 * Legacy server state, used for `LEGACY_MIXED_STATE` and `LEGACY_SERVER_STATE`
 * modes.
 *
 * Casted as `xkb_state` in the public API. See `xkb_state::mode`.
 */
struct xkb_server_state {
    /** Inherits from `xkb_state` */
    struct xkb_state base;

    /* Server-specific state data */

    darray(struct xkb_filter) filters;

    /**
     * Mix of constant configuration flags and
     * variable state-processing flags.
     */
    enum state_flags flags;

    enum xkb_a11y_flags a11y_flags;

    /*
     * At each event, we accumulate all the needed modifications to the base
     * modifiers, and apply them at the end. These keep track of this state.
     */
    xkb_mod_mask_t set_mods;
    xkb_mod_mask_t clear_mods;

    /*
     * We mustn't clear a base modifier if there's another depressed key
     * which affects it, e.g. given this sequence
     * < Left Shift down, Right Shift down, Left Shift Up >
     * the modifier should still be set. This keeps the count.
     */
    int16_t mod_key_count[XKB_MAX_MODS];
};

/** Entry to keep track of the state of an overlaid key */
struct xkb_overlaid_key {
    /** The source key being overlaid */
    const struct xkb_key *old;
    /** The target key */
    const struct xkb_key *new;
    /**
     * Counter of #old key unbalanced presses.
     *
     * A normal input is a balanced stream of key press/release, so this
     * counter is expected to stay tiny. Two stream characteristics
     * are considered bogus:
     *
     * 1. A high number of key presses before their corresponding release,
     *    resulting in the counter overflowing.
     * 2. An unbalanced stream may leave a key stuck on an overlay.
     *
     * Handling a bogus stream must not break the invariant “a balanced
     * input produces balanced key events”. Mitigating 1) requires a counter
     * with a big capacity. This also mitigates 2) by keeping the behavior
     * *stable* and *predictable* before overflow: if a key would be stuck
     * without overlays, with overlays it sticks on a *constant* keycode too.
     * However there is no more guarantee once reaching overflow.
     *
     * 64 bits makes overflow unreachable: about 584 years at 1 ns per event.
     */
    uint64_t refcnt;
};

struct xkb_shortcuts_config_entry {
    /** Real modifier mask to trigger shortcuts tweaks */
    xkb_mod_mask_t mods;
    /** Target layout */
    xkb_layout_index_t target;
};

/**
 * `xkb_machine` have a similar role as the `xkb_state` state machine and is
 * indeed currently only a simple wrapper. However, having a separate type:
 *
 * - Dissociates the *observable* state associated to an atomic event from
 *   the *internal* state of the machine that generated it. Indeed, the later
 *   may have been updated since the event generation.
 * - Clearly draw a limit between the client and server APIs.
 * - Add further features without modifying `xkb_state`, which is already
 *   bloated for *clients* applications.
 */
struct xkb_machine {
    /** Inherits from `xkb_server_state` */
    struct xkb_server_state base;

    /* Extra server-specific state data */

    /** Keyboard overlays handling */
    struct {
        /**
         * Current overlaid keys
         *
         * When a key is overlaid, it remained overlaid in this configuration
         * until totally released, i.e. every key press was matched with the
         * corresponding key release.
         */
        darray(struct xkb_overlaid_key) keys;
        /**
         * Activation order of the overlay
         *
         * Overlays indices are stored 1-indexed in nibbles: the lowest
         * nibble corresponds to the latest activated index.
         */
        uint32_t order;
        /** Current enabled overlays mask */
        xkb_overlay_mask_t enabled;
    } overlays;

    /** Configuration */
    struct machine_config {
        /** Modifiers remapping */
        struct machine_modifiers_config {
            /** Real modifier mask */
            xkb_mod_mask_t mask;
            /** Modifiers re-mappings */
            darray_size_t mappings_num;
            struct machine_mods_mapping {
                xkb_mod_mask_t source;
                xkb_mod_mask_t target;
            } * mappings ATTR_COUNTED_BY(mappings_num);
        } modifiers;

        /** Shortcuts tweak */
        struct machine_shortcuts_config {
            /** Substitution entries */
            struct xkb_shortcuts_config_entry *entries;
        } shortcuts;
    } config;

    /** Mouse keys handling */
    struct {
        /** Default pointer button */
        xkb_pointer_button_index_t default_button;
        /** Mask of the locked buttons */
        xkb_pointer_button_mask_t locked_buttons;
    } mouse;

    enum xkb_machine_flags flags;
};

static const struct xkb_key_type_entry *
get_entry_for_mods(const struct xkb_key_type *type, xkb_mod_mask_t mods)
{
    for (darray_size_t i = 0; i < type->num_entries; i++)
        if (entry_is_active(&type->entries[i]) &&
            type->entries[i].mods.mask == mods)
            return &type->entries[i];
    return NULL;
}

static const struct xkb_key_type_entry *
get_entry_for_key_state(struct xkb_state *state, const struct xkb_key *key,
                        xkb_layout_index_t group)
{
    const struct xkb_key_type* const type = key->groups[group].type;
    xkb_mod_mask_t active_mods = state->components.mods & type->mods.mask;
    return get_entry_for_mods(type, active_mods);
}

static inline xkb_level_index_t
state_key_get_level(struct xkb_state *state, const struct xkb_key *key,
                         xkb_layout_index_t layout)
{
    if (layout >= key->num_groups)
        return XKB_LEVEL_INVALID;

    /* If we don't find an explicit match the default is 0. */
    const struct xkb_key_type_entry* const entry =
        get_entry_for_key_state(state, key, layout);

    return (entry) ? entry->level : 0;
}

/**
 * Returns the level to use for the given key and state, or
 * XKB_LEVEL_INVALID.
 */
xkb_level_index_t
xkb_state_key_get_level(struct xkb_state *state, xkb_keycode_t kc,
                        xkb_layout_index_t layout)
{
    const struct xkb_key* const key = XkbKey(state->keymap, kc);

    return (key)
        ? state_key_get_level(state, key, layout)
        : XKB_LEVEL_INVALID;
}

static inline xkb_layout_index_t
state_key_get_layout(struct xkb_state *state, const struct xkb_key *key)
{
    return xkb_keymap_key_effective_layout(key, state->components.group);
}

/**
 * Returns the layout to use for the given key and state, taking
 * wrapping/clamping/etc into account, or XKB_LAYOUT_INVALID.
 */
xkb_layout_index_t
xkb_state_key_get_layout(struct xkb_state *state, xkb_keycode_t kc)
{
    const struct xkb_key* const key = XkbKey(state->keymap, kc);

    if (!key)
        return XKB_LAYOUT_INVALID;

    return state_key_get_layout(state, key);
}

/* Empty action used for empty levels */
static const union xkb_action dummy_action = { .type = ACTION_TYPE_NONE };

static xkb_action_count_t
xkb_key_get_actions(struct xkb_state *state, const struct xkb_key *key,
                    const union xkb_action **actions)
{
    const xkb_layout_index_t layout = state_key_get_layout(state, key);
    const xkb_level_index_t level = state_key_get_level(state, key, layout);
    if (level == XKB_LEVEL_INVALID)
        goto err;

    const xkb_action_count_t count =
        xkb_keymap_key_get_actions_by_level(state->keymap, key,
                                            layout, level, actions);
    if (!count)
        goto err;

    return count;

err:
    /* Use a dummy action if no corresponding level was found or if it is empty.
     * This is required e.g. to handle latches properly. */
    *actions = &dummy_action;
    return 1;
}

static struct xkb_filter *
xkb_filter_new(struct xkb_server_state *state)
{
    struct xkb_filter *filter = NULL, *iter;

    darray_foreach(iter, state->filters) {
        if (iter->func)
            continue;
        /* Use available slot */
        filter = iter;
        break;
    }

    if (!filter) {
        /* No available slot: resize the filters array */
        darray_resize0(state->filters, darray_size(state->filters) + 1);
        filter = &darray_item(state->filters, darray_size(state->filters) -1);
    }

    filter->refcnt = 1;
    return filter;
}

/***====================================================================***/

enum xkb_filter_result {
    /*
     * The event is consumed by the filters.
     *
     * An event is always processed by all filters, but any filter can
     * prevent it from being processed further by consuming it.
     */
    XKB_FILTER_CONSUME,
    /*
     * The event may continue to be processed as far as this filter is
     * concerned.
     */
    XKB_FILTER_CONTINUE,
};

/* Modify a group component, depending on the ACTION_ABSOLUTE_SWITCH flag */
#define apply_group_delta(filter_, state_, component_)                   \
    if ((filter_)->action.group.flags & ACTION_ABSOLUTE_SWITCH)          \
        (state_)->components.component_ = (filter_)->action.group.group; \
    else                                                                 \
        (state_)->components.component_ += (filter_)->action.group.group

static void
xkb_filter_group_set_new(struct xkb_server_state *state,
                         struct xkb_events *events,
                         struct xkb_filter *filter)
{
    static_assert(sizeof(state->base.components.base_group) ==
                  sizeof(filter->priv),
                  "Max groups don't fit");
    filter->priv = (uint32_t)filter->action.group.group;
    if (filter->action.group.flags & ACTION_ABSOLUTE_SWITCH)
        filter->priv -= (uint32_t)state->base.components.base_group;
    apply_group_delta(filter, &state->base, base_group);
}

static void NOINLINE COLD
xkb_filter_refcount_saturated_report(struct xkb_server_state *state,
                                     struct xkb_filter *filter)
{
    log_err(state->base.keymap->ctx,
            XKB_ERROR_UNBALANCED_KEY_EVENT_STREAM,
            "Unbalanced key event stream: reference counter of a %s filter "
            "saturated; the key press is consumed and the filter released.\n",
            ActionTypeText(filter->action.type));
}

/**
 * Try to increment the filter’s ref counter.
 *
 * @returns Whether the counter was incremented or not.
 * If not, then the caller must release the filter.
 */
static bool
xkb_filter_refcount_try_inc(struct xkb_server_state *state,
                            struct xkb_filter *filter)
{
    filter->refcnt++;
    if (likely(filter->refcnt))
        return true;

    /* Saturated reference counter: clamp */
    filter->refcnt--;
    xkb_filter_refcount_saturated_report(state, filter);
    return false;
}

static bool
xkb_filter_group_set_func(struct xkb_server_state *state,
                          struct xkb_events *events,
                          struct xkb_filter *filter,
                          const struct xkb_key *key,
                          enum xkb_key_direction direction)
{
    if (key != filter->key) {
        filter->action.group.flags &= ~ACTION_LOCK_CLEAR;
        return XKB_FILTER_CONTINUE;
    }

    switch (direction) {
    case XKB_KEY_DOWN:
        if (!xkb_filter_refcount_try_inc(state, filter))
            break;
        /* fallthrough */
    case XKB_KEY_REPEATED:
        return XKB_FILTER_CONSUME;
    default:
        if (--filter->refcnt)
            return XKB_FILTER_CONSUME;
    }

    static_assert(sizeof(state->base.components.base_group) == sizeof(filter->priv),
                  "Max groups don't fit");
    state->base.components.base_group -= (int32_t)filter->priv;

    if (filter->action.group.flags & ACTION_LOCK_CLEAR)
        state->base.components.locked_group = 0;

    filter->func = NULL;
    return XKB_FILTER_CONSUME;
}

static enum xkb_state_component
get_state_component_changes(const struct state_components *a,
                            const struct state_components *b)
{
    enum xkb_state_component mask = 0;

    if (a->group != b->group)
        mask |= XKB_STATE_LAYOUT_EFFECTIVE;
    if (a->base_group != b->base_group)
        mask |= XKB_STATE_LAYOUT_DEPRESSED;
    if (a->latched_group != b->latched_group)
        mask |= XKB_STATE_LAYOUT_LATCHED;
    if (a->locked_group != b->locked_group)
        mask |= XKB_STATE_LAYOUT_LOCKED;
    if (a->mods != b->mods)
        mask |= XKB_STATE_MODS_EFFECTIVE;
    if (a->base_mods != b->base_mods)
        mask |= XKB_STATE_MODS_DEPRESSED;
    if (a->latched_mods != b->latched_mods)
        mask |= XKB_STATE_MODS_LATCHED;
    if (a->locked_mods != b->locked_mods)
        mask |= XKB_STATE_MODS_LOCKED;
    if (a->leds != b->leds)
        mask |= XKB_STATE_LEDS;
    if (a->controls != b->controls)
        mask |= XKB_STATE_CONTROLS_EFFECTIVE;

    return mask;
}

static void
xkb_filter_group_lock_new(struct xkb_server_state *state,
                          struct xkb_events *events,
                          struct xkb_filter *filter)
{
    if (filter->action.group.flags & ACTION_LOCK_ON_RELEASE) {
        /*
         * Lock on key release: do nothing on key press.
         *
         * This is a keymap format v2 extension.
         */
        return;
    } else {
        /* Lock on key press */
        apply_group_delta(filter, &state->base, locked_group);
    }
}

static bool
xkb_filter_group_lock_func(struct xkb_server_state *state,
                           struct xkb_events *events,
                           struct xkb_filter *filter,
                           const struct xkb_key *key,
                           enum xkb_key_direction direction)
{
    if (key != filter->key) {
        if ((filter->action.group.flags & ACTION_LOCK_ON_RELEASE) &&
            direction == XKB_KEY_DOWN) {
            /*
             * Another key has been pressed after the locking key:
             * cancel group lock on release.
             *
             * This is a keymap v2 extension.
             */
            filter->action.group.flags &= ~ACTION_LOCK_ON_RELEASE;
        }
        return XKB_FILTER_CONTINUE;
    }

    switch (direction) {
    case XKB_KEY_DOWN:
        if (!xkb_filter_refcount_try_inc(state, filter))
            break;
        /* fallthrough */
    case XKB_KEY_REPEATED:
        return XKB_FILTER_CONSUME;
    default:
        if (--filter->refcnt)
            return XKB_FILTER_CONSUME;
    }

    if (filter->action.group.flags & ACTION_LOCK_ON_RELEASE) {
        /*
         * Lock on key release
         *
         * This is a keymap v2 extension.
         */
        apply_group_delta(filter, &state->base, locked_group);
    } else {
        /* Lock on key press: do nothing on key release. */
    }
    filter->func = NULL;
    return XKB_FILTER_CONSUME;
}

static bool
xkb_action_breaks_latch(const union xkb_action *action,
                        enum xkb_action_controls controls,
                        enum xkb_internal_action_flags flag,
                        xkb_mod_mask_t mask)
{
    switch (action->type) {
    case ACTION_TYPE_NONE:
    case ACTION_TYPE_VOID:
    case ACTION_TYPE_PTR_BUTTON:
    case ACTION_TYPE_PTR_LOCK:
    case ACTION_TYPE_CTRL_SET:
    case ACTION_TYPE_CTRL_LOCK:
    case ACTION_TYPE_SWITCH_VT:
    case ACTION_TYPE_TERMINATE:
    case ACTION_TYPE_REDIRECT_KEY:
        return true;
    case ACTION_TYPE_PTR_MOVE:
    case ACTION_TYPE_PTR_DEFAULT:
        return !(controls & CONTROL_MOUSE_KEYS);
    case ACTION_TYPE_INTERNAL:
        return (action->internal.flags & flag) &&
               ((action->internal.clear_latched_mods & mask) == mask);
    default:
        {} /* Label followed by declaration requires C23 */
        /* Ensure to not miss `xkb_action_type` updates */
        static_assert(ACTION_TYPE_INTERNAL == 20 &&
                      ACTION_TYPE_INTERNAL + 1 == _ACTION_TYPE_NUM_ENTRIES,
                      "Missing action type");
        return false;
    }
}

enum xkb_key_latch_state {
    NO_LATCH = 0,
    LATCH_KEY_DOWN,
    LATCH_PENDING,
    _KEY_LATCH_STATE_NUM_ENTRIES
};

#define MAX_XKB_KEY_LATCH_STATE_LOG2 2
#if (_KEY_LATCH_STATE_NUM_ENTRIES > (1 << MAX_XKB_KEY_LATCH_STATE_LOG2)) || \
    (-XKB_MAX_GROUPS) < (INT32_MIN >> MAX_XKB_KEY_LATCH_STATE_LOG2) || \
      XKB_MAX_GROUPS > (INT32_MAX >> MAX_XKB_KEY_LATCH_STATE_LOG2)
#error "Cannot represent priv field of the group latch filter"
#endif

/* Hold the latch state *and* the group delta */
union group_latch_priv {
    uint32_t priv;
    struct {
        /* The type is really: enum xkb_key_latch_state, but it is problematic
         * on Windows, because it is interpreted as signed and leads to wrong
         * negative values. */
        unsigned int latch:MAX_XKB_KEY_LATCH_STATE_LOG2;
        int32_t group_delta:(32 - MAX_XKB_KEY_LATCH_STATE_LOG2);
    };
};

static void
xkb_filter_group_latch_new(struct xkb_server_state *state,
                           struct xkb_events *events,
                           struct xkb_filter *filter)
{
    const union group_latch_priv priv = {
        .latch = LATCH_KEY_DOWN,
        .group_delta = (filter->action.group.flags & ACTION_ABSOLUTE_SWITCH)
            ? filter->action.group.group - state->base.components.base_group
            : filter->action.group.group
    };
    filter->priv = priv.priv;
    /* Like group set */
    apply_group_delta(filter, &state->base, base_group);
}

static bool
xkb_filter_group_latch_func(struct xkb_server_state *state,
                            struct xkb_events *events,
                            struct xkb_filter *filter,
                            const struct xkb_key *key,
                            enum xkb_key_direction direction)
{
    union group_latch_priv priv = {.priv = filter->priv};
    enum xkb_key_latch_state latch = priv.latch;

    if (direction == XKB_KEY_DOWN) {
        const union xkb_action *actions = NULL;
        const xkb_action_count_t count = xkb_key_get_actions(&state->base, key,
                                                             &actions);

        if (latch == LATCH_KEY_DOWN) {
            /*
             * Another key was pressed while we’ve still got the latching key
             * held down.
             *
             * The exact behavior depends on the accessibility flag:
             * XKB_A11Y_LATCH_SIMULTANEOUS_KEYS.
             *
             * It results in either:
             * • No change.
             * • Prevent the latch to trigger and keep the base group set by
             *   xkb_filter_group_latch_new(), until the latch key is
             *   released.
             */
            if (state->a11y_flags & XKB_A11Y_LATCH_SIMULTANEOUS_KEYS) {
                /*
                 * Prevent the latch to trigger only if some of the pressed
                 * key’s actions breaks latches, mirroring the behavior in the
                 * LATCH_PENDING state.
                 *
                 * This is an extension to the X11 XKB protocol.
                 */
                for (xkb_action_count_t k = 0; k < count; k++) {
                    if (xkb_action_breaks_latch(&(actions[k]),
                                                state->base.components.controls,
                                                INTERNAL_BREAKS_GROUP_LATCH,
                                                0))
                    {
                        latch = NO_LATCH;
                        break;
                    }
                }
            } else {
                /* Unconditionally prevent the latch to trigger. */
                latch = NO_LATCH;
            }
        }
        else if (latch == LATCH_PENDING) {
            /* If this is a new keypress and we're awaiting our single latched
             * keypress, then either break the latch if any random key is
             * pressed, or promote it to a lock if it's the same group delta &
             * flags and latchToLock option is enabled. */
            const bool sticky_keys = state->base.components.controls
                                   & CONTROL_STICKY_KEYS;
            /*
             * NOTE: Action’s flags other than `ACTION_ABSOLUTE_SWITCH` are
             * not compared:
             * - flags may have been modified by keyboard controls at the
             *   creation of the filter;
             * - it is unlikely to have two LatchGroup() actions on the same
             *   key that differ only by their flags;
             * - even if it were the case, one would most likely want both
             *   actions to be considered compatible in this context.
             */
            for (xkb_action_count_t k = 0; k < count; k++) {
                if (((actions[k].type == ACTION_TYPE_GROUP_LATCH) ||
                     (actions[k].type == ACTION_TYPE_GROUP_SET && sticky_keys)) &&
                     actions[k].group.group == filter->action.group.group &&
                     (actions[k].group.flags & ACTION_ABSOLUTE_SWITCH) ==
                     (filter->action.group.flags & ACTION_ABSOLUTE_SWITCH)) {
                    if (filter->action.group.flags & ACTION_LATCH_TO_LOCK &&
                        filter->action.group.group != 0)
                    {
                        /* Promote to lock */
                        filter->action.type = ACTION_TYPE_GROUP_LOCK;
                        filter->func = xkb_filter_group_lock_func;
                        xkb_filter_group_lock_new(state, events, filter);
                        state->base.components.latched_group -= priv.group_delta;
                        filter->key = key;
                        /* XXX beep beep! */
                        return XKB_FILTER_CONSUME;
                    }
                    /* Do nothing if `latchToLock` option is not activated; if
                     * the latch is not broken by the following actions and the
                     * key is not consumed, then another latch filter will be
                     * created.
                     */
                    continue;
                }
                else if (xkb_action_breaks_latch(&(actions[k]),
                                                 state->base.components.controls,
                                                 INTERNAL_BREAKS_GROUP_LATCH,
                                                 0))
                {
                    /* Breaks the latch */
                    state->base.components.latched_group -= priv.group_delta;
                    filter->func = NULL;
                    return XKB_FILTER_CONTINUE;
                }
            }
        }
        else {
            /* Ignore press in NO_LATCH state */
            assert(latch == NO_LATCH);
        }
    }
    else if (key != filter->key) {
        /* Ignore repeat/release of other keys */
    }
    else if (direction == XKB_KEY_REPEATED) {
        return XKB_FILTER_CONSUME; // TODO: check
    }
    else {
        /* Our key got released.  If we've set it to clear locks, and we
         * currently have a group locked, then release it and
         * don't actually latch.  Else we've actually hit the latching
         * stage, so set PENDING and move our group from base to
         * latched. */
        if ((filter->action.group.flags & ACTION_LOCK_CLEAR) &&
             state->base.components.locked_group) {
            if (latch == LATCH_PENDING)
                state->base.components.latched_group -= priv.group_delta;
            else
                state->base.components.base_group -= priv.group_delta;
            state->base.components.locked_group = 0;
            filter->func = NULL;
        }
        /* Broken latch */
        else if (latch == NO_LATCH) {
            state->base.components.base_group -= priv.group_delta;
            filter->func = NULL;
        }
        /* We may already have reached the latch state if pressing the
         * key multiple times without latch-to-lock enabled. */
        else if (latch == LATCH_KEY_DOWN) {
            latch = LATCH_PENDING;
            /* Switch from set to latch */
            state->base.components.base_group -= priv.group_delta;
            state->base.components.latched_group += priv.group_delta;
            /* XXX beep beep! */
        }
    }

    priv.latch = latch;
    filter->priv = priv.priv;

    return XKB_FILTER_CONTINUE;
}

static void
xkb_filter_mod_set_new(struct xkb_server_state *state,
                       struct xkb_events *events,
                       struct xkb_filter *filter)
{
    const enum xkb_action_flags unlock = ACTION_UNLOCK_ON_PRESS
                                       | ACTION_LOCK_CLEAR;
    if ((filter->action.mods.flags & unlock) == unlock) {
        /*
         * Unlock on press
         *
         * This is a keymap v2 extension.
         */
        filter->priv = filter->action.mods.mods.mask
                     & ~state->base.components.locked_mods;
        state->base.components.locked_mods &= ~filter->action.mods.mods.mask;
    } else {
        filter->priv = filter->action.mods.mods.mask;
    }

    state->set_mods |= (xkb_mod_mask_t) filter->priv;
}

static bool
xkb_filter_mod_set_func(struct xkb_server_state *state,
                        struct xkb_events *events,
                        struct xkb_filter *filter,
                        const struct xkb_key *key,
                        enum xkb_key_direction direction)
{

    if (key != filter->key) {
        filter->action.mods.flags &= ~ACTION_LOCK_CLEAR;
        return XKB_FILTER_CONTINUE;
    }

    switch (direction) {
    case XKB_KEY_DOWN:
        if (!xkb_filter_refcount_try_inc(state, filter))
            break;
        /* fallthrough */
    case XKB_KEY_REPEATED:
        return XKB_FILTER_CONSUME;
    default:
        if (--filter->refcnt)
            return XKB_FILTER_CONSUME;
    }

    state->clear_mods |= (xkb_mod_mask_t) filter->priv;
    const enum xkb_action_flags unlock = ACTION_UNLOCK_ON_PRESS
                                       | ACTION_LOCK_CLEAR;
    if ((filter->action.mods.flags & unlock) == ACTION_LOCK_CLEAR)
        state->base.components.locked_mods &= ~filter->action.mods.mods.mask;

    filter->func = NULL;
    return XKB_FILTER_CONSUME;
}

static void
xkb_filter_mod_lock_new(struct xkb_server_state *state,
                        struct xkb_events *events,
                        struct xkb_filter *filter)
{
    filter->priv = (state->base.components.locked_mods &
                    filter->action.mods.mods.mask);

    if (filter->priv && (filter->action.mods.flags & ACTION_UNLOCK_ON_PRESS)) {
        /*
         * Some of the target modifiers were locked before key press: unlock.
         *
         * This is a keymap v2 extension: unlock-on-press.
         */
        if (!(filter->action.mods.flags & ACTION_LOCK_NO_UNLOCK))
            state->base.components.locked_mods &= ~filter->priv;
        /* No further action: cancel filter */
        filter->func = NULL;
    } else {
        /* Set base mods; lock mods if relevant (XKB 1.0 spec) */
        state->set_mods |= filter->action.mods.mods.mask;
        if (!(filter->action.mods.flags & ACTION_LOCK_NO_LOCK))
            state->base.components.locked_mods |= filter->action.mods.mods.mask;
    }
}

static bool
xkb_filter_mod_lock_func(struct xkb_server_state *state,
                         struct xkb_events *events,
                         struct xkb_filter *filter,
                         const struct xkb_key *key,
                         enum xkb_key_direction direction)
{
    if (key != filter->key)
        return XKB_FILTER_CONTINUE;

    switch (direction) {
    case XKB_KEY_DOWN:
        if (!xkb_filter_refcount_try_inc(state, filter))
            break;
        /* fallthrough */
    case XKB_KEY_REPEATED:
        return XKB_FILTER_CONSUME;
    default:
        if (--filter->refcnt)
            return XKB_FILTER_CONSUME;
    }

    state->clear_mods |= filter->action.mods.mods.mask;
    if (!(filter->action.mods.flags & ACTION_LOCK_NO_UNLOCK))
        state->base.components.locked_mods &= ~filter->priv;

    filter->func = NULL;
    return XKB_FILTER_CONSUME;
}

static void
xkb_filter_mod_latch_new(struct xkb_server_state *state,
                         struct xkb_events *events,
                         struct xkb_filter *filter)
{
    /* Latch-on-press + clear-locks imply unlock-on-press */
    const enum xkb_action_flags unlockOnPress = ACTION_UNLOCK_ON_PRESS
                                              | ACTION_LATCH_ON_PRESS;

    if ((filter->action.mods.flags & ACTION_LOCK_CLEAR) &&
        (filter->action.mods.flags & unlockOnPress) &&
        (state->base.components.locked_mods & filter->action.mods.mods.mask) ==
         filter->action.mods.mods.mask) {
        /*
         * Unlock on press
         *
         * This is a keymap v2 extension: clear locks and do not latch.
         */
        state->base.components.locked_mods &= ~filter->action.mods.mods.mask;
        filter->func = NULL;
    } else if (filter->action.mods.flags & ACTION_LATCH_ON_PRESS) {
        /*
         * Latch on key press
         *
         * This is a keymap format v2 extension.
         */
        filter->priv = LATCH_PENDING;
        state->base.components.latched_mods |= filter->action.mods.mods.mask;
        /* XXX beep beep! */
    } else {
        /* XKB standard latch action */
        filter->priv = LATCH_KEY_DOWN;
        state->set_mods |= filter->action.mods.mods.mask;
    }
}

static bool
xkb_filter_mod_latch_func(struct xkb_server_state *state,
                          struct xkb_events *events,
                          struct xkb_filter *filter,
                          const struct xkb_key *key,
                          enum xkb_key_direction direction)
{
    enum xkb_key_latch_state latch = filter->priv;

    if (direction == XKB_KEY_DOWN) {
        const union xkb_action *actions = NULL;
        const xkb_action_count_t count = xkb_key_get_actions(&state->base, key,
                                                             &actions);

        if (latch == LATCH_KEY_DOWN) {
            /*
             * Another key was pressed while we’ve still got the latching key
             * held down.
             *
             * The exact behavior depends on the accessibility flag:
             * XKB_A11Y_LATCH_SIMULTANEOUS_KEYS.
             *
             * It results in either:
             * • No change.
             * • Prevent the latch to trigger and keep the base modifiers set
             *   by xkb_filter_mod_latch_new(), until the latch key is released.
             */
            if (state->a11y_flags & XKB_A11Y_LATCH_SIMULTANEOUS_KEYS) {
                /*
                 * Prevent the latch to trigger only if some of the pressed
                 * key’s actions breaks latches, mirroring the behavior in the
                 * LATCH_PENDING state.
                 *
                 * This is an extension to the X11 XKB protocol.
                 */
                for (xkb_action_count_t k = 0; k < count; k++) {
                    if (xkb_action_breaks_latch(&(actions[k]),
                                                state->base.components.controls,
                                                INTERNAL_BREAKS_MOD_LATCH,
                                                filter->action.mods.mods.mask))
                    {
                        latch = NO_LATCH;
                        break;
                    }
                }
            } else {
                /* Unconditionally prevent the latch to trigger. */
                latch = NO_LATCH;
            }
        }
        else if (latch == LATCH_PENDING) {
            /* If this is a new keypress and we're awaiting our single latched
             * keypress, then either break the latch if any random key is pressed,
             * or promote it to a lock or plain base set if it's the same
             * modifier. */
            const bool sticky_keys = state->base.components.controls
                                   & CONTROL_STICKY_KEYS;
            /*
             * NOTE: Action’s flags are not compared:
             * - flags may have been modified by keyboard controls at the
             *   creation of the filter;
             * - it is unlikely to have two LatchMods() actions on the same
             *   key that differ only by their flags;
             * - even if it were the case, one would most likely want both
             *   actions to be considered compatible in this context.
             */
            for (xkb_action_count_t k = 0; k < count; k++) {
                if (((actions[k].type == ACTION_TYPE_MOD_LATCH) ||
                     (actions[k].type == ACTION_TYPE_MOD_SET && sticky_keys)) &&
                    actions[k].mods.mods.mask == filter->action.mods.mods.mask)
                {
                    if (filter->action.mods.flags & ACTION_LATCH_TO_LOCK) {
                        /* Mutate the action to LockMods() */
                        filter->action.type = ACTION_TYPE_MOD_LOCK;
                        filter->func = xkb_filter_mod_lock_func;
                        xkb_filter_mod_lock_new(state, events, filter);
                    }
                    else {
                        /* Mutate the action to SetMods() */
                        filter->action.type = ACTION_TYPE_MOD_SET;
                        filter->func = xkb_filter_mod_set_func;
                        xkb_filter_mod_set_new(state, events, filter);
                    }
                    filter->key = key;
                    /* Clear latches */
                    state->base.components.latched_mods &=
                        ~filter->action.mods.mods.mask;
                    /* XXX beep beep! */
                    return XKB_FILTER_CONSUME;
                }
                else if (xkb_action_breaks_latch(&(actions[k]),
                                                 state->base.components.controls,
                                                 INTERNAL_BREAKS_MOD_LATCH,
                                                 filter->action.mods.mods.mask))
                {
                    /* XXX: This may be totally broken, we might need to break the
                     *      latch in the next run after this press? */
                    state->base.components.latched_mods &=
                        ~filter->action.mods.mods.mask;
                    filter->func = NULL;
                    return XKB_FILTER_CONTINUE;
                }
            }
        }
        else {
            /* Ignore press in NO_LATCH state */
            assert(latch == NO_LATCH);
        }
    }
    else if (key != filter->key) {
        /* Ignore repeat/release of other keys */
    }
    else if (direction == XKB_KEY_REPEATED) {
        return XKB_FILTER_CONSUME; // TODO: check
    }
    else {
        /* Our key got released.  If we’ve set it to clear locks, and we
         * currently have the same modifiers locked, then release them and
         * don't actually latch.  Else we’ve actually hit the latching
         * stage, so set PENDING and move our modifier from base to
         * latched. */

        /* Latch-on-press + clear-locks imply unlock-on-press */
        const enum xkb_action_flags unlockOnPress = ACTION_UNLOCK_ON_PRESS
                                                  | ACTION_LATCH_ON_PRESS;

        if ((filter->action.mods.flags & ACTION_LOCK_CLEAR) &&
            !(filter->action.mods.flags & unlockOnPress) &&
            (state->base.components.locked_mods &
             filter->action.mods.mods.mask) == filter->action.mods.mods.mask)
        {
            /* XXX: We might be a bit overenthusiastic about clearing
             *      mods other filters have set here? */
            if (latch == LATCH_PENDING)
                state->base.components.latched_mods &=
                    ~filter->action.mods.mods.mask;
            else
                state->clear_mods |= filter->action.mods.mods.mask;
            state->base.components.locked_mods &= ~filter->action.mods.mods.mask;
            filter->func = NULL;
        }
        else if (latch == NO_LATCH) {
            /* Broken latch */
            state->clear_mods |= filter->action.mods.mods.mask;
            filter->func = NULL;
        }
        else if (!(filter->action.mods.flags & ACTION_LATCH_ON_PRESS)) {
            latch = LATCH_PENDING;
            state->clear_mods |= filter->action.mods.mods.mask;
            state->base.components.latched_mods |= filter->action.mods.mods.mask;
            /* XXX beep beep! */
        }
    }

    filter->priv = latch;

    return XKB_FILTER_CONTINUE;
}

static void
append_pointer_move(struct xkb_events *events,
                    struct xkb_filter *filter)
{
    enum xkb_pointer_motion_flags flags = 0;
    if (filter->action.ptr.flags & ACTION_ABSOLUTE_X)
        flags |= XKB_POINTER_MOTION_ABSOLUTE_X;
    if (filter->action.ptr.flags & ACTION_ABSOLUTE_Y)
        flags |= XKB_POINTER_MOTION_ABSOLUTE_Y;
    if (filter->action.ptr.flags & ACTION_REPEAT)
        flags |= XKB_POINTER_MOTION_REPEATS;
    darray_append(events->queue, (struct xkb_event) {
        .ctx = events->ctx, /* borrowed from events */
        .type = XKB_EVENT_TYPE_POINTER_MOTION,
        .pointer_motion = {
            .size = sizeof(((struct xkb_event*)0)->pointer_motion),
            .flags = flags,
            .x = filter->action.ptr.x,
            .y = filter->action.ptr.y,
        }
    });
}

static void
xkb_filter_pointer_move_new(struct xkb_server_state *state,
                            struct xkb_events *events,
                            struct xkb_filter *filter)
{
    if (!events) {
        filter->func = NULL;
        return;
    }

    assert(state->base.components.controls & XKB_KEYBOARD_CONTROL_MOUSE_KEYS);
    append_pointer_move(events, filter);
    state->flags &= ~STATE_REQUIRE_KEY_EVENT;
}

static bool
xkb_filter_pointer_move_func(struct xkb_server_state *state,
                             struct xkb_events *events,
                             struct xkb_filter *filter,
                             const struct xkb_key *key,
                             enum xkb_key_direction direction)
{
    if (key != filter->key || !events)
        return XKB_FILTER_CONTINUE;

    state->flags &= ~STATE_REQUIRE_KEY_EVENT;

    switch (direction) {
    case XKB_KEY_DOWN:
        if (!xkb_filter_refcount_try_inc(state, filter))
            break;
        append_pointer_move(events, filter);
        return XKB_FILTER_CONSUME;
    case XKB_KEY_REPEATED:
        if (filter->action.ptr.flags & ACTION_REPEAT)
            append_pointer_move(events, filter);
        return XKB_FILTER_CONSUME;
    default:
        if (--filter->refcnt)
            return XKB_FILTER_CONSUME;
    }

    filter->func = NULL;
    return XKB_FILTER_CONSUME;
}

static void
append_pointer_button(struct xkb_events * restrict events,
                      struct xkb_filter * restrict filter,
                      enum xkb_pointer_button_state button_state,
                      uint8_t count)
{
    darray_append(events->queue, (struct xkb_event) {
        .ctx = events->ctx, /* borrowed from events */
        .type = XKB_EVENT_TYPE_POINTER_BUTTON,
        .pointer_button = {
            .size = sizeof(((struct xkb_event*)0)->pointer_button),
            .button = filter->priv,
            .state = button_state,
            .count = count,
        }
    });
}

static void
xkb_filter_pointer_button_new(struct xkb_server_state *state,
                              struct xkb_events *events,
                              struct xkb_filter *filter)
{
    if (!events || state->base.mode != SERVER_STATE ||
        !(state->base.components.controls & XKB_KEYBOARD_CONTROL_MOUSE_KEYS))
    {
        filter->func = NULL;
        return;
    }

    struct xkb_machine * const sm = (struct xkb_machine *)state;

    /* Resolve button */
    const xkb_pointer_button_index_t button =
        (filter->action.btn.button == XKB_POINTER_BUTTON_DEFAULT)
            ? sm->mouse.default_button
            : filter->action.btn.button;
    filter->priv = button;

    const enum xkb_pointer_button_state button_state =
        XKB_POINTER_BUTTON_PRESSED;
    append_pointer_button(events, filter, button_state,
                          filter->action.btn.count);
    state->flags &= ~STATE_REQUIRE_KEY_EVENT;
}

static bool
xkb_filter_pointer_button_func(struct xkb_server_state *state,
                               struct xkb_events *events,
                               struct xkb_filter *filter,
                               const struct xkb_key *key,
                               enum xkb_key_direction direction)
{
    if (key != filter->key || !events)
        return XKB_FILTER_CONTINUE;

    state->flags &= ~STATE_REQUIRE_KEY_EVENT;

    switch (direction) {
    case XKB_KEY_DOWN:
        if (!xkb_filter_refcount_try_inc(state, filter))
            break;
        /* fallthrough */
    case XKB_KEY_REPEATED:
        return XKB_FILTER_CONSUME;
    default:
        if (--filter->refcnt)
            return XKB_FILTER_CONSUME;
    }

    if (!filter->action.btn.count)
        append_pointer_button(events, filter, XKB_POINTER_BUTTON_RELEASED, 0);

    filter->func = NULL;
    return XKB_FILTER_CONSUME;
}


struct xkb_filter_pointer_lock_button_priv {
    uint32_t button:31;
    #ifdef _WIN32
    uint32_t locked:1; // MSVC requires matching types to pack bitfields
    #else
    bool locked:1;
    #endif
};

enum {
    XKB_FILTER_POINTER_LOCK_BUTTON_PRIV_WIDTH =
        sizeof(struct xkb_filter_pointer_lock_button_priv) * CHAR_BIT,
    XKB_FILTER_POINTER_LOCK_BUTTON_PRIV_MAX =
        (UINT64_C(1) << XKB_FILTER_POINTER_LOCK_BUTTON_PRIV_WIDTH) - 1
};

static_assert(sizeof(struct xkb_filter_pointer_lock_button_priv) ==
              sizeof(((struct xkb_filter*)0)->priv), "");
static_assert((uint32_t)XKB_POINTER_BUTTON_MAX < (uint32_t)XKB_FILTER_POINTER_LOCK_BUTTON_PRIV_MAX,
              "xkb_filter_pointer_lock_button_priv cannot store button");

static void
xkb_filter_pointer_lock_button_new(struct xkb_server_state *state,
                                   struct xkb_events *events,
                                   struct xkb_filter *filter)
{
    if (!events || state->base.mode != SERVER_STATE ||
        !(state->base.components.controls & XKB_KEYBOARD_CONTROL_MOUSE_KEYS))
    {
        filter->func = NULL;
        return;
    }

    state->flags &= ~STATE_REQUIRE_KEY_EVENT;

    struct xkb_machine * const sm = (struct xkb_machine *)state;

    /* Resolve button */
    const xkb_pointer_button_index_t button =
        (filter->action.btn.button == XKB_POINTER_BUTTON_DEFAULT)
            ? sm->mouse.default_button
            : filter->action.btn.button;

    static_assert(XKB_POINTER_BUTTON_MASK_WIDTH <= 8,
                  "invalid UINTx_C() macro");
    static_assert(XKB_POINTER_BUTTON_MAX <= XKB_POINTER_BUTTON_MASK_WIDTH,
                  "invalid left shift");
    const xkb_pointer_button_mask_t mask = (UINT8_C(1) << button);

    const bool locked = (sm->mouse.locked_buttons & mask);

    if (!locked && !(filter->action.btn.flags & ACTION_LOCK_NO_LOCK)) {
        sm->mouse.locked_buttons |= mask;
        filter->priv = button;
        append_pointer_button(events, filter, XKB_POINTER_BUTTON_PRESSED, 0);
    }

    struct xkb_filter_pointer_lock_button_priv *priv =
        (struct xkb_filter_pointer_lock_button_priv*)&filter->priv;
    priv->button = button;
    priv->locked = locked;
}

static bool
xkb_filter_pointer_lock_button_func(struct xkb_server_state *state,
                                    struct xkb_events *events,
                                    struct xkb_filter *filter,
                                    const struct xkb_key *key,
                                    enum xkb_key_direction direction)
{
    if (key != filter->key || !events || state->base.mode != SERVER_STATE)
        return XKB_FILTER_CONTINUE;

    state->flags &= ~STATE_REQUIRE_KEY_EVENT;

    switch (direction) {
    case XKB_KEY_DOWN:
        if (!xkb_filter_refcount_try_inc(state, filter))
            break;
        /* fallthrough */
    case XKB_KEY_REPEATED:
        return XKB_FILTER_CONSUME;
    default:
        if (--filter->refcnt)
            return XKB_FILTER_CONSUME;
    }

    const struct xkb_filter_pointer_lock_button_priv *priv =
        (struct xkb_filter_pointer_lock_button_priv*)&filter->priv;

    if (priv->locked && !(filter->action.btn.flags & ACTION_LOCK_NO_UNLOCK)) {
        struct xkb_machine * const sm = (struct xkb_machine *)state;

        static_assert(XKB_POINTER_BUTTON_MASK_WIDTH <= 8,
                      "invalid UINTx_C() macro");
        static_assert(XKB_POINTER_BUTTON_MAX <= XKB_POINTER_BUTTON_MASK_WIDTH,
                      "invalid left shift");
        const xkb_pointer_button_mask_t mask = (UINT8_C(1) << priv->button);

        sm->mouse.locked_buttons &= ~mask;
        filter->priv = priv->button;
        append_pointer_button(events, filter, XKB_POINTER_BUTTON_RELEASED, 0);
    }

    filter->func = NULL;
    return XKB_FILTER_CONSUME;
}

static void
xkb_filter_pointer_set_default_button_new(struct xkb_server_state *state,
                                          struct xkb_events *events,
                                          struct xkb_filter *filter)
{
    if (!events || state->base.mode != SERVER_STATE ||
        !(state->base.components.controls & XKB_KEYBOARD_CONTROL_MOUSE_KEYS))
    {
        filter->func = NULL;
        return;
    }

    state->flags &= ~STATE_REQUIRE_KEY_EVENT;

    struct xkb_machine * const sm = (struct xkb_machine *)state;

    static_assert(2 * XKB_POINTER_BUTTON_MAX <= INT_MAX, "lossy conversion");
    int button = (filter->action.dflt.flags & ACTION_ABSOLUTE_SWITCH)
        ? filter->action.dflt.value
        : sm->mouse.default_button + filter->action.dflt.value;

    /* Wrap into range */
    const int rem = button % XKB_POINTER_BUTTON_MAX;
    sm->mouse.default_button = (rem >= 0)
        ? (xkb_pointer_button_index_t)rem
        : (xkb_pointer_button_index_t)(rem + XKB_POINTER_BUTTON_MAX);
}

static bool
xkb_filter_pointer_set_default_button_func(struct xkb_server_state *state,
                                           struct xkb_events *events,
                                           struct xkb_filter *filter,
                                           const struct xkb_key *key,
                                           enum xkb_key_direction direction)
{
    if (key != filter->key || !events)
        return XKB_FILTER_CONTINUE;

    state->flags &= ~STATE_REQUIRE_KEY_EVENT;

    switch (direction) {
    case XKB_KEY_DOWN:
        if (!xkb_filter_refcount_try_inc(state, filter))
            break;
        /* fallthrough */
    case XKB_KEY_REPEATED:
        return XKB_FILTER_CONSUME;
    default:
        if (--filter->refcnt)
            return XKB_FILTER_CONSUME;
    }

    filter->func = NULL;
    return XKB_FILTER_CONSUME;
}

static void
xkb_filter_terminate_server_new(struct xkb_server_state *state,
                                struct xkb_events *events,
                                struct xkb_filter *filter)
{
    if (!events || state->base.mode != SERVER_STATE ||
        !(((struct xkb_machine *)state)->flags & XKB_MACHINE_SERVER_ACTIONS))
    {
        filter->func = NULL;
        return;
    }

    state->flags &= ~STATE_REQUIRE_KEY_EVENT;

    darray_append(events->queue, (struct xkb_event) {
        .ctx = events->ctx, /* borrowed from events */
        .type = XKB_EVENT_TYPE_TERMINATE_DISPLAY_SERVER,
    });
}

static bool
xkb_filter_terminate_server_func(struct xkb_server_state *state,
                                 struct xkb_events *events,
                                 struct xkb_filter *filter,
                                 const struct xkb_key *key,
                                 enum xkb_key_direction direction)
{
    if (key != filter->key || !events)
        return XKB_FILTER_CONTINUE;

    state->flags &= ~STATE_REQUIRE_KEY_EVENT;

    switch (direction) {
    case XKB_KEY_DOWN:
        if (!xkb_filter_refcount_try_inc(state, filter))
            break;
        /* fallthrough */
    case XKB_KEY_REPEATED:
        return XKB_FILTER_CONSUME;
    default:
        if (--filter->refcnt)
            return XKB_FILTER_CONSUME;
    }

    filter->func = NULL;
    return XKB_FILTER_CONSUME;
}

static void
xkb_filter_switch_virtual_console_new(struct xkb_server_state *state,
                                      struct xkb_events *events,
                                      struct xkb_filter *filter)
{
    if (!events || state->base.mode != SERVER_STATE ||
        !(((struct xkb_machine *)state)->flags & XKB_MACHINE_SERVER_ACTIONS))
    {
        filter->func = NULL;
        return;
    }

    state->flags &= ~STATE_REQUIRE_KEY_EVENT;

    darray_append(events->queue, (struct xkb_event) {
        .ctx = events->ctx, /* borrowed from events */
        .type = XKB_EVENT_TYPE_SWITCH_VIRTUAL_CONSOLE,
        .virtual_console = {
            .index_or_offset = filter->action.screen.screen,
            .is_offset = !(filter->action.screen.flags & ACTION_ABSOLUTE_SWITCH)
        }
    });
}

static bool
xkb_filter_switch_virtual_console_func(struct xkb_server_state *state,
                                       struct xkb_events *events,
                                       struct xkb_filter *filter,
                                       const struct xkb_key *key,
                                       enum xkb_key_direction direction)
{
    if (key != filter->key || !events)
        return XKB_FILTER_CONTINUE;

    state->flags &= ~STATE_REQUIRE_KEY_EVENT;

    switch (direction) {
    case XKB_KEY_DOWN:
        if (!xkb_filter_refcount_try_inc(state, filter))
            break;
        /* fallthrough */
    case XKB_KEY_REPEATED:
        return XKB_FILTER_CONSUME;
    default:
        if (--filter->refcnt)
            return XKB_FILTER_CONSUME;
    }

    filter->func = NULL;
    return XKB_FILTER_CONSUME;
}

static inline void
clear_all_latches_and_locks(struct xkb_server_state *state,
                            struct xkb_events *events);

static void
xkb_filter_ctrls_new(struct xkb_server_state *state,
                     struct xkb_events *events,
                     struct xkb_filter *filter)
{
    if (filter->action.type == ACTION_TYPE_CTRL_SET) {
        /* Set: save the specified controls that are *not* already enabled */
        filter->priv = (uint32_t) (
            (~state->base.components.controls) & filter->action.ctrls.ctrls
        );
    } else {
        /* Lock: save the specified controls that *are* already enabled */
        filter->priv = (uint32_t) (
            state->base.components.controls & filter->action.ctrls.ctrls
        );
    }

    if (filter->action.type == ACTION_TYPE_CTRL_SET ||
        !(filter->action.ctrls.flags & ACTION_LOCK_NO_LOCK)) {
        /* Enable the specified controls that are not already enabled */
        state->base.components.controls |= filter->action.ctrls.ctrls;
    }
}

static bool
xkb_filter_ctrls_func(struct xkb_server_state *state,
                      struct xkb_events *events,
                      struct xkb_filter *filter,
                      const struct xkb_key *key,
                      enum xkb_key_direction direction)
{
    if (key != filter->key)
        return XKB_FILTER_CONTINUE;

    switch (direction) {
    case XKB_KEY_DOWN:
        if (!xkb_filter_refcount_try_inc(state, filter))
            break;
        /* fallthrough */
    case XKB_KEY_REPEATED:
        return XKB_FILTER_CONSUME;
    default:
        if (--filter->refcnt)
            return XKB_FILTER_CONSUME;
    }

    if (filter->action.type == ACTION_TYPE_CTRL_SET ||
        !(filter->action.ctrls.flags & ACTION_LOCK_NO_UNLOCK)) {
        const enum xkb_action_controls old = state->base.components.controls;

        /*
         * Set: Disable specified controls that were *not* enabled at key press.
         * Lock: Disable specified controls that *were* enabled at key press.
         */
        state->base.components.controls &= ~(enum xkb_action_controls) filter->priv;

        if ((old & CONTROL_STICKY_KEYS) &&
            !(state->base.components.controls & CONTROL_STICKY_KEYS)) {
            /* Sticky keys were disabled: clear all locks and latches */
            clear_all_latches_and_locks(state, events);
        }
    }

    filter->func = NULL;
    return XKB_FILTER_CONSUME;
}

static bool
append_redirect_key_events(struct xkb_server_state *state,
                           struct xkb_events *events,
                           const struct xkb_redirect_key_action *redirect,
                           enum xkb_key_direction direction)
{
    enum xkb_state_component changed = 0;
    const xkb_mod_mask_t mask = redirect->affect_mods;

    /*
     * Reference state: find the last state update in the queue, otherwise
     * use the current state.
     */
    struct xkb_event *event;
    struct state_components last_components = state->base.components;
    darray_foreach_reverse(event, events->queue) {
        if (event->type == XKB_EVENT_TYPE_STATE_COMPONENTS) {
            last_components = event->components.components;
            break;
        }
    }

    if (mask) {
        struct state_components new = last_components;
        new.base_mods = (new.base_mods & ~mask) | redirect->mods;
        new.latched_mods = (new.latched_mods & ~mask) | redirect->mods;
        new.locked_mods = (new.locked_mods & ~mask) | redirect->mods;
        new.mods = (new.mods & ~mask) | redirect->mods;

        changed = get_state_component_changes(&last_components, &new);
        if (changed) {
            darray_append(events->queue, (struct xkb_event) {
                .ctx = events->ctx, /* borrowed from events */
                .type = XKB_EVENT_TYPE_STATE_COMPONENTS,
                .components = {
                    .components = new,
                    .changed = changed
                }
            });
            /*
             * Commit the temporary modifiers change before the key event
             * it was computed for: consumers must observe the key event
             * under the *redirected* modifiers.
             */
            darray_append(events->queue, (struct xkb_event) {
                .ctx = events->ctx, /* borrowed from events */
                .type = XKB_EVENT_TYPE_FRAME,
            });
        }
    }

    darray_append(events->queue, (struct xkb_event) {
        .ctx = events->ctx, /* borrowed from events */
        .type = XKB_EVENT_TYPE_KEY,
        .key = {
            .keycode = redirect->keycode,
            .direction = direction
        }
    });

    if (mask && changed) {
        /* Restore state */
        darray_append(events->queue, (struct xkb_event) {
            .ctx = events->ctx, /* borrowed from events */
            .type = XKB_EVENT_TYPE_STATE_COMPONENTS,
            .components = {
                .components = last_components,
                .changed = changed
            }
        });
    }

    state->flags &= ~STATE_REQUIRE_KEY_EVENT;
    return true;
}

static void
xkb_filter_redirect_key_new(struct xkb_server_state *state,
                            struct xkb_events *events,
                            struct xkb_filter *filter)
{
    /* Action effectual only with the xkb_machine API and a valid keycode */
    if (!events || filter->action.redirect.keycode == XKB_KEYCODE_INVALID) {
        filter->func = NULL;
        return;
    }
    append_redirect_key_events(state, events, &filter->action.redirect,
                               XKB_KEY_DOWN);
}

static bool
xkb_filter_redirect_key_func(struct xkb_server_state *state,
                             struct xkb_events *events,
                             struct xkb_filter *filter,
                             const struct xkb_key *key,
                             enum xkb_key_direction direction)
{
    if (key != filter->key)
        return XKB_FILTER_CONTINUE;

    if (direction == XKB_KEY_UP) {
        append_redirect_key_events(state, events,
                                   &filter->action.redirect, XKB_KEY_UP);
        filter->func = NULL;
        return XKB_FILTER_CONSUME;
     } else if (direction == XKB_KEY_DOWN) {
        const union xkb_action *actions = NULL;
        const xkb_action_count_t count =
            xkb_key_get_actions(&state->base, key, &actions);

        for (xkb_action_count_t a = 0; a < count; a++) {
            if (actions[a].type == ACTION_TYPE_REDIRECT_KEY &&
                actions[a].redirect.keycode != filter->action.redirect.keycode) {
                    /* One action redirects to a different key: release first */
                    append_redirect_key_events(state, events,
                                               &filter->action.redirect,
                                               XKB_KEY_UP);
                filter->func = NULL;
                return XKB_FILTER_CONTINUE;
            }
        }
    }

    append_redirect_key_events(state, events, &filter->action.redirect,
                               direction);
    return XKB_FILTER_CONSUME;
}

static const struct {
    void (*new)(struct xkb_server_state *state,
                struct xkb_events *events,
                struct xkb_filter *filter);
    bool (*func)(struct xkb_server_state *state,
                 struct xkb_events *events,
                 struct xkb_filter *filter,
                 const struct xkb_key *key, enum xkb_key_direction direction);
} filter_action_funcs[_ACTION_TYPE_NUM_ENTRIES] = {
    [ACTION_TYPE_MOD_SET]     = { xkb_filter_mod_set_new,
                                  xkb_filter_mod_set_func },
    [ACTION_TYPE_MOD_LATCH]   = { xkb_filter_mod_latch_new,
                                  xkb_filter_mod_latch_func },
    [ACTION_TYPE_MOD_LOCK]    = { xkb_filter_mod_lock_new,
                                  xkb_filter_mod_lock_func },
    [ACTION_TYPE_GROUP_SET]   = { xkb_filter_group_set_new,
                                  xkb_filter_group_set_func },
    [ACTION_TYPE_GROUP_LATCH] = { xkb_filter_group_latch_new,
                                  xkb_filter_group_latch_func },
    [ACTION_TYPE_GROUP_LOCK]  = { xkb_filter_group_lock_new,
                                  xkb_filter_group_lock_func },
    [ACTION_TYPE_PTR_MOVE]    = { xkb_filter_pointer_move_new,
                                  xkb_filter_pointer_move_func },
    [ACTION_TYPE_PTR_BUTTON]  = { xkb_filter_pointer_button_new,
                                  xkb_filter_pointer_button_func },
    [ACTION_TYPE_PTR_LOCK]    = { xkb_filter_pointer_lock_button_new,
                                  xkb_filter_pointer_lock_button_func },
    [ACTION_TYPE_PTR_DEFAULT] = { xkb_filter_pointer_set_default_button_new,
                                  xkb_filter_pointer_set_default_button_func },
    [ACTION_TYPE_TERMINATE]   = { xkb_filter_terminate_server_new,
                                  xkb_filter_terminate_server_func },
    [ACTION_TYPE_SWITCH_VT]   = { xkb_filter_switch_virtual_console_new,
                                  xkb_filter_switch_virtual_console_func },
    [ACTION_TYPE_CTRL_SET]    = { xkb_filter_ctrls_new,
                                  xkb_filter_ctrls_func },
    [ACTION_TYPE_CTRL_LOCK]   = { xkb_filter_ctrls_new,
                                  xkb_filter_ctrls_func },
    [ACTION_TYPE_REDIRECT_KEY] = { xkb_filter_redirect_key_new,
                                   xkb_filter_redirect_key_func },
};

enum xkb_status
xkb_filter_saturate_all(struct xkb_state * restrict base_state,
                        size_t * restrict count)
{
    if (base_state->mode <= SERVER_COMPANION)
        return XKB_ERROR_INVALID;

    struct xkb_server_state *state = (struct xkb_server_state *)base_state;
    struct xkb_filter *filter;
    *count = 0;
    darray_foreach(filter, state->filters) {
        if (!filter->func)
            continue;

        filter->refcnt = (__typeof__(filter->refcnt))-1;
        (*count)++;
    }

    return XKB_SUCCESS;
}

/**
 * Applies any relevant filters to the key, first from the list of filters
 * that are currently active, then if no filter has claimed the key, possibly
 * apply a new filter from the key action.
 */
static void
xkb_filter_apply_all(struct xkb_server_state *state,
                     struct xkb_events *events,
                     const struct xkb_key *key,
                     enum xkb_key_direction direction)
{
    /* First run through all the currently active filters and see if any of
     * them have consumed this event. */
    bool consumed = false;
    struct xkb_filter *filter;
    darray_foreach(filter, state->filters) {
        if (!filter->func)
            continue;

        if (filter->func(state, events, filter, key, direction) == XKB_FILTER_CONSUME)
            consumed = true;
    }
    if (consumed || direction == XKB_KEY_UP)
        return;

    /* No filter consumed this event, so proceed with the key actions */
    const union xkb_action *actions = NULL;
    xkb_action_count_t count = xkb_key_get_actions(&state->base, key,
                                                         &actions);

    for (struct {
            xkb_action_count_t count;
            const union xkb_action *actions;
         } next = {0};
         count;
         count = next.count, next.count = 0, actions = next.actions
    ) {
        /*
         * Process actions sequentially.
         *
         * NOTE: We rely on the parser to disallow multiple modifier or group
         * actions (see `CheckMultipleActionsCategories`). Allowing multiple
         * such actions requires a refactor of the state handling.
         */
        for (xkb_action_count_t k = 0; k < count; k++) {
            /*
             * It's possible for the keymap to set action->type explicitly, like
             * so:
             *     interpret XF86_Next_VMode {
             *         action = Private(type=0x86, data="+VMode");
             *     };
             * We don't handle those.
             */
            if (actions[k].type >= _ACTION_TYPE_NUM_ENTRIES)
                continue;

            /* Go to next action if no corresponding action handler */
            if (!filter_action_funcs[actions[k].type].new)
                continue;

            /* Add a new filter and run the corresponding initial action */
            filter = xkb_filter_new(state);
            filter->key = key;
            filter->action = actions[k];

            switch (filter->action.type) {
            case ACTION_TYPE_MOD_SET:
                if (state->base.components.controls & CONTROL_STICKY_KEYS) {
                    /* Convert modifier set action to a latch */
                    filter->action.type = ACTION_TYPE_MOD_LATCH;
                    if (state->a11y_flags & XKB_A11Y_STICKY_KEYS_LATCH_TO_LOCK) {
                        filter->action.mods.flags |= ACTION_LATCH_TO_LOCK;
                    }
                }
                /* fallthrough */
            case ACTION_TYPE_MOD_LATCH:
            case ACTION_TYPE_MOD_LOCK: {
                static const enum xkb_action_flags unlock_mods_on_press
                    = ACTION_LOCK_CLEAR     /* SetMods & LatchMods: can unlock */
                    | ACTION_LOCK_NO_UNLOCK /* LockMods: cannot unlock */
                    | ACTION_EXPLICIT_UNLOCK_ON_PRESS;
                if ((state->flags & STATE_UNLOCK_MODS_ON_PRESS) &&
                    /*
                     * Ensure that the action can actually unlock and has
                     * no *explicit* `unlockOnPress` parameter.
                     */
                    (filter->action.mods.flags & unlock_mods_on_press) ==
                    (filter->action.type == ACTION_TYPE_MOD_LOCK
                        ? 0 : ACTION_LOCK_CLEAR))
                {
                    filter->action.mods.flags |= ACTION_UNLOCK_ON_PRESS;
                }
                break;
            }
            case ACTION_TYPE_GROUP_SET:
                if (state->base.components.controls & CONTROL_STICKY_KEYS) {
                    /* Convert group set action to a latch */
                    filter->action.type = ACTION_TYPE_GROUP_LATCH;
                    if (state->a11y_flags & XKB_A11Y_STICKY_KEYS_LATCH_TO_LOCK) {
                        filter->action.group.flags |= ACTION_LATCH_TO_LOCK;
                    }
                }
                break;
            case ACTION_TYPE_GROUP_LOCK:
                if ((filter->action.group.flags &
                     ACTION_AUTO_GROUP_LOCK_ON_MODIFIER_RELEASE) &&
                    (state->flags &
                     STATE_FIX_LAYOUT_SWITCH_ON_MODIFIER_KEY) &&
                    /*
                     * FIXME: sticky keys may leave an unexpected modifier
                     * from the level 0 latched, so disable for now.
                     */
                    !(state->base.components.controls & CONTROL_STICKY_KEYS))
                {
                    filter->action.group.flags |= ACTION_LOCK_ON_RELEASE;
                    /* Add base level action */
                    next.count = xkb_keymap_key_get_actions_by_level(
                        state->base.keymap, key, state->base.components.group,
                        0, &next.actions
                    );
                    assert(next.count == 1);
                }
                break;
            case ACTION_TYPE_PTR_MOVE:
            case ACTION_TYPE_PTR_BUTTON:
            case ACTION_TYPE_PTR_LOCK:
            case ACTION_TYPE_PTR_DEFAULT:
                if (!(state->base.components.controls & CONTROL_MOUSE_KEYS)) {
                    /* Convert pointer actions to NoAction */
                    assert(!filter_action_funcs[ACTION_TYPE_NONE].new);
                    filter->func = NULL;
                    continue;
                }
                break;
            case ACTION_TYPE_REDIRECT_KEY:
                // FIXME: this is not efficient to resolve mods here each time
                filter->action.redirect.affect_mods = mod_mask_get_effective(
                    state->base.keymap, filter->action.redirect.affect_mods
                );
                filter->action.redirect.mods = mod_mask_get_effective(
                    state->base.keymap, filter->action.redirect.mods
                );
                break;
            default: ;
            }
            filter->func = filter_action_funcs[filter->action.type].func;
            filter_action_funcs[filter->action.type].new(state, events, filter);
        }
    }
}

static void
xkb_state_update_derived(struct xkb_state *state);

static inline void
xkb_state_init(struct xkb_state * restrict state,
               struct xkb_keymap * restrict keymap,
               enum xkb_state_mode_internal mode)
{
    state->mode = mode;
    state->refcnt = 1;
    state->keymap = xkb_keymap_ref(keymap);
    state->out_of_range_group.mode = XKB_LAYOUT_OUT_OF_RANGE_WRAP;

    /* Ensure that derived state is correctly initialized */
    xkb_state_update_derived(state);
}

static inline void
xkb_client_state_init(struct xkb_client_state * restrict state,
                      struct xkb_keymap * restrict keymap,
                      enum xkb_state_mode_internal mode)
{
    xkb_state_init(&state->base, keymap, mode);
}

static inline void
xkb_server_state_init(struct xkb_server_state * restrict state,
                      struct xkb_keymap * restrict keymap,
                      enum xkb_state_mode_internal mode,
                      enum xkb_a11y_flags a11y_affect,
                      enum xkb_a11y_flags a11y_flags)
{
    xkb_state_init(&state->base, keymap, mode);

    state->a11y_flags = a11y_flags;
    if (keymap->format != XKB_KEYMAP_FORMAT_TEXT_V1 &&
        !(a11y_affect & XKB_A11Y_LATCH_SIMULTANEOUS_KEYS)) {
             /* Keymap v2+: enable extension to XKB if not manually disabled */
             state->a11y_flags |= XKB_A11Y_LATCH_SIMULTANEOUS_KEYS;
    }
}

struct xkb_state *
xkb_state_new(struct xkb_keymap *keymap)
{
    struct xkb_server_state * const state = calloc(1, sizeof(*state));
    if (!state) {
        log_err_func1(keymap->ctx, XKB_ERROR_ALLOCATION_FAILURE_,
                      "Could not allocate a state object.\n");
        return NULL;
    }

    xkb_server_state_init(state, keymap, LEGACY_MIXED_STATE, 0, 0);

    return (struct xkb_state *)state;
}

struct xkb_state *
xkb_state_new_client(struct xkb_keymap * restrict keymap,
                     const struct xkb_state_client_config * restrict config,
                     enum xkb_status * restrict status)
{
    /* Check ABI compatibility */
    if (config) {
        if (status)
            *status = XKB_ERROR_ABI_FORWARD_COMPAT;
        xkb_log_abi_error(keymap->ctx, __func__, XKB_ERROR_ABI_FORWARD_COMPAT);
        return NULL;
    }

    struct xkb_client_state * const state = calloc(1, sizeof(*state));
    if (!state) {
        log_err_func1(keymap->ctx, XKB_ERROR_ALLOCATION_FAILURE_,
                      "Could not allocate a state object.\n");
        if (status)
            *status = XKB_ERROR_ALLOCATION_FAILURE;
        return NULL;
    }

    xkb_client_state_init(state, keymap, CLIENT_STATE);
    if (status)
        *status = XKB_SUCCESS;
    return (struct xkb_state *)state;
}

struct xkb_state *
xkb_state_new_server(struct xkb_keymap * restrict keymap,
                     const struct xkb_state_server_config * restrict config,
                     enum xkb_status * restrict status)
{
    /* Check ABI compatibility */
    if (config) {
        if (status)
            *status = XKB_ERROR_ABI_FORWARD_COMPAT;
        xkb_log_abi_error(keymap->ctx, __func__, XKB_ERROR_ABI_FORWARD_COMPAT);
        return NULL;
    }

    struct xkb_server_state * const state = calloc(1, sizeof(*state));
    if (!state) {
        log_err_func1(keymap->ctx, XKB_ERROR_ALLOCATION_FAILURE_,
                      "Could not allocate a state object.\n");
        if (status)
            *status = XKB_ERROR_ALLOCATION_FAILURE;
        return NULL;
    }

    xkb_server_state_init(state, keymap, LEGACY_SERVER_STATE, 0, 0);
    if (status)
        *status = XKB_SUCCESS;
    return (struct xkb_state *)state;
}

#if !defined(_MSC_VER) || defined(__clang__)
/* C11 §6.3.1.1: an unsigned int bit-field narrower than int promotes to int */
#define PROMOTED_REFCNT int
#else
/* MSVC does not follow the standard 😓 */
#define PROMOTED_REFCNT unsigned int
#endif
static_assert(HAS_TYPE(((struct xkb_state*)0)->refcnt + 1, PROMOTED_REFCNT),
              "Unexpected bit-field promotion");
#undef PROMOTED_REFCNT
static_assert(XKB_STATE_REFCOUNT_BITS < 63, "Compute STATE_REFCOUNT_MAX");
#define STATE_REFCOUNT_MAX \
    ((int) ((INT64_C(1) << XKB_STATE_REFCOUNT_BITS) - 1))

struct xkb_state *
xkb_state_ref(struct xkb_state *state)
{
    assert(state->refcnt);
    if (state->refcnt < STATE_REFCOUNT_MAX) {
        state->refcnt++;
        if (state->refcnt == STATE_REFCOUNT_MAX) {
            log_err_func1(state->keymap->ctx,
                          XKB_ERROR_SATURATED_REFERENCE_COUNTER,
                          "Saturated reference counter; "
                          "xkb_state object will not be freed\n");
        }
    }
    return state;
}

unsigned int
xkb_state_get_refcnt(struct xkb_state *state)
{
    return state->refcnt;
}

void
xkb_state_set_refcnt(struct xkb_state *state, unsigned int refcnt)
{
    assert(refcnt);
    state->refcnt = refcnt;
}

void
xkb_state_reset(struct xkb_state *base_state)
{
    memset(&base_state->components, 0, sizeof(base_state->components));

    if (base_state->mode < LEGACY_MIXED_STATE) {
        static_assert(sizeof(*base_state) == sizeof(struct xkb_client_state),
                      "Not a mere wrapper");
        /* Nothing else to reset */
    } else {
        struct xkb_server_state *state = (struct xkb_server_state *)base_state;
        const struct xkb_server_state prev = *state;
        memset(state, 0, sizeof(*state));

        state->base = prev.base;
        state->a11y_flags = prev.a11y_flags;
        state->filters = prev.filters;
        darray_size(state->filters) = 0;
    }
}

static inline void
xkb_state_destroy(struct xkb_state *state)
{
    xkb_keymap_unref(state->keymap);
    if (state->mode > SERVER_COMPANION)
        darray_free(((struct xkb_server_state *)state)->filters);
}

void
xkb_state_unref(struct xkb_state *state)
{
    assert(!state || state->refcnt);
    if (!state || state->refcnt == STATE_REFCOUNT_MAX)
        return;
    if (--state->refcnt)
        return;

    xkb_state_destroy(state);

    switch (state->mode) {
    case CLIENT_STATE:
    case SERVER_COMPANION:
        free((struct xkb_client_state *)state);
        break;
    case LEGACY_MIXED_STATE:
    case LEGACY_SERVER_STATE:
        free((struct xkb_server_state *)state);
        break;
    case SERVER_STATE: /* handled by xkb_machine_unref() */
    default:
        PANIC_UNREACHABLE();
    }
}

struct xkb_keymap *
xkb_state_get_keymap(struct xkb_state *state)
{
    return state->keymap;
}

/**
 * Update the LED state to match the rest of the xkb_state.
 */
static void
xkb_state_led_update_all(struct xkb_state *state)
{
    xkb_led_index_t idx;
    const struct xkb_led *led;

    state->components.leds = 0;

    xkb_leds_enumerate(idx, led, state->keymap) {

        if (led->which_mods != 0 && led->mods.mask != 0) {
            xkb_mod_mask_t mod_mask = 0;
            if (led->which_mods & XKB_STATE_MODS_EFFECTIVE)
                mod_mask |= state->components.mods;
            if (led->which_mods & XKB_STATE_MODS_DEPRESSED)
                mod_mask |= state->components.base_mods;
            if (led->which_mods & XKB_STATE_MODS_LATCHED)
                mod_mask |= state->components.latched_mods;
            if (led->which_mods & XKB_STATE_MODS_LOCKED)
                mod_mask |= state->components.locked_mods;

            if (led->mods.mask & mod_mask) {
                state->components.leds |= (UINT32_C(1) << idx);
                continue;
            }
        }

        if (led->which_groups != 0) {
            if (likely(led->groups) != 0) {
                xkb_layout_mask_t group_mask = 0;
                /* Effective and locked groups have been brought into range */
                assert(state->components.group < XKB_MAX_GROUPS);
                assert(state->components.locked_group >= 0 &&
                       state->components.locked_group < XKB_MAX_GROUPS);
                /* Effective and locked groups are used as mask */
                if (led->which_groups & XKB_STATE_LAYOUT_EFFECTIVE)
                    group_mask |= (UINT32_C(1) << state->components.group);
                if (led->which_groups & XKB_STATE_LAYOUT_LOCKED)
                    group_mask |= (UINT32_C(1) << state->components.locked_group);
                /* Base and latched groups only have to be non-zero */
                if ((led->which_groups & XKB_STATE_LAYOUT_DEPRESSED) &&
                    state->components.base_group != 0)
                    group_mask |= led->groups;
                if ((led->which_groups & XKB_STATE_LAYOUT_LATCHED) &&
                    state->components.latched_group != 0)
                    group_mask |= led->groups;

                if (led->groups & group_mask) {
                    state->components.leds |= (UINT32_C(1) << idx);
                    continue;
                }
            } else {
                /* Special case for Base and latched groups */
                if (((led->which_groups & XKB_STATE_LAYOUT_DEPRESSED) &&
                     state->components.base_group == 0) ||
                    ((led->which_groups & XKB_STATE_LAYOUT_LATCHED) &&
                     state->components.latched_group == 0)) {
                    state->components.leds |= (UINT32_C(1) << idx);
                    continue;
                }
            }
        }

        if (led->ctrls & state->components.controls) {
            state->components.leds |= (UINT32_C(1) << idx);
            continue;
        }
    }
}

/**
 * Calculates the derived state (effective mods/group and LEDs) from an
 * up-to-date xkb_state.
 */
static void
xkb_state_update_derived(struct xkb_state *state)
{
    xkb_layout_index_t wrapped;

    state->components.mods = (state->components.base_mods |
                              state->components.latched_mods |
                              state->components.locked_mods);

    /* Lock group must be adjusted, but not base nor latched groups */
    wrapped = XkbWrapGroupIntoRange(state->components.locked_group,
                                    state->keymap->num_groups,
                                    state->out_of_range_group.mode,
                                    state->out_of_range_group.redirect_group);
    static_assert(XKB_MAX_GROUPS < INT32_MAX, "Max groups don't fit");
    state->components.locked_group =
        (int32_t) (wrapped == XKB_LAYOUT_INVALID ? 0 : wrapped);

    /* Effective group must be adjusted */
    wrapped = XkbWrapGroupIntoRange(state->components.base_group +
                                    state->components.latched_group +
                                    state->components.locked_group,
                                    state->keymap->num_groups,
                                    state->out_of_range_group.mode,
                                    state->out_of_range_group.redirect_group);
    state->components.group =
        (wrapped == XKB_LAYOUT_INVALID ? 0 : wrapped);

    xkb_state_led_update_all(state);
}

static void
state_update_enabled_controls(struct xkb_server_state *state,
                              enum xkb_keyboard_control_flags affect_controls,
                              enum xkb_keyboard_control_flags controls,
                              struct xkb_events *events)
{
    const bool had_sticky_keys = state->base.components.controls
                               & CONTROL_STICKY_KEYS;

    /*
     * Enable using the public API with all the Control values, except
     * the internal ones, if any.
     */
    affect_controls =
        ( affect_controls
        & (enum xkb_keyboard_control_flags)CONTROL_ALL_BOOLEAN );
    state->base.components.controls &=
        (enum xkb_action_controls)~affect_controls;
    state->base.components.controls |=
        (enum xkb_action_controls)(controls & affect_controls);

    if (had_sticky_keys &&
        !(state->base.components.controls & CONTROL_STICKY_KEYS)) {
        /* Sticky keys were disabled: clear all locks and latches */
        clear_all_latches_and_locks(state, events);
    }

    xkb_state_update_derived(&state->base);
}

#define log_unsupported_state_api(func, state)                     \
    log_err((state)->keymap->ctx, XKB_ERROR_UNSUPPORTED_STATE_API_,\
            "%s: Unsupported for an xkb_state created with %s()\n",\
            (func), xkb_state_mode_to_constructor((state)->mode))

/**
 * Given a particular key event, updates the state structure to reflect the
 * new modifiers.
 */
enum xkb_state_component
xkb_state_update_key(struct xkb_state *base_state, xkb_keycode_t kc,
                     enum xkb_key_direction direction)
{
    /* Guard against client-only state */
    if (base_state->mode <= SERVER_COMPANION) {
        log_unsupported_state_api(__func__, base_state);
        assert(!"unsupported state API");
        return 0;
    }

    struct xkb_server_state * const state =
        (struct xkb_server_state *)base_state;

    const struct xkb_key* const key = XkbKey(state->base.keymap, kc);
    /* Ignore unknown key and repeat state for non-repeating key */
    if (!key || (direction == XKB_KEY_REPEATED && !key->repeats))
        return 0;

    if (direction == XKB_KEY_DOWN &&
        (state->base.components.controls & XKB_KEYBOARD_CONTROL_A11Y_STICKY_KEYS) &&
        (state->a11y_flags & XKB_A11Y_STICKY_KEYS_NO_SIMULTANEOUS_KEYS) &&
        state->base.components.base_mods) {
        /* Deactivate sticky keys if a modifier was already held down*/
        state_update_enabled_controls(state,
                                      XKB_KEYBOARD_CONTROL_A11Y_STICKY_KEYS,
                                      0, NULL);
    }

    const struct state_components prev_components = state->base.components;

    state->set_mods = 0;
    state->clear_mods = 0;

    xkb_filter_apply_all(state, NULL, key, direction);

    xkb_mod_index_t i;
    xkb_mod_mask_t bit;
    for (i = 0, bit = 1; state->set_mods; i++, bit <<= 1) {
        if (state->set_mods & bit) {
            state->mod_key_count[i]++;
            state->base.components.base_mods |= bit;
            state->set_mods &= ~bit;
        }
    }

    for (i = 0, bit = 1; state->clear_mods; i++, bit <<= 1) {
        if (state->clear_mods & bit) {
            state->mod_key_count[i]--;
            if (state->mod_key_count[i] <= 0) {
                state->base.components.base_mods &= ~bit;
                state->mod_key_count[i] = 0;
            }
            state->clear_mods &= ~bit;
        }
    }

    xkb_state_update_derived(&state->base);

    return get_state_component_changes(&prev_components, &state->base.components);
}

/* We need fake keys for `update_latch_modifiers` and `update_latch_group`.
 * These keys must have at least one level in order to break latches. We need 2
 * keys with specific actions in order to update group/mod latches without
 * affecting each other. */
static struct xkb_key_type_entry synthetic_key_level_entry = { 0 };
static struct xkb_key_type synthetic_key_type = {
     .num_entries = 1,
     .num_levels = 1,
     .entries = &synthetic_key_level_entry
};
static const struct xkb_key synthetic_key = { 0 };

/* Transcription from xserver: XkbLatchModifiers */
static void
update_latch_modifiers(struct xkb_server_state *state,
                       struct xkb_events *events,
                       xkb_mod_mask_t mask, xkb_mod_mask_t latches)
{
    /* Clear affected latched modifiers */
    const xkb_mod_mask_t clear = mask & ~latches;
    state->base.components.latched_mods &= ~clear;

    /* Clear any pending latch to locks using ad hoc action:
     * only affect corresponding modifier latches and no group latch. */
    struct xkb_level synthetic_key_level_break_mod_latch = {
        .num_syms = 0,
        .num_actions = 1,
        .upper = XKB_KEY_NoSymbol,
        .s.sym = XKB_KEY_NoSymbol,
        .a.action.internal = {
            .type = ACTION_TYPE_INTERNAL,
            .flags = INTERNAL_BREAKS_MOD_LATCH,
            .clear_latched_mods = clear
        }
    };
    struct xkb_group synthetic_key_group_break_mod_latch = {
        .type = &synthetic_key_type,
        .levels = &synthetic_key_level_break_mod_latch
    };
    const struct xkb_key synthetic_key_break_mod_latch = {
        .num_groups = 1,
        .groups = &synthetic_key_group_break_mod_latch
    };
    xkb_filter_apply_all(state, events,
                         &synthetic_key_break_mod_latch, XKB_KEY_DOWN);

    /* Finally set the latched mods by simulate tapping a key with the
     * corresponding action */
    const struct xkb_key* const key = &synthetic_key;
    const union xkb_action latch_mods = {
        .mods = {
            .type = ACTION_TYPE_MOD_LATCH,
            .mods = { .mask = mask & latches },
            .flags = 0,
        },
    };
    struct xkb_filter* const filter = xkb_filter_new(state);
    filter->key = key;
    filter->func = xkb_filter_mod_latch_func;
    filter->action = latch_mods;
    xkb_filter_mod_latch_new(state, events, filter);
    /* We added the filter manually, so only fire “up” event */
    xkb_filter_mod_latch_func(state, events, filter, key, XKB_KEY_UP);
}


/**
 * Transcription from xserver: XkbLatchGroup.
 *
 * Note that as of 2026-12-16, xserver’s XkbLatchGroup
 * (main, ca89ca435736bf33fed19ea31e21e4c3c21d9d91)
 * does _not_ break latches, contrary to this function.
 *
 * This function is not trivial and deserves detailing its steps:
 * 1. A synthetic key is built with a special action that breaks
 *    only _group_ latches.
 * 2. The key is used to generate a synthetic key-down event that
 *    results in all _group_ latches being broken. While the key
 *    event itself is not emitted, its effects are gathered in @p events.
 * 3. No corresponding key-up event is generated: it is unnecessary
 *    since the down event was not emitted either.
 * 4. A new synthetic key is built with a latch action corresponding
 *    to the target latched group.
 * 5. Its filter is initialized in _isolation_ to the other filters
 *    (i.e. an isolated key-down event). The base layout is temporarily
 *    modified, as per the usual LatchGroup() specification on first key
 *    press.
 * 6. The filter is run immediately with a synthetic key-up event:
 *    the base layout is set to its previous value and the latch state
 *    is finally reached: the latched group is set to @p group.
 */
static void
update_latch_group(struct xkb_server_state *state,
                   struct xkb_events *events, int32_t group)
{
    /* Clear any pending latch to locks. */
    static struct xkb_level synthetic_key_level_break_group_latch = {
        .num_syms = 0,
        .num_actions = 1,
        .upper = XKB_KEY_NoSymbol,
        .s.sym = XKB_KEY_NoSymbol,
        .a.action.internal = {
            .type = ACTION_TYPE_INTERNAL,
            .flags = INTERNAL_BREAKS_GROUP_LATCH,
            .clear_latched_mods = 0
        }
    };
    static struct xkb_group synthetic_key_group_break_group_latch = {
        .type = &synthetic_key_type,
        .levels = &synthetic_key_level_break_group_latch
    };
    static const struct xkb_key synthetic_key_break_group_latch = {
        .num_groups = 1,
        .groups = &synthetic_key_group_break_group_latch
    };
    xkb_filter_apply_all(state, events,
                         &synthetic_key_break_group_latch, XKB_KEY_DOWN);
    assert(state->base.components.latched_group == 0); /* broken latches */
    #ifndef NDEBUG
    if (events && events->next < darray_size(events->queue)) {
        /* No event of the synthetic key */
        const struct xkb_event *event;
        darray_foreach(event, events->queue) {
            assert(event->type != XKB_EVENT_TYPE_KEY ||
                   event->key.keycode != synthetic_key.keycode);
        }
    }
    #endif

    /* Simulate tapping a key with a group latch action, but in isolation: i.e.
     * without affecting the other filters. */
    const struct xkb_key* const key = &synthetic_key;
    const union xkb_action latch_group = {
        .group = {
            .type = ACTION_TYPE_GROUP_LATCH,
            /*
             * Do not use ACTION_ABSOLUTE_SWITCH here, otherwise the resulting
             * latched group will depends on the current base group; see the
             * LatchGroup() specification or how group_latch_priv::group_delta
             * is computed in xkb_filter_group_latch_new().
             */
            .flags = 0,
            .group = group,
        },
    };
    struct xkb_filter* const filter = xkb_filter_new(state);
    filter->key = key;
    filter->func = xkb_filter_group_latch_func;
    filter->action = latch_group;
    xkb_filter_group_latch_new(state, events, filter);
    /* We added the filter manually, so only fire “up” event */
    xkb_filter_group_latch_func(state, events, filter, key, XKB_KEY_UP);
}

/**
 * Compute the resolved effective mask of an arbitrary input.
 *
 * Contrary to `mod_mask_get_effective`, it resolves only modifiers not present
 * in the canonical mask, so that it enables `xkb_state_serialize_mods` to
 * round trip via `xkb_state_update_mask`.
 */
static inline xkb_mod_mask_t
resolve_to_canonical_mods(struct xkb_keymap *keymap, xkb_mod_mask_t mods)
{
    return
        /*
         * Keep canonical modifier mask.
         * It contains either real modifiers or canonical virtual modifiers.
         */
        (mods & keymap->canonical_state_mask) |
        /* Resolve other modifiers */
        mod_mask_get_effective(keymap,
                               mods & ~keymap->canonical_state_mask);
}

static void
state_update_latched_locked(
    struct xkb_server_state * restrict state,
    const struct xkb_state_components_update * restrict update,
    struct xkb_events * restrict events
)
{
    /* Update locks */
    const xkb_mod_mask_t affect_locked_mods =
        resolve_to_canonical_mods(state->base.keymap, update->affect_locked_mods);
    if ((update->components & XKB_STATE_MODS_LOCKED) &&
        affect_locked_mods) {
        const xkb_mod_mask_t locked_mods =
            resolve_to_canonical_mods(state->base.keymap, update->locked_mods);
        state->base.components.locked_mods &= ~affect_locked_mods;
        state->base.components.locked_mods |= locked_mods & affect_locked_mods;
    }
    if (update->components & XKB_STATE_LAYOUT_LOCKED) {
        state->base.components.locked_group = update->locked_layout;
    }

    /* Update latches */
    const xkb_mod_mask_t affect_latched_mods =
        resolve_to_canonical_mods(state->base.keymap, update->affect_latched_mods);
    if ((update->components & XKB_STATE_MODS_LATCHED) &&
        affect_latched_mods) {
        const xkb_mod_mask_t latched_mods =
            resolve_to_canonical_mods(state->base.keymap, update->latched_mods);
        update_latch_modifiers(state, events, affect_latched_mods, latched_mods);
    }
    if (update->components & XKB_STATE_LAYOUT_LATCHED) {
        update_latch_group(state, events, update->latched_layout);
    }
}

enum xkb_state_component
xkb_state_update_latched_locked(struct xkb_state *base_state,
                                xkb_mod_mask_t affect_latched_mods,
                                xkb_mod_mask_t latched_mods,
                                bool affect_latched_layout,
                                int32_t latched_layout,
                                xkb_mod_mask_t affect_locked_mods,
                                xkb_mod_mask_t locked_mods,
                                bool affect_locked_layout,
                                int32_t locked_layout)
{
    /* Guard against client-only state */
    if (base_state->mode <= SERVER_COMPANION) {
        log_unsupported_state_api(__func__, base_state);
        assert(!"unsupported state API");
        return 0;
    }

    struct xkb_server_state * const state =
        (struct xkb_server_state *)base_state;

    const struct state_components previous_components = state->base.components;
    const enum xkb_state_component components
        = ((affect_latched_mods || latched_mods) ? XKB_STATE_MODS_LATCHED : 0)
        | ((affect_locked_mods || locked_mods) ? XKB_STATE_MODS_LOCKED : 0)
        | (affect_latched_layout ? XKB_STATE_LAYOUT_LATCHED : 0)
        | (affect_locked_layout ? XKB_STATE_LAYOUT_LOCKED : 0);
    const struct xkb_state_components_update update = {
        .size = sizeof(update),
        .components = components,
        .affect_latched_mods = affect_latched_mods,
        .latched_mods = latched_mods,
        .latched_layout = latched_layout,
        .affect_locked_mods = affect_locked_mods,
        .locked_mods = locked_mods,
        .locked_layout = locked_layout
    };
    state_update_latched_locked(state, &update, NULL);
    xkb_state_update_derived(&state->base);
    return get_state_component_changes(&previous_components,
                                       &state->base.components);
}

static inline void
clear_all_latches_and_locks(struct xkb_server_state *state,
                            struct xkb_events *events)
{
    static const enum xkb_state_component components
        = XKB_STATE_MODS_LATCHED | XKB_STATE_MODS_LOCKED
        | XKB_STATE_LAYOUT_LATCHED | XKB_STATE_LAYOUT_LOCKED;
    const struct xkb_state_components_update update = {
        .size = sizeof(update),
        .components = components,
        .affect_latched_mods = (xkb_mod_mask_t)XKB_MOD_ALL,
        .latched_mods = 0,
        .latched_layout = 0,
        .affect_locked_mods = (xkb_mod_mask_t)XKB_MOD_ALL,
        .locked_mods = 0,
        .locked_layout = 0
    };
    state_update_latched_locked(state, &update, events);
}

/** Check ABI compatibility */
// NOLINTBEGIN(bugprone-assignment-in-selection-statement)
static enum xkb_status
check_state_update_abi_(struct xkb_context * restrict ctx,
                        const char * restrict func,
                        const struct xkb_synthetic_update * restrict update)
{
    enum xkb_status status = XKB_SUCCESS;
    if ((status = xkb_check_state_abi(update)) ||
        (update->reserved0 != 0 &&
         (status = XKB_ERROR_ABI_FORWARD_COMPAT)) ||
        (update->components &&
         (status = xkb_check_state_abi(update->components)))) {
        xkb_log_abi_error(ctx, func, status);
    }
    return status;
}
// NOLINTEND(bugprone-assignment-in-selection-statement)

#define check_state_update_abi(ctx, update) \
    check_state_update_abi_(ctx, __func__, update)

enum xkb_status
xkb_state_update_synthetic(struct xkb_state * base_state,
                           const struct xkb_synthetic_update * update,
                           enum xkb_state_component *changed)
{
    /* Guard against client-only state */
    if (base_state->mode <= SERVER_COMPANION) {
        log_unsupported_state_api(__func__, base_state);
        return XKB_ERROR_UNSUPPORTED_STATE_API;
    }

    struct xkb_server_state * const state =
        (struct xkb_server_state *)base_state;

    /* Check ABI compatibility */
    enum xkb_status status = check_state_update_abi(state->base.keymap->ctx,
                                                    update);
    if (status != XKB_SUCCESS)
        return status;

    const struct state_components previous_components = state->base.components;

    // TODO: use a *transaction* mechanism: either the whole update succeeds
    //       or rollback

    if (update->components) {
        const struct xkb_state_components_update * const components =
            update->components;
        /* Update boolean controls first */
        if (components->components & XKB_STATE_CONTROLS_EFFECTIVE) {
            state_update_enabled_controls(state,
                                          components->affect_controls,
                                          components->controls, NULL);
        }

        state_update_latched_locked(state, components, NULL);
    }

    xkb_state_update_derived(&state->base);

    if (changed) {
        *changed = get_state_component_changes(&previous_components,
                                               &state->base.components);
    }
    return XKB_SUCCESS;
}

static enum xkb_status
state_update_layout_out_of_range_policy(
    struct xkb_server_state *state, const char *func,
    const struct xkb_layout_out_of_range_policy *policy
)
{
    if (xkb_feature_supported(XKB_FEATURE_ENUM_LAYOUT_OUT_OF_RANGE_MODE,
                              policy->mode)) {
        if (policy->mode == XKB_LAYOUT_OUT_OF_RANGE_REDIRECT) {
            if (policy->redirect < state->base.keymap->num_groups) {
                state->base.out_of_range_group.redirect_group =
                    policy->redirect;
            } else {
                log_err(state->base.keymap->ctx,
                        XKB_ERROR_OUT_OF_KEYMAP_RANGE_LAYOUT_,
                        "%s: Unsupported layout index %"PRIu32" > %"PRIu32"\n",
                        func, policy->redirect + 1,
                        state->base.keymap->num_groups);
                return XKB_ERROR_OUT_OF_KEYMAP_RANGE_LAYOUT;
            }
        }
        state->base.out_of_range_group.mode = policy->mode;
        xkb_state_update_derived(&state->base);
        return XKB_SUCCESS;
    } else {
        log_err(state->base.keymap->ctx,
                XKB_ERROR_UNSUPPORTED_LAYOUT_OUT_OF_RANGE_MODE_,
                "%s: Unsupported layout out-of-range mode: %d\n",
                func, policy->mode);
        return XKB_ERROR_UNSUPPORTED_LAYOUT_OUT_OF_RANGE_MODE;
    }
}

/**
 * Updates the state from a set of explicit masks as gained from
 * xkb_state_serialize_mods and xkb_state_serialize_groups.  As noted in the
 * documentation for these functions in xkbcommon.h, this round-trip is
 * lossy, and should only be used to update a slave state mirroring the
 * master, e.g. in a client/server window system.
 */
enum xkb_state_component
xkb_state_update_mask(struct xkb_state *base_state,
                      xkb_mod_mask_t base_mods,
                      xkb_mod_mask_t latched_mods,
                      xkb_mod_mask_t locked_mods,
                      xkb_layout_index_t base_group,
                      xkb_layout_index_t latched_group,
                      xkb_layout_index_t locked_group)
{
    /* Guard against server-only and server companion state */
    if (base_state->mode != CLIENT_STATE &&
        base_state->mode != LEGACY_MIXED_STATE) {
        log_unsupported_state_api(__func__, base_state);
        assert(!"unsupported state API");
        return 0;
    }

    struct xkb_client_state * const state =
        (struct xkb_client_state *)base_state;

    const struct state_components prev_components = state->base.components;

    /*
     * Make sure the mods are fully resolved - since we get arbitrary
     * input, they might not be.
     *
     * It might seem more reasonable to do this only for components.mods
     * in xkb_state_update_derived(), rather than for each component
     * separately.  That would allow to distinguish between "really"
     * depressed mods (would be in MODS_DEPRESSED) and indirectly
     * depressed to a mapping (would only be in MODS_EFFECTIVE).
     * However, the traditional behavior of xkb_state_update_key() is that
     * if a vmod is depressed, its mappings are depressed with it; so we're
     * expected to do the same here.  Also, LEDs (usually) look if a real
     * mod is locked, not just effective; otherwise it won't be lit.
     */
    state->base.components.base_mods =
        resolve_to_canonical_mods(state->base.keymap, base_mods);
    state->base.components.latched_mods =
        resolve_to_canonical_mods(state->base.keymap, latched_mods);
    state->base.components.locked_mods =
        resolve_to_canonical_mods(state->base.keymap, locked_mods);

    static_assert(XKB_MAX_GROUPS < INT32_MAX, "Max groups don't fit");
    state->base.components.base_group = (int32_t) base_group;
    state->base.components.latched_group = (int32_t) latched_group;
    state->base.components.locked_group = (int32_t) locked_group;

    xkb_state_update_derived(&state->base);

    return get_state_component_changes(&prev_components, &state->base.components);
}

/*
 * https://www.x.org/releases/current/doc/kbproto/xkbproto.html#Interpreting_the_Lock_Modifier
 */
static bool
should_do_caps_transformation(struct xkb_state *state, xkb_keycode_t kc)
{
    return
        xkb_state_mod_index_is_active(state, XKB_MOD_INDEX_CAPS,
                                      XKB_STATE_MODS_EFFECTIVE) > 0 &&
        xkb_state_mod_index_is_consumed(state, kc, XKB_MOD_INDEX_CAPS) == 0;
}

/*
 * https://www.x.org/releases/current/doc/kbproto/xkbproto.html#Interpreting_the_Control_Modifier
 */
static bool
should_do_ctrl_transformation(struct xkb_state *state, xkb_keycode_t kc)
{
    return
        xkb_state_mod_index_is_active(state, XKB_MOD_INDEX_CTRL,
                                      XKB_STATE_MODS_EFFECTIVE) > 0 &&
        xkb_state_mod_index_is_consumed(state, kc, XKB_MOD_INDEX_CTRL) == 0;
}

/**
 * Provides the symbols to use for the given key and state.  Returns the
 * number of symbols pointed to in syms_out.
 */
int
xkb_state_key_get_syms(struct xkb_state *state, xkb_keycode_t kc,
                       const xkb_keysym_t **syms_out)
{
    const xkb_layout_index_t layout = xkb_state_key_get_layout(state, kc);
    if (layout == XKB_LAYOUT_INVALID)
        goto err;

    const xkb_level_index_t level = xkb_state_key_get_level(state, kc, layout);
    if (level == XKB_LEVEL_INVALID)
        goto err;

    const struct xkb_key* const key = XkbKey(state->keymap, kc);

    if (!key)
        goto err;

    const struct xkb_level* const leveli =
        xkb_keymap_key_get_level(state->keymap, key, layout, level);

    if (!leveli)
        goto err;

    const xkb_keysym_count_t num_syms = leveli->num_syms;
    if (num_syms == 0)
        goto err;

    if (should_do_caps_transformation(state, kc)) {
        /* Only simple capitalization rules: keysyms count is unchanged. */
        if (num_syms > 1) {
            *syms_out = (leveli->has_upper)
                      ? leveli->s.syms + num_syms
                      : leveli->s.syms;
        } else {
            *syms_out = &leveli->upper;
        }
    } else {
        *syms_out = (num_syms > 1)
                  ? leveli->s.syms
                  : &leveli->s.sym;
    }
    return (int) num_syms;

err:
    *syms_out = NULL;
    return 0;
}

/*
 * Verbatim from `libX11:src/xkb/XKBBind.c`.
 *
 * The basic transformations are defined in “[Interpreting the Control Modifier]”.
 * They correspond to the [caret notation], which maps the characters
 * `@ABC...XYZ[\]^_` by masking them with `0x1f`. Note that there is no
 * transformation for `?`, although `^?` is defined in the [caret notation].
 *
 * For convenience, the range ```abc...xyz{|}~`` and the space character ` `
 * are processed the same way. This allow to produce control characters without
 * requiring the use of the `Shift` modifier for letters.
 *
 * The transformation of the digits seems to originate from the [VT220 terminal],
 * as a compatibility for non-US keyboards. Indeed, these keyboards may not have
 * the punctuation characters available or in a convenient position. Some mnemonics:
 *
 * - ^2 maps to ^@ because @ is on the key 2 in the US layout.
 * - ^6 maps to ^^ because ^ is on the key 6 in the US layout.
 * - characters 3, 4, 5, 6, and 7 seems to align with the sequence `[\]^_`.
 * - 8 closes the sequence and so maps to the last control character.
 *
 * The `/` transformation seems to be defined for compatibility or convenience.
 *
 * [Interpreting the Control Modifier]: https://www.x.org/releases/current/doc/kbproto/xkbproto.html#Interpreting_the_Control_Modifier
 * [caret notation]: https://en.wikipedia.org/wiki/Caret_notation
 * [VT220 terminal]: https://vt100.net/docs/vt220-rm/chapter3.html#T3-5
 */
static char
XkbToControl(char ch)
{
    char c = ch;

    if ((c >= '@' && c < '\177') || c == ' ')
        c &= 0x1F;
    else if (c == '2')
        c = '\000';
    else if (c >= '3' && c <= '7')
        c -= ('3' - '\033');
    else if (c == '8')
        c = '\177';
    else if (c == '/')
        c = '_' & 0x1F;
    return c;
}

/**
 * Provides either exactly one symbol, or XKB_KEY_NoSymbol.
 */
xkb_keysym_t
xkb_state_key_get_one_sym(struct xkb_state *state, xkb_keycode_t kc)
{
    const xkb_keysym_t *syms = NULL;
    const int num_syms = xkb_state_key_get_syms(state, kc, &syms);

    if (num_syms != 1)
        return XKB_KEY_NoSymbol;
    else
        return syms[0];
}

/*
 * The caps and ctrl transformations require some special handling,
 * so we cannot simply use xkb_state_get_one_sym() for them.
 * In particular, if Control is set, we must try very hard to find
 * some layout in which the keysym is ASCII and thus can be (maybe)
 * converted to a control character. libX11 allows to disable this
 * behavior with the XkbLC_ControlFallback (see XkbSetXlibControls(3)),
 * but it is enabled by default, yippee.
 */
static xkb_keysym_t
get_one_sym_for_string(struct xkb_state *state, xkb_keycode_t kc)
{
    const xkb_layout_index_t layout = xkb_state_key_get_layout(state, kc);
    const xkb_layout_index_t num_layouts =
        xkb_keymap_num_layouts_for_key(state->keymap, kc);
    xkb_level_index_t level = xkb_state_key_get_level(state, kc, layout);
    if (layout == XKB_LAYOUT_INVALID || num_layouts == 0 ||
        level == XKB_LEVEL_INVALID)
        return XKB_KEY_NoSymbol;

    const xkb_keysym_t *syms = NULL;
    int nsyms = xkb_keymap_key_get_syms_by_level(state->keymap, kc,
                                                 layout, level, &syms);
    if (nsyms != 1)
        return XKB_KEY_NoSymbol;
    xkb_keysym_t sym = syms[0];

    if (should_do_ctrl_transformation(state, kc) && sym > 127u) {
        for (xkb_layout_index_t i = 0; i < num_layouts; i++) {
            level = xkb_state_key_get_level(state, kc, i);
            if (level == XKB_LEVEL_INVALID)
                continue;

            nsyms = xkb_keymap_key_get_syms_by_level(state->keymap, kc,
                                                     i, level, &syms);
            if (nsyms == 1 && syms[0] <= 127u) {
                sym = syms[0];
                break;
            }
        }
    }

    if (should_do_caps_transformation(state, kc)) {
        sym = xkb_keysym_to_upper(sym);
    }

    return sym;
}

int
xkb_state_key_get_utf8(struct xkb_state *state, xkb_keycode_t kc,
                       char *buffer, size_t size)
{
    int nsyms;
    const xkb_keysym_t *syms = NULL;
    const xkb_keysym_t sym = get_one_sym_for_string(state, kc);
    if (sym != XKB_KEY_NoSymbol) {
        nsyms = 1; syms = &sym;
    }
    else {
        nsyms = xkb_state_key_get_syms(state, kc, &syms);
    }

    /* Make sure not to truncate in the middle of a UTF-8 sequence. */
    int offset = 0;
    char tmp[XKB_KEYSYM_UTF8_MAX_SIZE];
    for (int i = 0; i < nsyms; i++) {
        int ret = xkb_keysym_to_utf8(syms[i], tmp, sizeof(tmp));
        if (ret <= 0)
            goto err_bad;

        ret--;
        if ((size_t)offset + (size_t)ret <= size)
            memcpy(buffer + offset, tmp, (size_t)ret);
        offset += ret;
    }

    if ((size_t)offset >= size)
        goto err_trunc;
    buffer[offset] = '\0';

    if (!is_valid_utf8(buffer, (size_t)offset))
        goto err_bad;

    if (offset == 1 && (unsigned int) buffer[0] <= 127u &&
        should_do_ctrl_transformation(state, kc))
        buffer[0] = XkbToControl(buffer[0]);

    return offset;

err_trunc:
    if (size > 0)
        buffer[size - 1] = '\0';
    return offset;

err_bad:
    if (size > 0)
        buffer[0] = '\0';
    return 0;
}

uint32_t
xkb_state_key_get_utf32(struct xkb_state *state, xkb_keycode_t kc)
{
    const xkb_keysym_t sym = get_one_sym_for_string(state, kc);
    uint32_t cp = xkb_keysym_to_utf32(sym);

    if (cp <= 127u && should_do_ctrl_transformation(state, kc))
        cp = (uint32_t) XkbToControl((char) cp);

    return cp;
}

/**
 * Serializes the requested modifier state into an xkb_mod_mask_t, with all
 * the same disclaimers as in xkb_state_update_mask.
 */
static inline xkb_mod_mask_t
serialize_mods(const struct state_components *components,
               enum xkb_state_component type)
{
    xkb_mod_mask_t ret = 0;

    if (type & XKB_STATE_MODS_EFFECTIVE)
        return components->mods;

    if (type & XKB_STATE_MODS_DEPRESSED)
        ret |= components->base_mods;
    if (type & XKB_STATE_MODS_LATCHED)
        ret |= components->latched_mods;
    if (type & XKB_STATE_MODS_LOCKED)
        ret |= components->locked_mods;

    return ret;
}

xkb_mod_mask_t
xkb_state_serialize_mods(struct xkb_state *state,
                         enum xkb_state_component type)
{
    return serialize_mods(&state->components, type);
}

/**
 * Serialises the requested group state, with all the same disclaimers as
 * in xkb_state_update_mask.
 */
static inline xkb_layout_index_t
serialize_layout(const struct state_components *components,
                 enum xkb_state_component type)
{
    if (type & XKB_STATE_LAYOUT_EFFECTIVE)
        return components->group;

    int32_t ret = 0;
    if (type & XKB_STATE_LAYOUT_DEPRESSED)
        ret += components->base_group;
    if (type & XKB_STATE_LAYOUT_LATCHED)
        ret += components->latched_group;
    if (type & XKB_STATE_LAYOUT_LOCKED)
        ret += components->locked_group;

    return (xkb_layout_index_t)ret;
}

xkb_layout_index_t
xkb_state_serialize_layout(struct xkb_state *state,
                           enum xkb_state_component type)
{
    return serialize_layout(&state->components, type);
}

xkb_led_mask_t
xkb_state_serialize_leds(const struct xkb_state *state,
                         enum xkb_state_component type)
{
    return (type & XKB_STATE_LEDS)
        ? state->components.leds
        : 0;
}

static inline enum xkb_keyboard_control_flags
serialize_controls(const struct state_components *components,
                   enum xkb_state_component type)
{
    return (type & XKB_STATE_CONTROLS_EFFECTIVE)
        /*
         * Enable using the public API with all the Controls values, except
         * the internal ones, if any.
         */
        ? (enum xkb_keyboard_control_flags)
          (components->controls & CONTROL_ALL_BOOLEAN)
        : 0;
}

enum xkb_keyboard_control_flags
xkb_state_serialize_controls(const struct xkb_state *state,
                             enum xkb_state_component type)
{
    return serialize_controls(&state->components, type);
}

/**
 * Gets a modifier mask and returns the resolved effective mask; this
 * is needed because some modifiers can also map to other modifiers, e.g.
 * the "NumLock" modifier usually also sets the "Mod2" modifier.
 */
xkb_mod_mask_t
mod_mask_get_effective(struct xkb_keymap *keymap, xkb_mod_mask_t mods)
{
    /* Initialize the effective mask with its corresponding real mods. */
    xkb_mod_mask_t mask = mods & MOD_REAL_MASK_ALL;

    /* Resolve the virtual modifiers */
    const struct xkb_mod *mod;
    xkb_mod_index_t i;
    xkb_vmods_enumerate(i, mod, &keymap->mods)
        if (mods & (UINT32_C(1) << i))
            mask |= mod->mapping;

    return mask;
}

/**
 * Returns 1 if the given modifier is active with the specified type(s), 0 if
 * not, or -1 if the modifier is invalid.
 */
int
xkb_state_mod_index_is_active(struct xkb_state *state,
                              xkb_mod_index_t idx,
                              enum xkb_state_component type)
{
    if (unlikely(idx >= xkb_keymap_num_mods(state->keymap)))
        return -1;

    const xkb_mod_mask_t mapping = state->keymap->mods.mods[idx].mapping;
    if (!mapping) {
        /* Modifier not mapped */
        return 0;
    }
    /* WARNING: this may overmatch for virtual modifiers */
    return (xkb_state_serialize_mods(state, type) & mapping) == mapping;
}

enum {
    XKB_STATE_MATCH_FLAGS = XKB_STATE_MATCH_ANY
                          | XKB_STATE_MATCH_ALL
                          | XKB_STATE_MATCH_NON_EXCLUSIVE
};

/**
 * Helper function for xkb_state_mod_indices_are_active and
 * xkb_state_mod_names_are_active.
 */
static bool
match_mod_masks(struct xkb_state *state,
                enum xkb_state_component type,
                enum xkb_state_match match,
                xkb_mod_mask_t wanted)
{
    const xkb_mod_mask_t active = xkb_state_serialize_mods(state, type);

    if (!(match & XKB_STATE_MATCH_NON_EXCLUSIVE) && (active & ~wanted))
        return false;

    if (match & XKB_STATE_MATCH_ANY)
        return active & wanted;

    /* Ensure all flags but XKB_STATE_MATCH_ALL are processed before */
    static_assert(XKB_STATE_MATCH_ALL ==
                  ((enum xkb_state_match) XKB_STATE_MATCH_FLAGS &
                   ~(XKB_STATE_MATCH_ANY | XKB_STATE_MATCH_NON_EXCLUSIVE)),
                  "");

    return (active & wanted) == wanted;
}

/**
 * Returns 1 if the modifiers are active with the specified type(s), 0 if
 * not, or -1 if any of the modifiers are invalid or -2 if the match flag is
 * invalid.
 */
int
xkb_state_mod_indices_are_active(struct xkb_state *state,
                                 enum xkb_state_component type,
                                 enum xkb_state_match match,
                                 ...)
{
    if (match & ~((enum xkb_state_match) XKB_STATE_MATCH_FLAGS))
        return -2;

    va_list ap;
    xkb_mod_mask_t wanted = 0;
    int ret = 0;
    const xkb_mod_index_t num_mods = xkb_keymap_num_mods(state->keymap);

    va_start(ap, match);
    while (1) {
        xkb_mod_index_t idx = va_arg(ap, xkb_mod_index_t);
        if (idx == XKB_MOD_INVALID)
            break;
        if (unlikely(idx >= num_mods)) {
            ret = -1;
            break;
        }
        wanted |= state->keymap->mods.mods[idx].mapping;
    }
    va_end(ap);

    if (ret == -1)
        return ret;

    if (!wanted) {
        /* Modifiers not mapped */
        return 0;
    }

    return match_mod_masks(state, type, match, wanted);
}

/**
 * Returns 1 if the given modifier is active with the specified type(s), 0 if
 * not, or -1 if the modifier is invalid.
 */
int
xkb_state_mod_name_is_active(struct xkb_state *state, const char *name,
                             enum xkb_state_component type)
{
    const xkb_mod_index_t idx = xkb_keymap_mod_get_index(state->keymap, name);

    if (idx == XKB_MOD_INVALID)
        return -1;

    return xkb_state_mod_index_is_active(state, idx, type);
}

/**
 * Returns 1 if the modifiers are active with the specified type(s), 0 if
 * not, -1 if any of the modifiers are invalid or -2 if the match flag is
 * invalid.
 */
ATTR_NULL_SENTINEL int
xkb_state_mod_names_are_active(struct xkb_state *state,
                               enum xkb_state_component type,
                               enum xkb_state_match match,
                               ...)
{
    if (match & ~((enum xkb_state_match) XKB_STATE_MATCH_FLAGS))
        return -2;

    va_list ap;
    xkb_mod_mask_t wanted = 0;
    int ret = 0;

    va_start(ap, match);
    while (1) {
        const char *str = va_arg(ap, const char *);
        if (str == NULL)
            break;
        const xkb_mod_index_t idx = xkb_keymap_mod_get_index(state->keymap, str);
        if (idx == XKB_MOD_INVALID) {
            ret = -1;
            break;
        }
        wanted |= state->keymap->mods.mods[idx].mapping;
    }
    va_end(ap);

    if (ret == -1)
        return ret;

    if (!wanted) {
        /* Modifiers not mapped */
        return 0;
    }

    return match_mod_masks(state, type, match, wanted);
}

/**
 * Returns 1 if the given group is active with the specified type(s), 0 if
 * not, or -1 if the group is invalid.
 */
int
xkb_state_layout_index_is_active(struct xkb_state *state,
                                 xkb_layout_index_t idx,
                                 enum xkb_state_component type)
{
    if (idx >= state->keymap->num_groups)
        return -1;

    int ret = 0;
    if (type & XKB_STATE_LAYOUT_EFFECTIVE)
        ret |= (state->components.group == idx);
    if (type & XKB_STATE_LAYOUT_DEPRESSED)
        ret |= (state->components.base_group == (int32_t) idx);
    if (type & XKB_STATE_LAYOUT_LATCHED)
        ret |= (state->components.latched_group == (int32_t) idx);
    if (type & XKB_STATE_LAYOUT_LOCKED)
        ret |= (state->components.locked_group == (int32_t) idx);

    return ret;
}

/**
 * Returns 1 if the given modifier is active with the specified type(s), 0 if
 * not, or -1 if the modifier is invalid.
 */
int
xkb_state_layout_name_is_active(struct xkb_state *state, const char *name,
                                enum xkb_state_component type)
{
    const xkb_layout_index_t idx =
        xkb_keymap_layout_get_index(state->keymap, name);

    if (idx == XKB_LAYOUT_INVALID)
        return -1;

    return xkb_state_layout_index_is_active(state, idx, type);
}

/**
 * Returns 1 if the given LED is active, 0 if not, or -1 if the LED is invalid.
 */
int
xkb_state_led_index_is_active(struct xkb_state *state, xkb_led_index_t idx)
{
    if (idx >= state->keymap->num_leds ||
        state->keymap->leds[idx].name == XKB_ATOM_NONE)
        return -1;

    return !!(state->components.leds & (UINT32_C(1) << idx));
}

/**
 * Returns 1 if the given LED is active, 0 if not, or -1 if the LED is invalid.
 */
int
xkb_state_led_name_is_active(struct xkb_state *state, const char *name)
{
    const xkb_led_index_t idx = xkb_keymap_led_get_index(state->keymap, name);

    if (idx == XKB_LED_INVALID)
        return -1;

    return xkb_state_led_index_is_active(state, idx);
}

/**
 * See:
 * - XkbTranslateKeyCode(3), mod_rtrn return value, from libX11.
 * - MyEnhancedXkbTranslateKeyCode(), a modification of the above, from GTK+.
 */
static xkb_mod_mask_t
key_get_consumed(struct xkb_state *state, const struct xkb_key *key,
                 enum xkb_consumed_mode mode)
{
    const xkb_layout_index_t group =
        xkb_state_key_get_layout(state, key->keycode);
    if (group == XKB_LAYOUT_INVALID)
        return 0;

    xkb_mod_mask_t preserve = 0;
    xkb_mod_mask_t consumed = 0;

    const struct xkb_key_type_entry* const matching_entry =
        get_entry_for_key_state(state, key, group);
    if (matching_entry)
        preserve = matching_entry->preserve.mask;

    const struct xkb_key_type* const type = key->groups[group].type;
    switch (mode) {
    case XKB_CONSUMED_MODE_XKB:
        consumed = type->mods.mask;
        break;

    case XKB_CONSUMED_MODE_GTK: {
        const struct xkb_key_type_entry* const no_mods_entry =
            get_entry_for_mods(type, 0);
        const xkb_level_index_t no_mods_leveli = no_mods_entry
                                               ? no_mods_entry->level
                                               : 0;
        const struct xkb_level* const no_mods_level =
            &key->groups[group].levels[no_mods_leveli];

        for (darray_size_t i = 0; i < type->num_entries; i++) {
            const struct xkb_key_type_entry* const entry = &type->entries[i];
            if (!entry_is_active(entry))
                continue;

            const struct xkb_level* const level =
                &key->groups[group].levels[entry->level];
            if (XkbLevelsSameSyms(level, no_mods_level))
                continue;

            if (entry == matching_entry || one_bit_set(entry->mods.mask))
                consumed |= entry->mods.mask & ~entry->preserve.mask;
        }
        break;
    }
    }

    return consumed & ~preserve;
}

int
xkb_state_mod_index_is_consumed2(struct xkb_state *state, xkb_keycode_t kc,
                                 xkb_mod_index_t idx,
                                 enum xkb_consumed_mode mode)
{
    const struct xkb_key* const key = XkbKey(state->keymap, kc);

    if (unlikely(!key || idx >= xkb_keymap_num_mods(state->keymap)))
        return -1;

    const xkb_mod_mask_t mapping = state->keymap->mods.mods[idx].mapping;
    if (!mapping) {
        /* Modifier not mapped */
        return 0;
    }
    return (mapping & key_get_consumed(state, key, mode)) == mapping;
}

int
xkb_state_mod_index_is_consumed(struct xkb_state *state, xkb_keycode_t kc,
                                xkb_mod_index_t idx)
{
    return xkb_state_mod_index_is_consumed2(state, kc, idx,
                                            XKB_CONSUMED_MODE_XKB);
}

xkb_mod_mask_t
xkb_state_mod_mask_remove_consumed(struct xkb_state *state, xkb_keycode_t kc,
                                   xkb_mod_mask_t mask)
{
    const struct xkb_key* const key = XkbKey(state->keymap, kc);

    if (!key)
        return 0;

    return resolve_to_canonical_mods(state->keymap, mask) &
           ~key_get_consumed(state, key, XKB_CONSUMED_MODE_XKB);
}

xkb_mod_mask_t
xkb_state_key_get_consumed_mods2(struct xkb_state *state, xkb_keycode_t kc,
                                 enum xkb_consumed_mode mode)
{
    switch (mode) {
    case XKB_CONSUMED_MODE_XKB:
    case XKB_CONSUMED_MODE_GTK:
        break;
    default:
        log_err_func(state->keymap->ctx, XKB_LOG_MESSAGE_NO_ID,
                     "unrecognized consumed modifiers mode: %d\n", mode);
        return 0;
    }

    const struct xkb_key* const key = XkbKey(state->keymap, kc);
    if (!key)
        return 0;

    return key_get_consumed(state, key, mode);
}

xkb_mod_mask_t
xkb_state_key_get_consumed_mods(struct xkb_state *state, xkb_keycode_t kc)
{
    return xkb_state_key_get_consumed_mods2(state, kc, XKB_CONSUMED_MODE_XKB);
}

/*******************************************************************************
 * Server state machine API
 ******************************************************************************/

typedef darray(struct machine_mods_mapping) machine_mods_mappings;

struct xkb_machine_builder {
    struct xkb_keymap *keymap;

    /** Controls */
    struct {
        /** Accessibility flags */
        struct {
            enum xkb_a11y_flags affect_flags;
            enum xkb_a11y_flags flags;
        } a11y;
    } controls;

    /** Modifiers re-mapping */
    machine_mods_mappings mods;

    /** Shortcuts tweak */
    struct xkb_shortcuts_config_options {
        /** Substitution entries */
        darray(struct xkb_shortcuts_config_entry) entries;
    } shortcuts;

    enum xkb_machine_flags machine_flags;
    enum xkb_machine_builder_flags builder_flags;
    unsigned int refcnt;
};

struct xkb_machine_builder *
xkb_machine_builder_new(
    struct xkb_keymap * restrict keymap,
    const struct xkb_machine_builder_config * restrict config,
    enum xkb_status * restrict status
)
{
    /* Handle default configuration */
    static const struct xkb_machine_builder_config default_config = {
        .size = sizeof(default_config)
    };
    if (!config)
        config = &default_config;

    /* Check ABI compatibility */
    const enum xkb_status status_ = xkb_check_state_abi(config);
    if (status_) {
        xkb_log_abi_error(keymap->ctx, __func__, status_);
        if (status)
            *status = status_;
        return NULL;
    }

    /* Sanitize input */
    const enum xkb_machine_builder_flags invalid_builder_flags
        = config->builder_flags
        & ~(enum xkb_machine_builder_flags)XKB_MACHINE_BUILDER_FLAGS_VALUES;
    if (invalid_builder_flags) {
        log_err_func(keymap->ctx, XKB_ERROR_UNSUPPORTED_MACHINE_BUILDER_FLAGS_,
                     "unrecognized machine builder flags: 0x%x\n",
                     invalid_builder_flags);
        if (status)
            *status = XKB_ERROR_UNSUPPORTED_MACHINE_BUILDER_FLAGS;
        return NULL;
    }

    const enum xkb_machine_flags invalid_machine_flags
        = (enum xkb_machine_flags)config->machine_flags
        & ~(enum xkb_machine_flags)XKB_MACHINE_FLAGS_VALUES;
    if (invalid_machine_flags) {
        log_err_func(keymap->ctx, XKB_ERROR_UNSUPPORTED_MACHINE_FLAGS_,
                     "unrecognized state machine flags: 0x%x\n",
                     invalid_machine_flags);
        if (status)
            *status = XKB_ERROR_UNSUPPORTED_MACHINE_FLAGS;
        return NULL;
    }

    struct xkb_machine_builder * const builder = calloc(1, sizeof(*builder));
    if (!builder) {
        log_err_func1(keymap->ctx, XKB_ERROR_ALLOCATION_FAILURE_,
                      "cannot allocate machine builder\n");
        if (status)
            *status = XKB_ERROR_ALLOCATION_FAILURE;
        return NULL;
    }

    *builder = (struct xkb_machine_builder) {
        .keymap = xkb_keymap_ref(keymap),
        .refcnt = 1,
        .builder_flags = (enum xkb_machine_builder_flags)config->builder_flags,
        .machine_flags = (enum xkb_machine_flags)config->machine_flags,
        .controls = {
            .a11y = {
                .affect_flags = XKB_A11Y_NO_FLAGS,
                .flags = XKB_A11Y_NO_FLAGS,
            },
        },
        .mods = darray_new(),
        .shortcuts = {
            .entries = darray_new(),
        },
    };

    if (status)
        *status = XKB_SUCCESS;

    return builder;
}

static_assert(HAS_TYPE(((struct xkb_machine_builder*)0)->refcnt, unsigned int),
              "refcnt must be unsigned int so that REFCOUNT_MAX is UINT_MAX");
#define MACHINE_BUILDER_REFCOUNT_MAX UINT_MAX

struct xkb_machine_builder *
xkb_machine_builder_ref(struct xkb_machine_builder *builder)
{
    assert(builder->refcnt);
    if (builder->refcnt < MACHINE_BUILDER_REFCOUNT_MAX) {
        builder->refcnt++;
        if (builder->refcnt == MACHINE_BUILDER_REFCOUNT_MAX) {
            log_err_func1(builder->keymap->ctx,
                          XKB_ERROR_SATURATED_REFERENCE_COUNTER,
                          "Saturated reference counter; "
                          "xkb_machine_builder object will not be freed\n");
        }
    }
    return builder;
}

void
xkb_machine_builder_unref(struct xkb_machine_builder *builder)
{
    assert(!builder || builder->refcnt);
    if (!builder || builder->refcnt == MACHINE_BUILDER_REFCOUNT_MAX)
        return;

    if (--builder->refcnt)
        return;

    darray_free(builder->shortcuts.entries);
    darray_free(builder->mods);
    xkb_keymap_unref(builder->keymap);
    free(builder);
}

#undef MACHINE_BUILDER_REFCOUNT_MAX

struct xkb_keymap *
xkb_machine_builder_get_keymap(const struct xkb_machine_builder *builder)
{
    /* Reference count is not updated. See API doc. */
    return builder->keymap;
}

enum xkb_status
xkb_machine_builder_update_a11y(
    struct xkb_machine_builder * restrict builder,
    const struct xkb_machine_builder_a11y_update * restrict update)
{
    /* Check ABI compatibility */
    enum xkb_status status = xkb_check_state_abi(update);
    if (status != XKB_SUCCESS) {
        xkb_log_abi_error(builder->keymap->ctx, __func__, status);
        return status;
    }

    const enum xkb_a11y_flags invalid_flags =
        ~(enum xkb_a11y_flags)XKB_A11Y_FLAGS_VALUES;

    if (update->affect_flags & invalid_flags) {
        log_err(builder->keymap->ctx, XKB_ERROR_UNSUPPORTED_A11Y_FLAGS_,
                "%s: unrecognized A11Y affected flags: %#x\n",
                __func__, update->affect_flags & invalid_flags);
        return XKB_ERROR_UNSUPPORTED_A11Y_FLAGS;
    }
    if (update->flags & invalid_flags) {
        log_err(builder->keymap->ctx, XKB_ERROR_UNSUPPORTED_A11Y_FLAGS_,
                "%s: unrecognized A11Y flags: %#x\n",
                __func__, update->flags & invalid_flags);
        return XKB_ERROR_UNSUPPORTED_A11Y_FLAGS;
    }

    builder->controls.a11y.affect_flags |= update->affect_flags;
    builder->controls.a11y.flags &= ~update->affect_flags;
    builder->controls.a11y.flags |= (update->flags & update->affect_flags);

    return XKB_SUCCESS;
}

enum xkb_status
xkb_machine_builder_update_mods_remap(
    struct xkb_machine_builder * restrict builder,
    const struct xkb_machine_builder_mods_remap_update * restrict update
)
{
    if (!update->source) {
        if (!update->target) {
            /* Reset mappings */
            darray_resize(builder->mods, 0);
            return XKB_SUCCESS;
        } else {
            return XKB_ERROR_UNSUPPORTED_MODIFIER_MASK;
        }
    }

    /* Check the modifiers against the keymap */
    const xkb_mod_mask_t invalid = ~builder->keymap->canonical_state_mask;
    if ((update->source & invalid)) {
        log_err(builder->keymap->ctx, XKB_ERROR_UNSUPPORTED_MODIFIER_MASK,
                "%s: Invalid source modifiers: 0x%"PRIx32"\n",
                __func__, update->source);
        return XKB_ERROR_UNSUPPORTED_MODIFIER_MASK;
    }
    if ((update->target & invalid)) {
        log_err(builder->keymap->ctx, XKB_ERROR_UNSUPPORTED_MODIFIER_MASK,
                "%s: Invalid target modifiers: 0x%"PRIx32"\n",
                __func__, update->target);
        return XKB_ERROR_UNSUPPORTED_MODIFIER_MASK;
    }

    struct machine_mods_mapping *mapping = NULL;
    darray_size_t m = 0;
    darray_enumerate(m, mapping, builder->mods) {
        if (mapping->source == update->source) {
            if (!update->target) {
                /* Remove mapping */
                darray_remove(builder->mods, m);
            } else {
                /* Update mapping */
                mapping->target = update->target;
            }
            return XKB_SUCCESS;
        }
    }

    if (update->target) {
        /* Append new mapping */
        darray_append(
            builder->mods,
            (struct machine_mods_mapping) {
                .source = update->source,
                .target = update->target
            }
        );
    } else {
        /* Ignore missing mapping */
    }

    return XKB_SUCCESS;
}

enum xkb_status
xkb_machine_builder_update_shortcut_override(
    struct xkb_machine_builder * restrict builder,
    const struct xkb_machine_builder_shortcut_override_update * restrict update
)
{
    struct xkb_keymap *keymap = builder->keymap;

    /* Check the modifiers against the keymap */
    const xkb_mod_mask_t invalid = ~keymap->canonical_state_mask;
    if ((update->affect_mods & invalid)) {
        log_err(keymap->ctx, XKB_ERROR_UNSUPPORTED_MODIFIER_MASK,
                "%s: Invalid affected modifiers: 0x%"PRIx32"\n",
                __func__, update->affect_mods);
        return XKB_ERROR_UNSUPPORTED_MODIFIER_MASK;
    }
    if ((update->mods & invalid)) {
        log_err(keymap->ctx, XKB_ERROR_UNSUPPORTED_MODIFIER_MASK,
                "%s: Invalid modifiers: 0x%"PRIx32"\n",
                __func__, update->mods);
        return XKB_ERROR_UNSUPPORTED_MODIFIER_MASK;
    }

    /* Check the layout indices against the keymap */
    if (update->source >= keymap->num_groups &&
        update->source != XKB_LAYOUT_INVALID) {
        static_assert(XKB_LAYOUT_INVALID == UINT32_MAX, "integer overflow");
        log_err(keymap->ctx, XKB_ERROR_OUT_OF_KEYMAP_RANGE_LAYOUT_,
                "%s: Invalid source layout: "
                "expected index in range 1..%"PRIu32", but got %"PRIu32"\n",
                __func__, keymap->num_groups, update->source + 1);
        return XKB_ERROR_OUT_OF_KEYMAP_RANGE_LAYOUT;
    }
    if (update->target >= keymap->num_groups &&
        update->target != XKB_LAYOUT_INVALID) {
        static_assert(XKB_LAYOUT_INVALID == UINT32_MAX, "integer overflow");
        log_err(keymap->ctx, XKB_ERROR_OUT_OF_KEYMAP_RANGE_LAYOUT_,
                "%s: Invalid target layout: "
                "expected index in range 1..%"PRIu32", but got %"PRIu32"\n",
                __func__, keymap->num_groups, update->target + 1);
        return XKB_ERROR_OUT_OF_KEYMAP_RANGE_LAYOUT;
    }

    struct xkb_shortcuts_config_options * const config = &builder->shortcuts;

    /* Resize array & initialize new entries, if relevant */
    if (update->source >= darray_size(config->entries) &&
        update->source != XKB_LAYOUT_INVALID) {
        if (update->target == update->source) {
            /* Skip default setting */
            return XKB_SUCCESS;
        }
        xkb_layout_index_t new = darray_size(config->entries);
        darray_resize(config->entries, update->source + 1);
        for (; new <= update->source; new++) {
            darray_item(config->entries, new) =
                (struct xkb_shortcuts_config_entry) {
                    .target = XKB_LAYOUT_INVALID,
                    .mods = 0
                };
        }
    }

    struct xkb_shortcuts_config_entry *entry;
    xkb_layout_index_t source = (update->source == XKB_LAYOUT_INVALID)
        ? 0               /* Loop over all entries */
        : update->source; /* Single entry */
    darray_foreach_from(entry, config->entries, source) {
        if (update->source == XKB_LAYOUT_INVALID &&
            entry->target == XKB_LAYOUT_INVALID) {
            /* Skip previous deactivated entry */
            source++;
            continue;
        }

        if (update->affect_mods) {
            entry->mods &= ~update->affect_mods;
            entry->mods |= (update->affect_mods & update->mods);
        }

        if (update->source != XKB_LAYOUT_INVALID) {
            entry->target = (update->target == source)
                ? XKB_LAYOUT_INVALID
                : update->target;
            /* Single entry: exit loop */
            break;
        }
        source++;
    }

    return XKB_SUCCESS;
}

/** Compare 2 modifiers combinations */
static int
cmp_mod_masks(const void *a, const void *b)
{
    const xkb_mod_mask_t m1 = *((xkb_mod_mask_t *) a);
    const xkb_mod_mask_t m2 = *((xkb_mod_mask_t *) b);
    if (m1 == m2)
        return 0;

    if (!m1)
        return +1;
    if (!m2)
        return -1;

    const xkb_mod_mask_t overlap = (m1 & m2);
    if (overlap == m1)
        return +1; /* m1 is a subset of m2 */
    if (overlap == m2)
        return -1; /* m2 is a subset of m1 */

    /* Compare active modifiers numbers */
    const unsigned int count1 = popcount32(m1);
    const unsigned int count2 = popcount32(m2);
    if (count1 > count2)
        return -1;
    if (count1 < count2)
        return +1;

    /* Give priority to real modifiers */
    return (m1 < m2) ? -1 : +1;
}

static enum xkb_status
machine_set_mods(struct xkb_machine *sm,
                 const machine_mods_mappings *raw_mappings)
{
    if (!darray_empty(*raw_mappings)) {
        machine_mods_mappings mappings = darray_new();
        xkb_mod_mask_t mask = 0;
        const struct machine_mods_mapping *mapping;
        const xkb_mod_mask_t invalid =
            ~sm->base.base.keymap->canonical_state_mask;
        darray_foreach(mapping, *raw_mappings) {
            if (!mapping->source || !mapping->target ||
                (mapping->source & invalid) || (mapping->target & invalid))
                continue;
            darray_append(mappings, *mapping);
            mask |= mapping->source;
        }

        /*
         * Re-order the mappings, so that combinations have higher priority
         * if they are superset of other combinations.
         * For other type of overlaps, see the sorting function.
         */
        qsort(darray_items(mappings), darray_size(mappings),
              sizeof(*darray_items(mappings)), &cmp_mod_masks);

        darray_steal(
            mappings,
            &sm->config.modifiers.mappings,
            &sm->config.modifiers.mappings_num
        );
        sm->config.modifiers.mask = mask;
    } else {
        sm->config.modifiers = (struct machine_modifiers_config) {
            .mappings = NULL,
            .mappings_num = 0,
            .mask = 0
        };
    }

    return XKB_SUCCESS;
}

static enum xkb_status
machine_set_shortcuts(
    struct xkb_machine * restrict sm,
    const struct xkb_shortcuts_config_options * restrict options
)
{
    if (darray_empty(options->entries)) {
        sm->config.shortcuts = (struct machine_shortcuts_config) {
            .entries = NULL
        };
        return XKB_SUCCESS;
    }

    struct xkb_keymap * const keymap = sm->base.base.keymap;

    struct xkb_shortcuts_config_entry * entries =
        calloc(keymap->num_groups, sizeof(*entries));
    if (!entries)
        return XKB_ERROR_ALLOCATION_FAILURE;

    const xkb_layout_index_t count = MIN(
        keymap->num_groups,
        (xkb_layout_index_t) darray_size(options->entries)
    );

    bool some_entries = false;
    for (xkb_layout_index_t l = 0; l < count; l++) {
        /* Sanitize layout target */
        const xkb_layout_index_t target =
            darray_item(options->entries, l).target;
        /* Sanitize modifier mask */
        const xkb_mod_mask_t mods = (
            darray_item(options->entries, l).mods &
            sm->base.base.keymap->canonical_state_mask
        );
        if (target < keymap->num_groups && target != l && mods) {
            entries[l] = (struct xkb_shortcuts_config_entry) {
                .target = target,
                .mods = mods
            };
            some_entries = true;
        } else {
            entries[l] = (struct xkb_shortcuts_config_entry) {
                .target = XKB_LAYOUT_INVALID,
                .mods = 0
            };
            continue;
        }
    }

    if (!some_entries) {
        free(entries);
        entries = NULL;
    } else {
        /* Initialize groups with no entries */
        for (xkb_layout_index_t l = count; l < keymap->num_groups; l++) {
            entries[l] = (struct xkb_shortcuts_config_entry) {
                .target = XKB_LAYOUT_INVALID,
                .mods = 0
            };
        }
    }

    sm->config.shortcuts = (struct machine_shortcuts_config) {
        .entries = entries
    };
    return XKB_SUCCESS;
}

struct xkb_machine *
xkb_machine_new(const struct xkb_machine_builder * restrict builder,
                enum xkb_status * restrict status)
{
    struct xkb_machine * const machine = calloc(1, sizeof(*machine));
    if (!machine) {
        log_err_func1(builder->keymap->ctx, XKB_ERROR_ALLOCATION_FAILURE_,
                      "cannot allocate machine\n");
        if (status)
            *status = XKB_ERROR_ALLOCATION_FAILURE;
        return NULL;
    }

    xkb_server_state_init(&machine->base, builder->keymap, SERVER_STATE,
                          builder->controls.a11y.affect_flags,
                          builder->controls.a11y.flags);
    machine->flags = builder->machine_flags;
    if (!(machine->flags &
          XKB_MACHINE_DISABLE_LAYOUT_SWITCH_ON_MODIFIER_KEY_FIX))
    {
        machine->base.flags |= STATE_FIX_LAYOUT_SWITCH_ON_MODIFIER_KEY;
    }
    if (machine->flags & XKB_MACHINE_UNLOCK_MODS_ON_PRESS) {
        machine->base.flags |= STATE_UNLOCK_MODS_ON_PRESS;
    }

    enum xkb_status status_;
    if ((status_ = machine_set_mods(machine, &builder->mods)) != XKB_SUCCESS ||
        (status_ = machine_set_shortcuts(machine, &builder->shortcuts)) !=
        XKB_SUCCESS) {
        *status = status_;
        goto error;
    }

    darray_init(machine->overlays.keys);
    machine->mouse.default_button = XKB_POINTER_BUTTON_MIN;

    if (status)
        *status = XKB_SUCCESS;

    return machine;

error:
    xkb_machine_unref(machine);
    return NULL;
}

struct xkb_machine *
xkb_machine_ref(struct xkb_machine *sm)
{
    assert(sm->base.base.refcnt);
    if (sm->base.base.refcnt < STATE_REFCOUNT_MAX) {
        sm->base.base.refcnt++;
        if (sm->base.base.refcnt == STATE_REFCOUNT_MAX) {
            log_err_func1(sm->base.base.keymap->ctx,
                          XKB_ERROR_SATURATED_REFERENCE_COUNTER,
                          "Saturated reference counter; "
                          "xkb_machine object will not be freed\n");
        }
    }
    return sm;
}

void
xkb_machine_unref(struct xkb_machine *sm)
{
    assert(!sm || sm->base.base.refcnt);
    if (!sm || sm->base.base.refcnt == STATE_REFCOUNT_MAX)
        return;
    if (--sm->base.base.refcnt)
        return;

    xkb_state_destroy(&sm->base.base);
    darray_free(sm->overlays.keys);
    free(sm->config.shortcuts.entries);
    free(sm->config.modifiers.mappings);
    free(sm);
}

#undef STATE_REFCOUNT_MAX

struct xkb_keymap *
xkb_machine_get_keymap(const struct xkb_machine *sm)
{
    /* Reference count is not updated. See API doc. */
    return sm->base.base.keymap;
}

struct xkb_state *
xkb_machine_get_state(struct xkb_machine *sm)
{
    /* Reference count is not updated. See API doc. */
    return (struct xkb_state *)sm;
}

struct xkb_state *
xkb_state_new_from_machine(const struct xkb_machine * restrict machine,
                           enum xkb_status * restrict status)
{
    /* Creation */
    enum xkb_status status_;
    struct xkb_state * const state = xkb_state_new_client(
        machine->base.base.keymap, NULL, &status_
    );
    if (status_ != XKB_SUCCESS) {
        if (status)
            *status = status_;
        return NULL;
    }

    assert(state->refcnt == 1);

    /* Copy machine’s state */
    *state = machine->base.base;

    /* Restore previous values */
    state->mode = SERVER_COMPANION;
    state->refcnt = 1;

    if (status)
        *status = XKB_SUCCESS;
    return state;
}

enum xkb_status
xkb_machine_set_layout_out_of_range_policy(
    struct xkb_machine *machine,
    const struct xkb_layout_out_of_range_policy *policy,
    struct xkb_events *events
)
{
    /* Check ABI compatibility */
    enum xkb_status status = xkb_check_state_abi(policy);
    if (status != XKB_SUCCESS) {
        xkb_log_abi_error(machine->base.base.keymap->ctx, __func__, status);
        return status;
    }

    darray_size(events->queue) = 0;
    events->next = 0;

    const struct state_components previous_components =
        machine->base.base.components;
    status = state_update_layout_out_of_range_policy(&machine->base,
                                                     __func__, policy);
    if (status != XKB_SUCCESS)
        return status;

    const enum xkb_state_component changed = get_state_component_changes(
        &previous_components, &machine->base.base.components
    );
    if (changed) {
        darray_append(events->queue, (struct xkb_event) {
            .ctx = events->ctx, /* borrowed from events */
            .type = XKB_EVENT_TYPE_STATE_COMPONENTS,
            .components = {
                .changed = changed,
                .components = machine->base.base.components
            }
        });

        /* Terminate the frame */
        darray_append(events->queue, (struct xkb_event) {
            .ctx = events->ctx, /* borrowed from events */
            .type = XKB_EVENT_TYPE_FRAME,
        });
    }

    return XKB_SUCCESS;
}

static void
machine_update_overlays(struct xkb_machine *sm)
{
    /*
     * Overlays indices are stored 1-indexed in nibbles: the lowest
     * nibble corresponds to the latest activated index.
     */

    const xkb_overlay_mask_t mask =
        overlays_from_controls(sm->base.base.components.controls);
    xkb_overlay_mask_t added = mask & ~sm->overlays.enabled;

    /* Remove overlays no longer enabled and keep relative order */
    uint32_t order = sm->overlays.order;
    const xkb_overlay_index_t overlay_max =
        format_max_overlays(sm->base.base.keymap->format);
    for (uint8_t n = 0; n < overlay_max;) {
        xkb_overlay_index_t overlay_idx = (order >> (n * 4)) & 0xf;
        if (!overlay_idx)
            break;
        const xkb_overlay_mask_t overlay_mask =
            (xkb_overlay_mask_t)(1u << (overlay_idx - 1u) /* k is 1-indexed */);
        if (overlay_mask & mask) {
            /* no duplicates */
            added &= ~overlay_mask;
            n++;
        } else {
            /* remove overlay */
            const uint32_t head = (UINT32_C(1) << (n * 4)) - 1;
            order = (order & head) | ((order >> 4) & ~head);
        }
    }

    /* Add new overlays in ascending order */
    for (xkb_overlay_index_t k = 0; added; k++, added >>= 1) {
        if (added & 0x1) {
            order <<= 4;
            order |= k + 1u; /* k is 0-indexed */
        }
    }

    sm->overlays.order = order;
    sm->overlays.enabled = mask;
}

enum xkb_status
xkb_machine_process_synthetic(struct xkb_machine *sm,
                              const struct xkb_synthetic_update *update,
                              struct xkb_events *events)
{
    /* Check ABI compatibility */
    enum xkb_status status =
        check_state_update_abi(sm->base.base.keymap->ctx, update);
    if (status != XKB_SUCCESS)
        return status;

    struct xkb_server_state * const state = &sm->base;
    const struct state_components previous_components = state->base.components;

    // TODO: use a *transaction* mechanism: either the whole update succeeds
    //       or rollback

    darray_size(events->queue) = 0;
    events->next = 0;

    if (update->components) {
        const struct xkb_state_components_update * const components =
            update->components;
        /* Update boolean controls first */
        if (components->components & XKB_STATE_CONTROLS_EFFECTIVE) {
            state_update_enabled_controls(state,
                                          components->affect_controls,
                                          components->controls, events);
        }

        state_update_latched_locked(state, components, events);
    }

    xkb_state_update_derived(&state->base);

    const enum xkb_state_component changed = get_state_component_changes(
        &previous_components, &state->base.components
    );
    if (changed) {
        // TODO: latch controls
        if (changed & XKB_STATE_CONTROLS_EFFECTIVE)
            machine_update_overlays(sm);

        /* Create event only if some component actually changed */
        darray_append(events->queue, (struct xkb_event) {
            .ctx = events->ctx, /* borrowed from events */
            .type = XKB_EVENT_TYPE_STATE_COMPONENTS,
            .components = {
                .changed = changed,
                .components = state->base.components
            }
        });

        /* Terminate the frame */
        darray_append(events->queue, (struct xkb_event) {
            .ctx = events->ctx, /* borrowed from events */
            .type = XKB_EVENT_TYPE_FRAME,
        });
    }

    return XKB_SUCCESS;
}

static ssize_t
do_remap_modifiers(const struct machine_modifiers_config * restrict mappings,
                   struct xkb_state * restrict state,
                   struct xkb_events * restrict events,
                   const struct xkb_key * restrict key)
{
    if (!(mappings->mask & state->components.mods))
        return -1;

    const xkb_layout_index_t layout = state_key_get_layout(state, key);
    if (layout >= key->num_groups)
        return -1;

    const struct xkb_key_type * const type = key->groups[layout].type;
    xkb_mod_mask_t affect_mods = 0;
    xkb_mod_mask_t mods = 0;
    for (darray_size_t m = 0; m < mappings->mappings_num; m++) {
        const struct machine_mods_mapping * const mapping =
            &mappings->mappings[m];
        if (/* Skip not matching active mods */
            (mapping->source & state->components.mods) == mapping->source &&
            /* Skip overlap with previous active mappings */
            !(mapping->source & affect_mods) &&
            /* Skip if the key type uses some of the source modifiers */
            !(mapping->source & type->mods.mask)) {
            affect_mods |= mappings->mappings[m].source;
            mods |= mappings->mappings[m].target;
        }
    }

    if (!affect_mods)
        return -1;

    struct xkb_state new = *state;
    new.components.base_mods = (new.components.base_mods & ~affect_mods) | mods;
    new.components.latched_mods = (new.components.latched_mods & ~affect_mods);
    new.components.locked_mods = (new.components.locked_mods & ~affect_mods);
    xkb_state_update_derived(&new);

    ssize_t event_idx = -1;
    const enum xkb_state_component changed =
        get_state_component_changes(&state->components, &new.components);
    if (changed) {
        event_idx = (ssize_t) darray_size(events->queue);
        darray_append(events->queue, (struct xkb_event) {
            .ctx = events->ctx, /* borrowed from events */
            .type = XKB_EVENT_TYPE_STATE_COMPONENTS,
            .components = {
                .components = new.components,
                .changed = changed
            }
        });
    }

    state->components.mods = new.components.mods;
    return event_idx;
}

/**
 * Activate an alternative layout if some modifiers are active, typically
 * `Control`, `Alt` or `Super`.
 *
 * The tweak consists of computing a *base* layout such that the *effective*
 * layout is the corresponding target layout.
 */
static ssize_t
do_shortcuts_tweak(const struct machine_shortcuts_config *config,
                   struct xkb_state *state,
                   const struct state_components *previous_components,
                   struct xkb_events *events, ssize_t remap_event)
{
    if (!config->entries) {
        /* No shortcuts tweak */
        return remap_event;
    }

    const struct xkb_shortcuts_config_entry * const entry =
        &config->entries[state->components.group];

    if (entry->target != XKB_LAYOUT_INVALID &&
        (entry->mods & state->components.mods)) {
        /*
         * Activate shortcuts tweak:
         * 1. The real base group is saved by the caller, to be restored by
         *    later by a call to undo_tweaks().
         * 2. Compute the new base group so that the resulting effective group
         *    is the target.
         * 3. Recompute derived state components.
         */
        struct xkb_state new = *state;
        if (remap_event < 0) {
            /* Create new event */
            remap_event = (ssize_t) darray_size(events->queue);
            darray_append(events->queue, (struct xkb_event) {
                .ctx = events->ctx, /* borrowed from events */
                .type = XKB_EVENT_TYPE_STATE_COMPONENTS,
                .components = {
                    .components = {0},
                    .changed = 0
                }
            });
        } else {
            /* Merge with last remap event */
            new.components =
                darray_item(events->queue, remap_event).components.components;
        }
        new.components.base_group
            = (int32_t) entry->target
            - state->components.latched_group
            - state->components.locked_group;
        xkb_state_update_derived(&new);

        const enum xkb_state_component changed =
            get_state_component_changes(previous_components, &new.components);
        darray_item(events->queue, remap_event).components.changed = changed;
        darray_item(events->queue, remap_event).components.components =
            new.components;

        state->components.group = new.components.group;
    } else {
        /* Deactivated entry or modifiers do not match */
    }
    return remap_event;
}

static void
undo_tweaks(const struct xkb_state *state,
            const struct state_components *initial_components,
            struct xkb_events *events)
{
    /* Get last component event */
    const struct xkb_event *event = NULL;
    darray_foreach_reverse(event, events->queue) {
        if (event->type == XKB_EVENT_TYPE_STATE_COMPONENTS)
            break;
    }
    if (!event)
        return;

    /* Restore state */
    const enum xkb_state_component changed =
        get_state_component_changes(initial_components,
                                    &event->components.components);
    if (changed) {
        darray_append(events->queue, (struct xkb_event) {
            .ctx = events->ctx, /* borrowed from events */
            .type = XKB_EVENT_TYPE_STATE_COMPONENTS,
            .components = {
                .components = *initial_components,
                .changed = changed
            }
        });
    }
}

enum xkb_status
xkb_overlaid_key_saturate_all(struct xkb_machine *sm, size_t *count)
{
    *count = 0;
    struct xkb_overlaid_key *entry;
    darray_foreach(entry, sm->overlays.keys) {
        if (entry->old) {
            entry->refcnt = (__typeof__(entry->refcnt))-1;
            (*count)++;
        }
    }
    return XKB_SUCCESS;
}

static const struct xkb_key *
process_overlayable_key(struct xkb_machine *sm,
                        const struct xkb_key * key,
                        enum xkb_key_direction direction)
{
    /* Check if key is currently overlaid */
    struct xkb_overlaid_key *entry = NULL;
    struct xkb_overlaid_key *available_entry = NULL;
    darray_foreach(entry, sm->overlays.keys) {
        if (entry->old == key) {
            /*
             * Maintain the key overlaid.
             *
             * NOTE: ref counter overflow is not handled because it is
             * unreachable, see the `xkb_overlaid_key::refcnt` note.
             */
            switch (direction) {
            case XKB_KEY_DOWN:
                /* See xkb_overlaid_key::refcnt note on unreachable overflow */
                entry->refcnt++;
                break;
            case XKB_KEY_REPEATED:
                break;
            case XKB_KEY_UP:
            default:
                entry->refcnt--;
                break;
            }
            if (!entry->refcnt)
                entry->old = NULL;
            return entry->new;
        } else if (!entry->old && !available_entry) {
            /* First free spot */
            available_entry = entry;
        }
    }
    if (direction == XKB_KEY_DOWN) {
        /* Enable key overlay */

        /*
         * Get overlay index: select the latest activated overlay
         * containing the key.
         */
        const struct xkb_key *new = key;

        if (key->overlays & sm->overlays.enabled) {
            /* Some relevant overlay is active */
            for (uint32_t stack = sm->overlays.order; stack; stack >>= 4) {
                static_assert(XKB_OVERLAY_COUNT == 8, "");
                const xkb_overlay_index_t overlay = (stack & 0xf) - 1;
                const xkb_overlay_mask_t mask =
                    (xkb_overlay_mask_t)(1u << overlay);
                if (key->overlays & mask) {
                    /* Get new key */
                    if (key->overlays_inline) {
                        /* Stored inline */
                        new = key->overlay_key;
                    } else {
                        /* Stored in sparse array */
                        const xkb_overlay_mask_t low = (xkb_overlay_mask_t)(
                            key->overlays & (xkb_overlay_mask_t)(mask - 1u)
                        );
                        /* index = number of set bits strictly below bit */
                        const xkb_overlay_index_t index =
                            (xkb_overlay_index_t)popcount32(low);
                        new = key->overlays_keys[index];
                    }
                    break;
                }
            }
        } else {
            /*
             * No relevant overlay is active: block future overlays while
             * the key is pressed.
             */
        }

        /* Get new entry */
        if (available_entry) {
            /* Re-use a free entry */
            entry = available_entry;
        } else {
            /* Append a new entry */
            const darray_size_t idx = darray_size(sm->overlays.keys);
            darray_resize(sm->overlays.keys, idx + 1);
            entry = &darray_item(sm->overlays.keys, idx);
        }

        /* Overlay the key */
        entry->old = key;
        entry->new = new;
        entry->refcnt = 1;
        return new;
    }

    /* No overlay */
    return key;
}

enum xkb_status
xkb_machine_process_key(struct xkb_machine *sm,
                        xkb_keycode_t kc, enum xkb_key_direction direction,
                        struct xkb_events *events)
{
    darray_size(events->queue) = 0;
    events->next = 0;

    struct xkb_server_state * const state = &sm->base;
    const struct xkb_key * key = XkbKey(state->base.keymap, kc);
    /* Ignore unknown key and repeat state for non-repeating key */
    if (!key || (direction == XKB_KEY_REPEATED && !key->repeats))
        return XKB_SUCCESS;

    const struct state_components initial_components = state->base.components;

    if (direction == XKB_KEY_DOWN &&
        (sm->base.base.components.controls & XKB_KEYBOARD_CONTROL_A11Y_STICKY_KEYS) &&
        (sm->base.a11y_flags & XKB_A11Y_STICKY_KEYS_NO_SIMULTANEOUS_KEYS) &&
        state->base.components.base_mods) {
        /* Deactivate sticky keys if a modifier was already held down*/
        state_update_enabled_controls(state,
                                      XKB_KEYBOARD_CONTROL_A11Y_STICKY_KEYS,
                                      0, events);
    }

    if (key->overlays)
        key = process_overlayable_key(sm, key, direction);

    ssize_t remap_event = do_remap_modifiers(&sm->config.modifiers,
                                             &state->base, events, key);

    remap_event = do_shortcuts_tweak(&sm->config.shortcuts, &state->base,
                                     &initial_components, events, remap_event);

    if (remap_event >= 0) {
        // TODO: what about merging state event for RedirectKey?
        darray_append(events->queue, (struct xkb_event) {
            .ctx = events->ctx, /* borrowed from events */
            .type = XKB_EVENT_TYPE_FRAME,
        });
    }

    state->flags |= STATE_REQUIRE_KEY_EVENT;
    state->set_mods = 0;
    state->clear_mods = 0;

    /* Handle key actions */
    xkb_filter_apply_all(state, events, key, direction);

    xkb_mod_index_t i;
    xkb_mod_mask_t bit;
    for (i = 0, bit = 1; state->set_mods; i++, bit <<= 1) {
        if (state->set_mods & bit) {
            state->mod_key_count[i]++;
            state->base.components.base_mods |= bit;
            state->set_mods &= ~bit;
        }
    }

    for (i = 0, bit = 1; state->clear_mods; i++, bit <<= 1) {
        if (state->clear_mods & bit) {
            state->mod_key_count[i]--;
            if (state->mod_key_count[i] <= 0) {
                state->base.components.base_mods &= ~bit;
                state->mod_key_count[i] = 0;
            }
            state->clear_mods &= ~bit;
        }
    }

    xkb_state_update_derived(&state->base);

    /*
     * Insert key event only if actions did not override it, e.g.:
     * - RedirectKey() append its own key event;
     * - MovePointer() and PointerButton() generate pointer events instead
     *   of key events;
     * - TerminateServer() generate a Server event instead of key events.
     */
    if (state->flags & STATE_REQUIRE_KEY_EVENT) {
        darray_append(events->queue, (struct xkb_event) {
            .ctx = events->ctx, /* borrowed from events */
            .type = XKB_EVENT_TYPE_KEY,
            .key = {
                .keycode = key->keycode,
                .direction = direction
            }
        });
    }

    if (remap_event >= 0) {
        // FIXME: fragile if last state change does not restore the state to the remap event
        undo_tweaks(&state->base, &initial_components, events);
    }

    const enum xkb_state_component changed = get_state_component_changes(
        &initial_components, &state->base.components
    );
    if (changed) {
        if (changed & XKB_STATE_CONTROLS_EFFECTIVE)
            machine_update_overlays(sm);

        // TODO: merge with previous state event, if any

        darray_append(events->queue, (struct xkb_event) {
            .ctx = events->ctx, /* borrowed from events */
            .type = XKB_EVENT_TYPE_STATE_COMPONENTS,
            .components = {
                .components = state->base.components,
                .changed = changed
            }
        });
    }

    if (!darray_empty(events->queue) &&
        darray_item(events->queue, darray_size(events->queue) - 1).type !=
        XKB_EVENT_TYPE_FRAME)
    {
        darray_append(events->queue, (struct xkb_event) {
            .ctx = events->ctx, /* borrowed from events */
            .type = XKB_EVENT_TYPE_FRAME,
        });
    }

    return XKB_SUCCESS;
}

struct xkb_events *
xkb_events_new(struct xkb_context * restrict context,
               const struct xkb_events_config * restrict config,
               enum xkb_status * restrict status)
{
    /* Handle default configuration */
    static const struct xkb_events_config default_config = {
        .size = sizeof(default_config)
    };
    if (!config)
        config = &default_config;

    /* Check ABI compatibility */
    const enum xkb_status abi_error = xkb_check_state_abi(config);
    if (abi_error) {
        xkb_log_abi_error(context, __func__, abi_error);
        if (status)
            *status = abi_error;
        return NULL;
    }

    /* Sanitize input */
    const uint32_t invalid_flags =
        (config->flags & ~(uint32_t)XKB_EVENTS_FLAGS_VALUES);
    if (invalid_flags) {
        log_err_func(context, XKB_ERROR_UNSUPPORTED_EVENTS_FLAGS_,
                     "unrecognized events collection flags: 0x%"PRIx32"\n",
                     invalid_flags);
        if (status)
            *status = XKB_ERROR_UNSUPPORTED_EVENTS_FLAGS;
        return NULL;
    }

    struct xkb_events *events = calloc(1, sizeof(*events));
    if (!events) {
        log_err_func1(context, XKB_ERROR_ALLOCATION_FAILURE_,
                      "cannot allocate state events collection\n");
        if (status)
            *status = XKB_ERROR_ALLOCATION_FAILURE;
        return NULL;
    }

    /* Pre-allocate event queue */
    darray_init(events->queue);
    static const darray_size_t queue_initial_size = 16;
    darray_resize(events->queue, queue_initial_size);
    // TODO: proper safe darray_resize() with return value
    if (!darray_items(events->queue)) {
        log_err_func1(context, XKB_ERROR_ALLOCATION_FAILURE_,
                      "cannot allocate state events queue\n");
        xkb_events_destroy(events);
        if (status)
            *status = XKB_ERROR_ALLOCATION_FAILURE;
        return NULL;
    }
    darray_size(events->queue) = 0;

    events->ctx = xkb_context_ref(context);
    events->next = 0;

    if (status)
        *status = XKB_SUCCESS;
    return events;
}

void
xkb_events_destroy(struct xkb_events *events)
{
    if (!events)
        return;
    darray_free(events->queue);
    xkb_context_unref(events->ctx);
    free(events);
}

const struct xkb_event *
xkb_events_next(struct xkb_events *events)
{
    if (events->next < darray_size(events->queue)) {
        const darray_size_t index = events->next++;
        return &darray_item(events->queue, index);
    } else {
        return NULL;
    }
}

enum xkb_event_type
xkb_event_get_type(const struct xkb_event *event)
{
    return event->type;
}

enum xkb_status
xkb_event_get_keycode(const struct xkb_event *event,
                      xkb_keycode_t *keycode,
                      enum xkb_key_direction *direction)
{
    if (event->type == XKB_EVENT_TYPE_KEY) {
        *keycode = event->key.keycode;
        *direction = event->key.direction;
        return XKB_SUCCESS;
    } else {
        return XKB_ERROR_EVENT_TYPE_MISMATCH;
    }
}

enum xkb_status
xkb_event_get_components(const struct xkb_event * restrict event,
                         struct xkb_event_components * restrict components)
{
    if (event->type != XKB_EVENT_TYPE_STATE_COMPONENTS)
        return XKB_ERROR_EVENT_TYPE_MISMATCH;

    /* Check ABI compatibility */
    const enum xkb_status status = xkb_check_state_abi(components);
    if (status != XKB_SUCCESS) {
        xkb_log_abi_error(event->ctx, __func__, status);
        return status;
    }

    components->changed = (uint32_t)event->components.changed;
    components->depressed_mods = event->components.components.base_mods;
    components->latched_mods = event->components.components.latched_mods;
    components->locked_mods = event->components.components.locked_mods;
    components->mods = event->components.components.mods;
    components->depressed_layout = event->components.components.base_group;
    components->latched_layout = event->components.components.latched_group;
    components->locked_layout = event->components.components.locked_group;
    components->layout = event->components.components.group;
    components->leds = event->components.components.leds;
    components->controls = (uint32_t)event->components.components.controls;

    return XKB_SUCCESS;
}

enum xkb_status
xkb_event_get_pointer_motion(const struct xkb_event * restrict event,
                             struct xkb_event_pointer_motion * restrict motion)
{
    if (event->type != XKB_EVENT_TYPE_POINTER_MOTION)
        return XKB_ERROR_EVENT_TYPE_MISMATCH;

    /* Check ABI compatibility */
    const enum xkb_status status = xkb_check_state_abi(motion);
    if (status != XKB_SUCCESS) {
        xkb_log_abi_error(event->ctx, __func__, status);
        return status;
    }

    motion->flags = event->pointer_motion.flags;
    motion->x = event->pointer_motion.x;
    motion->y = event->pointer_motion.y;

    return XKB_SUCCESS;
}

enum xkb_status
xkb_event_get_pointer_button(const struct xkb_event * restrict event,
                             struct xkb_event_pointer_button * restrict button)
{
    if (event->type != XKB_EVENT_TYPE_POINTER_BUTTON)
        return XKB_ERROR_EVENT_TYPE_MISMATCH;

    /* Check ABI compatibility */
    const enum xkb_status status = xkb_check_state_abi(button);
    if (status != XKB_SUCCESS) {
        xkb_log_abi_error(event->ctx, __func__, status);
        return status;
    }

    button->button = event->pointer_button.button;
    button->state = event->pointer_button.state;
    button->count = event->pointer_button.count;

    return XKB_SUCCESS;
}

enum xkb_status
xkb_event_get_virtual_console(const struct xkb_event * restrict event,
                              int8_t * restrict index_or_offset,
                              bool * restrict is_offset)
{
    if (event->type != XKB_EVENT_TYPE_SWITCH_VIRTUAL_CONSOLE)
        return XKB_ERROR_EVENT_TYPE_MISMATCH;

    *index_or_offset = event->virtual_console.index_or_offset;
    *is_offset = event->virtual_console.is_offset;

    return XKB_SUCCESS;
}

enum xkb_status
xkb_state_update_event(struct xkb_state * restrict base_state,
                       const struct xkb_event * restrict event,
                       enum xkb_state_component * restrict changed)
{
    /* Guard against server-only state */
    if (base_state->mode != SERVER_COMPANION &&
        base_state->mode != LEGACY_MIXED_STATE) {
        log_unsupported_state_api(__func__, base_state);
        return XKB_ERROR_UNSUPPORTED_STATE_API;
    }

    struct xkb_client_state * const state =
        (struct xkb_client_state *)base_state;

    if (event->type == XKB_EVENT_TYPE_STATE_COMPONENTS) {
        const struct state_components prev_components = state->base.components;
        state->base.components = event->components.components;
        /*
         * Recompute the changes instead of using the event value, because we do
         * not know if the event’s queue and the state are synced.
         */
        if (changed)
            *changed = get_state_component_changes(&prev_components,
                                                   &state->base.components);
    } else {
        if (changed)
            *changed = 0;
    }
    return XKB_SUCCESS;
}
