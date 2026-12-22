/*
 * For MIT-open-group:
 * Copyright 1985, 1987, 1990, 1998  The Open Group
 * Copyright 2008  Dan Nicholson
 *
 * For HPND:
 * Copyright (c) 1993 by Silicon Graphics Computer Systems, Inc.
 * SPDX-License-Identifier: HPND
 *
 * For MIT:
 * Copyright © 2009-2012 Daniel Stone
 * Copyright © 2012 Intel Corporation
 * Copyright © 2012 Ran Benita
 * Copyright © 2023-2026 Pierre Le Marre
 *
 * SPDX-License-Identifier: MIT-open-group AND HPND AND MIT
 *
 * Author: Daniel Stone <daniel@fooishbar.org>
 */

#ifndef _XKBCOMMON_H_
#define _XKBCOMMON_H_

#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdarg.h>

#include <xkbcommon/xkbcommon-status.h>
#include <xkbcommon/xkbcommon-names.h>
#include <xkbcommon/xkbcommon-keysyms.h>

#ifdef __cplusplus
extern "C" {
#endif

#if defined(__GNUC__) && !defined(__CYGWIN__)
# define XKB_EXPORT      __attribute__((visibility("default")))
#elif defined(_WIN32)
# define XKB_EXPORT      __declspec(dllexport)
#else
# define XKB_EXPORT
#endif

/**
 * @file
 * Main xkbcommon API.
 *
 * @brief Core API for keyboard keymap compilation and state processing.
 *
 * This header provides the primary public API for xkbcommon. It exposes
 * facilities for:
 */

/**
 * @struct xkb_context
 * @ingroup context
 * Opaque top level library context object.
 *
 * The context contains various general library data and state, like
 * logging level and include paths.
 *
 * Objects are created in a specific context, and multiple contexts may
 * coexist simultaneously.  Objects from different contexts are completely
 * separated and do not share any memory or state.
 *
 * @ref_counted{xkb_context}
 */
struct xkb_context;

/**
 * @struct xkb_keymap
 * @ingroup keymap
 * @ingroup keymap-creation
 * @ingroup keymap-serialization
 * @ingroup keymap-components
 * Opaque compiled keymap object.
 *
 * The keymap object holds all of the static keyboard information obtained
 * from compiling XKB files.
 *
 * A keymap is immutable after it is created (besides reference counts, etc.);
 * if you need to change it, you must create a new one.
 *
 * @ref_counted{xkb_keymap,xkb_context}
 */
struct xkb_keymap;

/**
 * @struct xkb_machine
 * @ingroup keyboard-server-state
 * Opaque XKB state machine object.
 *
 * `xkb_machine` is a [Mealy machine]&zwnj;: it is a finite-state machine that
 * takes a stream of raw key events – a pair ([keycode], [direction]) – as input,
 * and produces a stream of atomic [XKB events](@ref xkb_event) as output. Output
 * depends on *both* the input and the current internal state (active modifiers,
 * current layout, etc.).
 *
 * This is the authoritative object for *server-side* XKB processing.
 *
 * @section xkb-machine-auto-fixes Automatic behavior fixes
 *
 * xkbcommon automatically fixes some usual shortcomings of classic XKB:
 *
 * <table>
 * <caption>Automatic behavior fixes</caption>
 * <thead>
 * <tr>
 * <th>Title</th>
 * <th>Description</th>
 * </tr>
 * </thead>
 * <tbody>
 *
 * <tr>
 * <th>
 * Layout switch on modifier key @anchor auto-fix-layout-switch-on-modifier-key
 * </th>
 * <td>
 * Enables modifier-based layout switching (such as Alt+Shift) to function
 * both as a standalone switch when pressed and released alone, and as a
 * modifier in keyboard shortcuts when combined with other keys.
 *
 * @note This feature requires the `xkb_machine` API.
 *
 * Under the hood, this performs the following adjustments:
 * 1. Add [`lockOnRelease=true`][lockOnRelease] to [`LockGroup`][LockGroup]
 *    actions that satisfy the following conditions:
 *    - it has no explicit [`lockOnRelease`][lockOnRelease];
 *    - it is located on a level ≥ 2 (1-indexed);
 *    - it is the sole action of the level;
 *    - it is located on a key with [`SetMods`][SetMods] as the sole action of
 *      its level 1.
 * 2. Append the modifier action of level 1 after the [`LockGroup`][LockGroup]
 *    action modified hereinbefore.
 *
 * It may be deactivated using:
 * `::XKB_MACHINE_DISABLE_LAYOUT_SWITCH_ON_MODIFIER_KEY_FIX`.
 * </td>
 * </tr>
 *
 * </tbody>
 * </table>
 *
 * @section xkb-machine-querying-state Query the keyboard state
 *
 * @note To query the resulting keyboard state (active modifiers, current
 * layout, LED states, etc.), pair this object with an `xkb_state` created via
 * `xkb_state::xkb_state_new_from_machine()` and updated via
 * `xkb_state::xkb_state_update_event()`. The `xkb_state` object is the
 * *observable state* of the machine and provides the full query API.
 *
 * See @ref server-client-state for details.
 *
 * @section xkb-machine-examples Examples
 *
 * See the [example for a Wayland server] in the quick guide.
 *
 * @ref_counted{xkb_machine,xkb_keymap}
 *
 * @since 1.14.0
 *
 * [Mealy machine]: https://en.wikipedia.org/wiki/Mealy_machine
 * [keycode]: @ref xkb_keycode_t
 * [direction]: @ref xkb_key_direction
 * [keyboard events]: @ref xkb_event
 * [modifier action]: @ref modifiers-actions
 * [lockOnRelease]: @ref lockOnRelease
 * [LockGroup]: @ref lock-group-action
 * [example for a Wayland server]: @ref quick-guide-wayland-server
 */
struct xkb_machine;

/**
 * @struct xkb_state
 * @ingroup xkb-state
 * Opaque keyboard state object.
 *
 * State objects contain the active state of a keyboard (or keyboards), such
 * as the currently effective layout and the active modifiers. Depending on
 * the use case, the state can be driven by raw key events or updated from
 * server serializations, and always exposes a query API for keysyms,
 * modifiers, layout and LEDs.
 *
 * @anchor xkb-state-roles This object serves 3 roles:
 * <dl>
 * <dt>*Client* API @anchor state-client-role</dt>
 * <dd>
 * Update the state from server serializations via `xkb_state_update_mask()`,
 * then query it (keysyms, modifiers, layout, LEDs).
 *
 * Use the constructor `xkb_state_new_client()`.
 *
 * See the [examples](@ref quick-guide-clients) in the quick guide.
 * </dd>
 * <dt>Server query companion @anchor state-server-companion-role</dt>
 * <dd>
 * Update via `xkb_state_update_event()` to expose the full query API
 * alongside an [`xkb_machine`](@ref xkb_machine): `xkb_machine` is the
 * [Mealy machine] that processes keyboard input; `xkb_state` is its
 * *observable state*, exposing the query API.
 *
 * Use the constructor `xkb_state_new_from_machine()`.
 *
 * See [examples](@ref quick-guide-wayland-server) in the quick guide.
 * </dd>
 * <dt>Legacy *server* API @anchor state-legacy-server-role</dt>
 * <dd>
 * `xkb_state` is a [Mealy machine]&zwnj;: it is a finite-state machine that
 * takes a stream of raw key events – a pair ([keycode], [direction]) – as input,
 * and produces `xkb_state_component` delta with the previous state. Output
 * depends on *both* the input and the current internal state (active modifiers,
 * current layout, etc.).
 *
 * - Create it using the constructor `xkb_state_new_server()` or the legacy
 *   `xkb_state_new()`.
 * - Update it via `xkb_state_update_key()` and `xkb_state_update_synthetic()`.
 * - Query it directly via the API common to the client and companion use cases.
 *
 * @deprecated Since 1.14.0, prefer `xkb_machine` for new server
 * applications.
 * </dd>
 * </dl>
 *
 * See @ref server-client-state for further details.
 *
 * @ref_counted{xkb_state,xkb_keymap}
 *
 * [Mealy machine]: https://en.wikipedia.org/wiki/Mealy_machine
 * [keycode]: @ref xkb_keycode_t
 * [direction]: @ref xkb_key_direction
 */
struct xkb_state;

/**
 * A number used to represent a **physical key** on a keyboard.
 *
 * A standard PC-compatible keyboard might have 102 keys.  An appropriate
 * keymap would assign each of them a keycode, by which the user should
 * refer to the key throughout the library.
 *
 * Historically, the X11 protocol, and consequentially the XKB protocol,
 * assign only 8 bits for keycodes.  This limits the number of different
 * keys that can be used simultaneously in a single keymap to 256
 * (disregarding other limitations).  This library does not share this limit;
 * keycodes beyond 255 (*extended* keycodes) are not treated specially.
 * Keymaps and applications which are compatible with X11 should not use
 * these keycodes.
 *
 * The values of specific keycodes are determined by the keymap and the
 * underlying input system.  For example, with an X11-compatible keymap
 * and Linux evdev scan codes (see `linux/input.h`), a fixed offset is used:
 *
 * The keymap defines a canonical name for each key, plus possible aliases.
 * Historically, the XKB protocol restricts these names to at most 4 (ASCII)
 * characters, but this library does not share this limit.
 *
 * ```c
 * xkb_keycode_t keycode_A = KEY_A + 8;
 * ```
 *
 * @sa `xkb_keycode_is_legal_ext()`
 * @sa `xkb_keycode_is_legal_x11()`
 */
typedef uint32_t xkb_keycode_t;

/**
 * A number used to represent the symbols generated from a key on a keyboard.
 *
 * A key, represented by a keycode, may generate different symbols according
 * to keyboard state.  For example, on a QWERTY keyboard, pressing the key
 * labeled \<A\> generates the symbol ‘a’.  If the Shift key is held, it
 * generates the symbol ‘A’.  If a different layout is used, say Greek,
 * it generates the symbol ‘α’.  And so on.
 *
 * Each such symbol is represented by a *keysym* (short for “key symbol”).
 * Note that keysyms are somewhat more general, in that they can also represent
 * some “function”, such as “Left” or “Right” for the arrow keys.  For more
 * information, see: @ref keysym-encoding "".
 *
 * Specifically named keysyms can be found in the
 * xkbcommon/xkbcommon-keysyms.h header file.  Their name does not include
 * the `XKB_KEY_` prefix.
 *
 * Besides those, any Unicode/ISO&nbsp;10646 character in the range `U+0100` to
 * `U+10FFFF` can be represented by a keysym value in the range `0x01000100` to
 * `0x0110FFFF`.  The name of Unicode keysyms is `U<codepoint>`, e.g. `UA1B2`.
 *
 * The name of other unnamed keysyms is the hexadecimal representation of
 * their value, e.g. `0xabcd1234`.
 *
 * Keysym names are case-sensitive.
 *
 * @note **Encoding:** Keysyms are 32-bit integers with the 3 most significant
 * bits always set to zero.  Thus valid keysyms are in the range
 * `0 .. 0x1fffffff` = @ref XKB_KEYSYM_MAX.
 * See @ref keysym-encoding "" for further details.
 *
 * [encoding]: https://www.x.org/releases/current/doc/xproto/x11protocol.html#keysym_encoding
 *
 * @ingroup keysyms
 * @sa `::XKB_KEYSYM_MAX`
 * @sa @ref keysym-encoding ""
 * @sa @ref predefined-keysyms ""
 */
typedef uint32_t xkb_keysym_t;

/**
 * Index of a keyboard layout.
 *
 * The layout index is a state component which determines which <em>keyboard
 * layout</em> is active.  These may be different alphabets, different key
 * arrangements, etc.
 *
 * Layout indices are consecutive.  The first layout has index 0.
 *
 * The maximum number of layouts depends on the [keymap format]:
 *
 * <dl>
 * <dt>`::XKB_KEYMAP_FORMAT_TEXT_V1`</dt>
 * <dd>**4** (for [X11 compatibility]).</dd>
 * <dt>`::XKB_KEYMAP_FORMAT_TEXT_V2`</dt>
 * <dd>**32** (maximum allowed by `xkb_layout_mask_t`).</dd>
 * </dl>
 *
 * Each layout is not required to have a name, and the names are not
 * guaranteed to be unique (though they are usually provided and unique).
 * Therefore, it is not safe to use the name as a unique identifier for a
 * layout.  Layout names are case-sensitive.
 *
 * Layout names are specified in the layout’s definition, for example
 * “English (US)”.  These are different from the (conventionally) short names
 * which are used to locate the layout, for example `us` or `us(intl)`.  These
 * names are not present in a compiled keymap.
 *
 * If the user selects layouts from a list generated from the XKB registry
 * (using xkbregistry or directly), and this metadata is needed later on, it
 * is recommended to store it along with the keymap.
 *
 * Layouts are also called *groups* by XKB.
 *
 * @sa `xkb_keymap::xkb_keymap_num_layouts()`
 * @sa `xkb_keymap::xkb_keymap_num_layouts_for_key()`
 * @sa `::XKB_LAYOUT_INVALID`
 * @sa `xkb_layout_mask_t`
 *
 * [keymap format]: @ref xkb_keymap_format
 * [X11 compatibility]: @ref xkb-compatibility
 */
typedef uint32_t xkb_layout_index_t;
/**
 * A mask of layout indices.
 *
 * @sa `xkb_layout_index_t`
 */
typedef uint32_t xkb_layout_mask_t;

/**
 * Index of a shift level.
 *
 * Any key, in any layout, can have several <em>shift levels</em>.  Each
 * shift level can assign different keysyms to the key.  The shift level
 * to use is chosen according to the current keyboard state; for example,
 * if no keys are pressed, the first level may be used; if the Left Shift
 * key is pressed, the second; if Num Lock is pressed, the third; and
 * many such combinations are possible (see `xkb_mod_index_t`).
 *
 * Level indices are consecutive.  The first level has index 0.
 *
 * @sa `::XKB_LEVEL_INVALID`
 */
typedef uint32_t xkb_level_index_t;

/**
 * Index of a modifier.
 *
 * A @e modifier is a state component which changes the way keys are
 * interpreted.  A keymap defines a set of modifiers, such as Alt, Shift,
 * Num Lock or Meta, and specifies which keys may @e activate which
 * modifiers (in a many-to-many relationship, i.e. a key can activate
 * several modifiers, and a modifier may be activated by several keys.
 * Different keymaps do this differently).
 *
 * When retrieving the keysyms for a key, the active modifier set is
 * consulted; this determines the correct shift level to use within the
 * currently active layout (see `xkb_level_index_t`).
 *
 * Modifier indices are consecutive.  The first modifier has index 0.
 *
 * Each modifier must have a name, and the names are unique.  Therefore, it
 * is safe to use the name as a unique identifier for a modifier.  The names
 * of some common modifiers are provided in the `xkbcommon/xkbcommon-names.h`
 * header file.  Modifier names are case-sensitive.
 *
 * @sa `xkb_keymap::xkb_keymap_num_mods()`
 * @sa `::XKB_MOD_INVALID`
 * @sa `xkb_mod_mask_t`
 */
typedef uint32_t xkb_mod_index_t;
/**
 * @parblock
 * A mask of [modifier encodings](@ref modifiers-encoding), i.e. a mask
 * of [real modifiers] indices.
 * @endparblock
 *
 * @warning A [modifier encoding](@ref modifiers-encoding) is **opaque**.
 *
 * @warning Computing a modifier mask from its index works for [real modifiers]
 * but does *not* work in general for [virtual modifiers].
 * Therefore the encoding of a modifier should be retrieved *only* using
 * `xkb_keymap::xkb_keymap_mod_get_mask()` or
 * `xkb_keymap::xkb_keymap_mod_get_mask2()`.
 *
 * @sa `xkb_keymap::xkb_keymap_mod_get_mask()`
 * @sa `xkb_keymap::xkb_keymap_mod_get_mask2()`
 * @sa `xkb_mod_index_t`
 *
 * [real modifiers]: @ref real-modifier-def
 * [virtual modifiers]: @ref virtual-modifier-def
 */
typedef uint32_t xkb_mod_mask_t;

/**
 * Index of a keyboard LED.
 *
 * LEDs are logical objects which may be @e active or @e inactive.  They
 * typically correspond to the lights on the keyboard. Their state is
 * determined by the current keyboard state.
 *
 * LED indices are non-consecutive.  The first LED has index 0.
 *
 * Each LED must have a name, and the names are unique. Therefore,
 * it is safe to use the name as a unique identifier for a LED.  The names
 * of some common LEDs are provided in the `xkbcommon/xkbcommon-names.h`
 * header file.  LED names are case-sensitive.
 *
 * @warning A given keymap may specify an exact index for a given LED.
 * Therefore, LED indexing is not necessarily sequential, as opposed to
 * modifiers and layouts.  This means that when iterating over the LEDs
 * in a keymap using e.g. `xkb_keymap::xkb_keymap_num_leds()`, some indices might
 * be invalid.
 * Given such an index, functions like `xkb_keymap::xkb_keymap_led_get_name()`
 * will return `NULL`, and `xkb_state::xkb_state_led_index_is_active()` will
 * return -1.
 *
 * LEDs are also called *indicators* by XKB.
 *
 * @sa `xkb_keymap::xkb_keymap_num_leds()`
 * @sa `::XKB_LED_INVALID`
 * @sa `xkb_led_mask_t`
 */
typedef uint32_t xkb_led_index_t;
/**
 * A mask of LED indices.
 *
 * @sa `xkb_led_index_t`
 */
typedef uint32_t xkb_led_mask_t;

/**
 * Invalid keycode
 *
 * @sa `xkb_keycode_t`
 */
#define XKB_KEYCODE_INVALID (0xffffffff)
/**
 * Invalid layout index
 *
 * @sa `xkb_layout_index_t`
 */
#define XKB_LAYOUT_INVALID  (0xffffffff)
/**
 * Invalid level index
 *
 * @sa `xkb_level_index_t`
 */
#define XKB_LEVEL_INVALID   (0xffffffff)
/**
 * Invalid modifier index
 *
 * @sa `xkb_mod_index_t`
 */
#define XKB_MOD_INVALID     (0xffffffff)
/**
 * Invalid LED index
 *
 * @sa `xkb_led_index_t`
 */
#define XKB_LED_INVALID     (0xffffffff)

/**
 * Maximum legal keycode
 *
 * @sa `xkb_keycode_t`
 */
#define XKB_KEYCODE_MAX     (0xffffffff - 1)

/**
 * Maximum keysym value
 * @ingroup keysyms
 *
 * @sa `xkb_keysym_t`
 *
 * @since 1.6.0
 */
#define XKB_KEYSYM_MAX      0x1fffffff

/**
 * Test whether a value is a valid extended keycode.
 * @sa `xkb_keycode_t`
 **/
#define xkb_keycode_is_legal_ext(key) ((key) <= XKB_KEYCODE_MAX)

/**
 * Test whether a value is a valid X11 keycode.
 * @sa `xkb_keycode_t`
 */
#define xkb_keycode_is_legal_x11(key) ((key) >= 8 && (key) <= 255)

/**
 * @defgroup ownership-model Ownership model
 * Explain how xkbcommon handle object’s ownership
 *
 * @tableofcontents{html:2}
 *
 * # Types of ownership
 *
 * xkbcommon uses 3 types of **ownership**:
 *
 * <table>
 * <caption>Types of ownership</caption>
 * <thead>
 * <tr>
 * <th>Ownership</th>
 * <th>Allocator</th>
 * <th>Allocation</th>
 * <th>References</th>
 * <th>Examples</th>
 * </tr>
 * </thead>
 * <tbody>
 *
 * <tr>
 * <td rowspan="2">Exclusive @anchor exclusive-ownership</td>
 * <td>User</td>
 * <td>Stack / caller managed</td>
 * <td>**None**</td>
 * <td>`xkb_keymap_key_iterator`, `xkb_keymap_serialize_config`</td>
 * </tr>
 *
 * <tr>
 * <td rowspan="2">xkbcommon</td>
 * <td rowspan="2">Heap</td>
 * <td>**Exclusive** (sole owner)</td>
 * <td>`xkb_events`</td>
 * </tr>
 *
 * <tr>
 * <td>Shared @anchor shared-ownership</td>
 * <td>**Ref-counted**</td>
 * <td>`xkb_context`, `xkb_keymap`</td>
 * </tr>
 *
 * </tbody>
 * </table>
 *
 * # Object transfer
 *
 * @important **xkbcommon *never* takes ownership of *caller*-allocated memory.**
 * In particular, caller-provided buffers and strings are either [borrowed] for
 * the duration of a function call or internally copied.
 *
 * @remark @anchor c-const-immutability Unlike languages such as Rust, C does
 * not enforce immutability or borrowing rules. Users are expected to respect
 * the intended immutability and lifetime guarantees documented by xkbcommon.
 *
 * [borrowed]: @ref transfer-call
 *
 * xkbcommon objects follow the following **transfer** rules:
 *
 * <table>
 * <caption>Modes of object transfer</caption>
 * <thead>
 * <tr>
 * <th>Mode</th>
 * <th>Description</th>
 * <th>Example text</th>
 * </tr>
 * </thead>
 * <tbody>
 *
 * <tr>
 * <th>*Call*-borrowed @anchor transfer-call</th>
 * <td>
 * The object is *borrowed* for the duration of the function call and
 * is *not retained* after the function returns.
 *
 * The corresponding argument is `const`-qualified for an <em>[immutable]</em>
 * borrow; exceptions are documented for legacy API.
 *
 * @note It is the **default** transfer mode for function **arguments**.
 * </td>
 * <td>
 * <ul>
 * <li>
 * ```c
 * enum Baz foo_get_something(const struct Foo *foo);
 * ```
 * </li>
 * <li>
 * ```c
 * enum xkb_status foo_do_something(struct Foo *foo);
 * ```
 * </li>
 * </ul>
 * *(no documentation text for the default argument transfer mode)*
 * </td>
 * </tr>
 *
 * <tr>
 * <th>*Frame*-borrowed @anchor transfer-frame</th>
 * <td>
 * The object is *borrowed* for the lifetime of the corresponding
 * <strong>[frame]</strong> and must *not* be retained.
 *
 * It is stricter than the lifetime of the frame *container*, as a frame can be
 * overriden or reallocated by the container.
 *
 * The corresponding argument is `const`-qualified for an <em>[immutable]</em>
 * borrow; exceptions are documented for legacy API.
 *
 * @sa `xkb_events::xkb_events_next()`
 *
 * [frame]: @ref frame-def
 * </td>
 * <td>
 * <ul>
 * <li>
 * ```c
 * const struct Bar* bar = foo_next(struct Foo *foo);
 * ```
 *
 * > `bar` is only valid during the corresponding *frame* stored in `foo`.
 * <!-- blank required by Doxygen -->
 *
 * </li>
 * </ul>
 * </td>
 * </tr>
 *
 * <tr>
 * <th>*Retained*-borrowed @anchor transfer-retained</th>
 * <td>
 * The recipient retains a borrowed pointer to the object without
 * acquiring ownership. The object *must* remain valid for the entire
 * lifetime of the recipient.
 *
 * The corresponding argument or return is `const`-qualified to denote
 * an <em>[immutable]</em> borrow; exceptions are documented for legacy API.
 * </td>
 * <td>
 * <ul>
 * <li>
 * ```c
 * struct Foo* foo_new(const struct Bar *bar);
 * ```
 *
 * > @transfer_borrowed{Newly allocated `Foo` object,@p *bar}
 * <!-- blank required by Doxygen -->
 *
 * </li>
 * <li>
 * ```c
 * enum xkb_status foo_init(struct Foo *foo, const struct Bar *bar);
 * ```
 *
 * > @transfer_borrowed{@p *foo,@p *bar}
 * <!-- blank required by Doxygen -->
 *
 * </li>
 * </ul>
 * </td>
 * </tr>
 *
 * <tr>
 * <th>Owned @anchor transfer-owned</th>
 * <td>
 * Ownership of the object is *transferred* to the recipient.
 * For a reference-counted type, this means the recipient owns one
 * reference on the value.
 *
 * Such function arguments or return values are *never* `const`-qualified,
 * because they need to modify the reference counter.
 *
 * @remark Reminder: xkbcommon *never* takes ownership of *caller*-allocated
 * memory.
 *
 * @remark For a *reference-counted* parameter, the recipient’s reference keeps
 * the parameter valid for the recipient’s entire lifetime; you may release your
 * own reference once the call returns.
 *
 * @note *Owned* is the **default** mode for function **return values**.
 * </td>
 * <td>
 * <ul>
 * <li>
 * ```c
 * struct Foo* foo_new(enum foo_flags flags);
 * ```
 *
 * *(no documentation text for the default return value transfer mode)*
 * </li>
 * <li>
 * ```c
 * struct Foo* foo_new(struct Bar *bar);
 * ```
 *
 * > @transfer_owned{Newly allocated `Foo` object,@p *bar}
 * <!-- blank required by Doxygen -->
 *
 * </li>
 * <li>
 * ```c
 * enum xkb_status foo_set_bar(struct Foo *foo, struct Bar *bar);
 * ```
 *
 * > @transfer_owned{@p foo,@p *bar}
 * <!-- blank required by Doxygen -->
 *
 * </li>
 * </ul>
 * </td>
 * </tr>
 *
 * </tbody>
 * </table>
 *
 * [immutable]: @ref c-const-immutability
 */

/**
 * @defgroup abi-struct-contract Extensible structure ABI contract
 *
 * @brief Explains how extensible structures maintain ABI compatibility
 * across library releases.
 *
 * To guarantee long-term backward and forward compatibility of the ABI,
 * functions across this library accept **extensible structures** that
 * share a common **ABI contract**.
 *
 * @tableofcontents{html:2}
 *
 * @section abi-struct-layout Layout
 *
 * Every extensible structure begins with a **mandatory `uint32_t size` first
 * field** and **must not contain any implicit padding**: every alignment gap
 * is filled explicitly with a **reserved field**, each sized for the platform
 * with the strictest alignment requirements and verified via `static_assert`.
 *
 * ```c
 * struct Example {
 *     uint32_t size;
 *     uint8_t a;
 *     uint8_t reserved0[3];
 *     char *b;
 *     uint32_t c;
 *     uint32_t reserved1; // padding for 64-bit platforms
 * };
 * ```
 *
 * `size` specifies the byte size of the structure, as provided by the caller.
 * It has a fixed-width type `uint32_t` so that its representation is
 * independent of the platform’s native `size_t` width.
 *
 * A structure’s **reserved** fields (`reserved0`, `reserved1`, …) either
 * fill an alignment gap or pre-allocate space for a future field. They
 * are numbered in declaration order; when one is later repurposed (see
 * @ref abi-struct-guarantees), remaining reserved fields keep their names.
 *
 * @section abi-struct-init Structure initialization
 *
 * When initializing an extensible structure, callers **must**:
 * - Set `size` to `sizeof()` of the structure.
 * - Zero every reserved field, e.g. by omitting them from a designated
 *   initializer (structures are padded explicitly) or using `memset()`.
 *
 * @figure
 * @figcaption Example with omitted initializer @endfigcaption
 * ```c
 * struct Example example = {
 *     .size = sizeof(example),
 *     .a = …,
 *     // .reserved0 is zeroed automatically
 *     .b = …,
 *     .c = …,
 *     // .reserved1 is zeroed automatically
 * };
 * ```
 * @endfigure
 *
 * @figure
 * @figcaption Example with `memset()` @endfigcaption
 * ```c
 * struct Example example;
 * memset(&example, 0, sizeof(example));
 * example.size = sizeof(example);
 * example.a = …;
 * ```
 * @endfigure
 *
 * @section abi-struct-resolution Version resolution
 *
 * When a function receives an extensible structure, it uses the caller-
 * provided `size` to determine which fields are present, and validates
 * any reserved field covered by that `size`:
 *
 * <dl>
 * <dt>*Backward* compatibility</dt>
 * <dd>
 * The caller was built against an older header: *caller’s `size` \< library’s*.
 * Only the fields covered by `size` are read; the library never accesses memory
 * past that boundary. Fields beyond it are treated as unset and fall back to
 * their default behavior.
 *
 * In the unlikely case that a missing field has no safe default for the
 * requested operation, the call fails with `::XKB_ERROR_ABI_BACKWARD_COMPAT`.
 * </dd>
 * <dt>*Forward* compatibility</dt>
 * <dd>
 * The caller was built against a header identical to or newer than the
 * library: *caller’s `size` \≥ library’s* (note that equal `size` does not
 * imply same version: *Reserved fields* below). Only the fields known to
 * this version of the library are read. The trailing, unrecognized bytes
 * (if any) are inspected only to check they are zero. If they are all zero,
 * they are silently ignored: the caller is requesting default behavior
 * for fields this library predates. If any are non-zero, the caller is
 * explicitly requesting behavior this library version cannot provide,
 * and the call fails with `::XKB_ERROR_ABI_FORWARD_COMPAT`.
 * </dd>
 * <dt>Reserved fields</dt>
 * <dd>
 * Independently of the above, every reserved field covered by `size` must be
 * zero. A non-zero value means the caller was built against a header where
 * that field has since been given meaning — behavior this library version
 * cannot honor — and the call fails with `::XKB_ERROR_ABI_FORWARD_COMPAT`,
 * the same code used for non-zero trailing bytes beyond `size`.
 * </dd>
 * <dt>Invalid</dt>
 * <dd>
 * If `size` is smaller than the very first released version of the struct
 * (e.g. left uninitialized) or excessively big (e.g. corrupted), the call
 * fails safely with `::XKB_ERROR_ABI_INVALID_STRUCT_SIZE`.
 * </dd>
 * </dl>
 *
 * @section abi-struct-guarantees Compatibility guarantees
 *
 * This contract holds as long as fields are only ever **appended** to
 * an extensible structure: never removed, reordered, or resized.
 * A reserved field may later be repurposed by renaming it and giving it
 * a new ABI-compatible type, so that the structure’s layout is unchanged.
 * Under these rules:
 *
 * - A binary built against an *older* header keeps working against a
 *   *newer* library.
 * - A binary built against a *newer* header keeps working against an
 *   *older* library, as long as it does not set any field the library
 *   predates — including any reserved field — to a non-default value.
 * - When a reserved field is repurposed, older callers that correctly
 *   zero-initialized it continue to work unmodified: zero was already
 *   the only value the contract allowed, and the new release simply
 *   defines that value as the field’s default.
 *
 * @since 1.14.0
 */

/**
 * @defgroup rules-api Rules
 * Utility functions related to *rules*, whose purpose is introduced in:
 * @ref xkb-the-config "".
 *
 * @{
 */

/**
 * @struct xkb_rmlvo_builder
 * Opaque [RMLVO] configuration object.
 *
 * It denotes the configuration values by which a user picks a keymap.
 *
 * @ref_counted{xkb_rmlvo_builder,xkb_context}
 *
 * @sa [Introduction to RMLVO][RMLVO]
 * @sa @ref rules-api ""
 *
 * @since 1.11.0
 *
 * [RMLVO]: @ref RMLVO-intro
 */
struct xkb_rmlvo_builder;

/**
 * @enum xkb_rmlvo_builder_flags
 * Flags for `xkb_rmlvo_builder::xkb_rmlvo_builder_new()`.
 *
 * @since 1.11.0
 */
enum xkb_rmlvo_builder_flags {
    /**
     * Do not apply any flags.
     *
     * @since 1.11.0
     */
    XKB_RMLVO_BUILDER_NO_FLAGS = 0
};

/**
 * Create a new [RMLVO] builder.
 * @memberof xkb_rmlvo_builder
 *
 * @param[in] context
 *   The context in which to create the builder.
 *   @transfer_owned{the returned builder}
 * @param[in] rules
 *   The ruleset.
 *   If `NULL` or the empty string `""`, a default value is used.
 *   If the `XKB_DEFAULT_RULES` environment variable is set, it is used
 *   as the default.  Otherwise the system default is used.
 * @param[in] model
 *   The keyboard model.
 *   If `NULL` or the empty string `""`, a default value is used.
 *   If the `XKB_DEFAULT_MODEL` environment variable is set, it is used
 *   as the default.  Otherwise the system default is used.
 * @param[in] flags
 *   Optional flags for the builder, or 0.
 *
 * @returns A `xkb_rmlvo_builder`, or `NULL` if the creation failed.
 *
 * @sa `struct xkb_rule_names` for a detailed description of @p rules and
 * @p model.
 *
 * @since 1.11.0
 *
 * [RMLVO]: @ref RMLVO-intro
 */
XKB_EXPORT struct xkb_rmlvo_builder *
xkb_rmlvo_builder_new(struct xkb_context *context,
                      const char *rules, const char *model,
                      enum xkb_rmlvo_builder_flags flags);

/**
 * Append a layout to the given [RMLVO] builder.
 * @memberof xkb_rmlvo_builder
 *
 * @param[in,out] rmlvo         The builder to modify.
 * @param[in]     layout        The name of the layout.
 * @param[in]     variant       The name of the layout variant, or `NULL` to
 *                              select the default variant.
 * @param[in]     options       An array of options to apply only to this
 *                              layout, or `NULL` if there is no such options.
 * @param[in]     options_len   The length of @p options.
 *                              Must be 0 if @p options is NULL.
 *
 * @note The options are only effectual if the corresponding ruleset has the
 * proper rules to handle them as *layout-specific* options.
 * @note See `rxkb_option_is_layout_specific()` to query whether an option
 * supports the layout-specific feature.
 *
 * @returns `true` if the call succeeded, otherwise `false`.
 *
 * @since 1.11.0
 *
 * [RMLVO]: @ref RMLVO-intro
 */
XKB_EXPORT bool
xkb_rmlvo_builder_append_layout(struct xkb_rmlvo_builder *rmlvo,
                                const char *layout, const char *variant,
                                const char* const* options, size_t options_len);

/**
 * Append an option to the given [RMLVO] builder.
 * @memberof xkb_rmlvo_builder
 *
 * @param[in,out] rmlvo   The builder to modify.
 * @param[in]     option  The name of the option.
 *
 * @returns `true` if the call succeeded, otherwise `false`.
 *
 * @since 1.11.0
 *
 * [RMLVO]: @ref RMLVO-intro
 */
XKB_EXPORT bool
xkb_rmlvo_builder_append_option(struct xkb_rmlvo_builder *rmlvo,
                                const char *option);

/**
 * Take a new reference on a [RMLVO] builder.
 * @memberof xkb_rmlvo_builder
 *
 * @param[in] rmlvo The builder to reference.
 *
 * @returns The passed in builder.
 *
 * @since 1.11.0
 *
 * [RMLVO]: @ref RMLVO-intro
 */
XKB_EXPORT struct xkb_rmlvo_builder *
xkb_rmlvo_builder_ref(struct xkb_rmlvo_builder *rmlvo);

/**
 * Release a reference on a [RMLVO] builder, and possibly free it.
 * @memberof xkb_rmlvo_builder
 *
 * @param[in] rmlvo The builder.  If it is `NULL`, this function does nothing.
 *
 * @since 1.11.0
 *
 * [RMLVO]: @ref RMLVO-intro
 */
XKB_EXPORT void
xkb_rmlvo_builder_unref(struct xkb_rmlvo_builder *rmlvo);

/**
 * @struct xkb_rule_names
 * Names to compile a keymap with, also known as [RMLVO].
 *
 * The names are the common configuration values by which a user picks
 * a keymap.
 *
 * If the entire struct is `NULL`, then each field is taken to be `NULL`.
 * You should prefer passing `NULL` instead of choosing your own defaults.
 *
 * @sa [Introduction to RMLVO][RMLVO]
 * @sa @ref rules-api ""
 *
 * [RMLVO]: @ref RMLVO-intro
 */
struct xkb_rule_names {
    /**
     * The rules file to use. The rules file describes how to interpret
     * the values of the model, layout, variant and options fields.
     *
     * If `NULL` or the empty string `""`, a default value is used.
     * If the `XKB_DEFAULT_RULES` environment variable is set, it is used
     * as the default.  Otherwise the system default is used.
     */
    const char *rules;
    /**
     * The keyboard model by which to interpret keycodes and LEDs.
     *
     * If `NULL` or the empty string `""`, a default value is used.
     * If the `XKB_DEFAULT_MODEL` environment variable is set, it is used
     * as the default.  Otherwise the system default is used.
     */
    const char *model;
    /**
     * A comma separated list of layouts (languages) to include in the
     * keymap.
     *
     * If `NULL` or the empty string `""`, a default value is used.
     * If the `XKB_DEFAULT_LAYOUT` environment variable is set, it is used
     * as the default.  Otherwise the system default is used.
     */
    const char *layout;
    /**
     * A comma separated list of variants, one per layout, which may
     * modify or augment the respective layout in various ways.
     *
     * Generally, should either be empty or have the same number of values
     * as the number of layouts. You may use empty values as in `intl,,neo`.
     *
     * If `NULL` or the empty string `""`, and a default value is also used
     * for the layout, a default value is used.  Otherwise no variant is
     * used.
     * If the `XKB_DEFAULT_VARIANT` environment variable is set, it is used
     * as the default.  Otherwise the system default is used.
     */
    const char *variant;
    /**
     * A comma separated list of options, through which the user specifies
     * non-layout related preferences, like which key combinations are used
     * for switching layouts, or which key is the Compose key.
     *
     * If `NULL`, a default value is used.  If the empty string `""`, no
     * options are used.
     * If the `XKB_DEFAULT_OPTIONS` environment variable is set, it is used
     * as the default.  Otherwise the system default is used.
     *
     * Each option can additionally have a *layout index specifier*, so that it
     * applies only if matching the given layout.  The index is specified by
     * appending `!` immediately after the option name, then the 1-indexed
     * target layout in decimal format: e.g. `ns:option!2`.  When no layout is
     * specified, it matches any layout.
     *
     * @note The layout index specifier is only effectual if the corresponding
     * ruleset has the proper rules to handle the option as *layout-specific*.
     * @note See `rxkb_option_is_layout_specific()` to query whether an option
     * supports the layout-specific feature.
     *
     * @since 1.11.0: Layout index specifier using `!`.
     */
    const char *options;
};

/**
 * @struct xkb_component_names
 * Keymap components, also known as [KcCGST].
 *
 * The components are the result of the [RMLVO] resolution.
 *
 * @sa [Introduction to RMLVO][RMLVO]
 * @sa [Introduction to KcCGST][KcCGST]
 * @sa @ref rules-api ""
 *
 * [RMLVO]: @ref RMLVO-intro
 * [KcCGST]: @ref KcCGST-intro
 */
struct xkb_component_names {
    /**
     * Name of the [keycodes] component.
     *
     * @sa @ref the-xkb_keycodes-section ""
     *
     * [keycodes]: @ref config-keycodes-def
     */
    char *keycodes;
    /**
     * Name of the [compatibility] component.
     *
     * @sa @ref the-xkb_compat-section ""
     *
     * [compatibility]: @ref config-compat-def
     */
    char *compatibility;
    /**
     * Name of the [geometry] component.
     *
     * @sa @ref the-xkb_geometry-section ""
     *
     * [geometry]: @ref config-geometry-def
     */
    char *geometry;
    /**
     * Name of the [symbols] component.
     *
     * @sa @ref the-xkb_symbols-section ""
     *
     * [symbols]: @ref config-symbols-def
     */
    char *symbols;
    /**
     * Name of the [key types] component.
     *
     * @sa @ref the-xkb_types-section ""
     *
     * [key types]: @ref config-types-def
     */
    char *types;
};

/**
 * Resolve [RMLVO] names to [KcCGST] components.
 * @memberof xkb_component_names
 *
 * This function is used primarily for *debugging*. See
 * `xkb_keymap::xkb_keymap_new_from_names2()` for creating keymaps from
 * [RMLVO] names.
 *
 * @param[in]  context    The context in which to resolve the names.
 * @param[in]  rmlvo_in   The [RMLVO] names to use.
 * @param[out] rmlvo_out  The [RMLVO] names actually used after resolving
 * missing values.
 * @param[out] components_out The [KcCGST] components resulting of the [RMLVO]
 * resolution.
 *
 * @c rmlvo_out and @c components_out can be omitted by using `NULL`, but not
 * both.
 *
 * If @c components_out is not `NULL`, it is filled with dynamically-allocated
 * strings that should be freed by the caller.
 *
 * @returns `true` if the [RMLVO] names could be resolved, `false` otherwise.
 *
 * @sa [Introduction to RMLVO][RMLVO]
 * @sa [Introduction to KcCGST][KcCGST]
 * @sa `struct xkb_rule_names`
 * @sa `struct xkb_component_names`
 * @sa `xkb_keymap::xkb_keymap_new_from_names2()`
 *
 * @since 1.9.0
 *
 * [RMLVO]: @ref RMLVO-intro
 * [KcCGST]: @ref KcCGST-intro
 */
XKB_EXPORT bool
xkb_components_names_from_rules(struct xkb_context *context,
                                const struct xkb_rule_names *rmlvo_in,
                                struct xkb_rule_names *rmlvo_out,
                                struct xkb_component_names *components_out);

/** @} */

/**
 * @defgroup keysyms Keysyms
 * Utility functions related to [*keysyms*](@ref xkb_keysym_t) (short for
 * “key symbols”).
 *
 * @sa @ref keysym-encoding ""
 * @sa @ref predefined-keysyms ""
 *
 * @{
 */

/**
 * @page keysym-transformations Keysym Transformations
 *
 * Keysym translation is subject to several *keysym transformations*,
 * as described in the XKB specification.  These are:
 *
 * <dl>
 * <dt>Capitalization transformation</dt>
 * <dd>
 * If the **Caps Lock** [modifier] is
 * active and was not consumed by the translation process, keysyms
 * are transformed to their upper-case form (if applicable).
 * Similarly, the UTF-8/UTF-32 string produced is capitalized.
 *
 * This is described in:
 * https://www.x.org/releases/current/doc/kbproto/xkbproto.html#Interpreting_the_Lock_Modifier
 * </dd>
 * <dt>Control transformation</dt>
 * <dd>
 * If the **Control** [modifier] is active and was not consumed by the
 * translation process, the string produced is transformed to its matching
 * [ASCII control character]&zwnj; (if applicable). Keysyms are not affected.
 *
 * This is described in:
 * https://www.x.org/releases/current/doc/kbproto/xkbproto.html#Interpreting_the_Control_Modifier
 * </dd>
 * </dl>
 *
 * Each relevant function discusses which transformations it performs.
 *
 * These transformations are not applicable when a key produces multiple
 * keysyms.
 *
 * [modifier]: @ref modifier-def
 * [ASCII control character]: https://en.wikipedia.org/wiki/C0_and_C1_control_codes#ASCII
 */


/**
 * Get the name of a keysym.
 *
 * For a description of how keysyms are named, see @ref xkb_keysym_t.
 *
 * @param[in]  keysym The keysym.
 * @param[out] buffer A string buffer to write the name into.
 * @param[in]  size   Capacity of the buffer.
 *
 * @warning If the buffer passed is too small, the string is truncated
 * (though still `NULL`-terminated); a size of at least 64 bytes is recommended.
 *
 * @returns The number of bytes in the name, excluding the `NULL` byte. If
 * the keysym is invalid, returns -1.
 *
 * You may check if truncation has occurred by comparing the return value
 * with the length of buffer, similarly to the `snprintf(3)` function.
 *
 * @sa `xkb_keysym_t`
 */
XKB_EXPORT int
xkb_keysym_get_name(xkb_keysym_t keysym, char *buffer, size_t size);

/**
 * @enum xkb_keysym_flags
 * Flags for xkb_keysym_from_name().
 */
enum xkb_keysym_flags {
    /** Do not apply any flags. */
    XKB_KEYSYM_NO_FLAGS = 0,
    /** Find keysym by case-insensitive search. */
    XKB_KEYSYM_CASE_INSENSITIVE = (1 << 0)
};

/**
 * Get a keysym from its name.
 *
 * @param[in] name The name of a keysym. See remarks in `xkb_keysym_get_name()`;
 * this function will accept any name returned by that function.
 * @param[in] flags A set of flags controlling how the search is done. If
 * invalid flags are passed, this will fail with `::XKB_KEY_NoSymbol`.
 *
 * If you use the `::XKB_KEYSYM_CASE_INSENSITIVE` flag and two keysym names
 * differ only by case, then the lower-case keysym name is returned.  For
 * instance, for `XKB_KEY_a` and `XKB_KEY_A`, this function would return
 * `XKB_KEY_a` for the case-insensitive search.  If this functionality is needed,
 * it is recommended to first call this function without this flag; and if that
 * fails, only then to try with this flag, while possibly warning the user
 * he had misspelled the name, and might get wrong results.
 *
 * Case folding is done according to the C locale; the current locale is not
 * consulted.
 *
 * @returns The keysym. If the name is invalid, returns `::XKB_KEY_NoSymbol`.
 *
 * @sa `xkb_keysym_t`
 *
 * @since 1.9.0: Enable support for [C0 and C1 control characters] in the Unicode
 * notation.
 *
 * [C0 and C1 control characters]: https://en.wikipedia.org/wiki/C0_and_C1_control_codes
 */
XKB_EXPORT xkb_keysym_t
xkb_keysym_from_name(const char *name, enum xkb_keysym_flags flags);

/**
 * Get the keysym corresponding to a UTF-8 encoded Unicode code point.
 *
 * It may be used iteratively to convert a UTF-8 buffer into an array of
 * keysyms:
 *
 * @figure@figcaption
 * Iterative conversion of a UTF-8 buffer into an array of keysyms
 * @endfigcaption
 * @snippet{trimleft} "test/keysym.c" xkb_utf8_to_keysym-iterative-conversion
 * @endfigure
 *
 * @param[in]  buffer
 *   A buffer to read the UTF-8 encoded code points from, or `NULL`.
 * @param[in]  size
 *   Number of readable bytes in @p buffer; ignored if @p buffer is `NULL`.
 * @param[out] keysym_out
 *   The destination to write the corresponding keysym to.
 *
 * @pre @p keysym_out must be non-`NULL`.
 *
 * @returns The number of consumed bytes (0-4; 0 means an empty input) on
 * success, otherwise a negative value if the input is ill-formed or truncated:
 * e.g. overlong byte sequences, code points beyond `U+10FFFF` or truncated
 * byte sequence.
 *
 * @post @p keysym_out is written either with the keysym corresponding to the
 * Unicode code point at the beginning of @p buffer if any, or with
 * `::XKB_KEY_NoSymbol` if there is no such keysym or if the input is invalid.
 *
 * @warning Use the *return value* rather than the keysym `::XKB_KEY_NoSymbol`
 * as the sentinel for errors, as both invalid input and the valid `U+0000`
 * code point convert to `::XKB_KEY_NoSymbol`.
 *
 * This function is the counterpart of `xkb_keysym_to_utf8()`. In cases
 * where a single code point corresponds to multiple keysyms, it writes
 * the keysym with the lowest value to @p keysym_out.
 *
 * Unicode code points which do not have a special (legacy) keysym
 * encoding use a [direct encoding scheme](@ref unicode-keysyms).
 * These keysyms don’t usually have an associated keysym constant (`XKB_KEY_*`).
 *
 * @sa `xkb_keysym_to_utf8()`
 * @sa `xkb_utf32_to_keysym()`
 * @sa @ref keysym-encoding ""
 *
 * @since 1.14.0
 */
XKB_EXPORT int
xkb_utf8_to_keysym(const char *buffer, size_t size, xkb_keysym_t *keysym_out);

/**
 * Get the Unicode/UTF-8 representation of a keysym.
 *
 * @param[in]  keysym The keysym.
 * @param[out] buffer A buffer to write the UTF-8 string into.
 * @param[in]  size   Capacity of @p buffer.  Must be at least 5.
 *
 * @returns The number of bytes written to the buffer (including the
 * terminating byte).  If the keysym does not have a Unicode
 * representation, returns 0.  If the buffer is too small, returns -1.
 *
 * This function does not perform any @ref keysym-transformations.
 * Therefore, prefer to use `xkb_state::xkb_state_key_get_utf8()` if possible.
 *
 * @sa `xkb_state::xkb_state_key_get_utf8()`
 * @sa `xkb_utf8_to_keysym()`
 * @sa `xkb_keysym_to_utf32()`
 */
XKB_EXPORT int
xkb_keysym_to_utf8(xkb_keysym_t keysym, char *buffer, size_t size);

/**
 * Get the Unicode/UTF-32 representation of a keysym.
 *
 * @returns The Unicode/UTF-32 representation of keysym, which is also
 * compatible with UCS-4.  If the keysym does not have a Unicode
 * representation, returns 0.
 *
 * This function does not perform any @ref keysym-transformations.
 * Therefore, prefer to use `xkb_state::xkb_state_key_get_utf32()` if possible.
 *
 * @sa `xkb_state::xkb_state_key_get_utf32()`
 * @sa `xkb_utf32_to_keysym()`
 * @sa `xkb_keysym_to_utf8()`
 */
XKB_EXPORT uint32_t
xkb_keysym_to_utf32(xkb_keysym_t keysym);

/**
 * Get the keysym corresponding to a Unicode/UTF-32 codepoint.
 *
 * @returns The keysym corresponding to the specified Unicode
 * codepoint, or `::XKB_KEY_NoSymbol` if there is none.
 *
 * This function is the inverse of `xkb_keysym_to_utf32()`. In cases
 * where a single codepoint corresponds to multiple keysyms, returns
 * the keysym with the lowest value.
 *
 * Unicode codepoints which do not have a special (legacy) keysym
 * encoding use a direct encoding scheme. These keysyms don’t usually
 * have an associated keysym constant (`XKB_KEY_*`).
 *
 * @sa `xkb_keysym_to_utf32()`
 * @sa `xkb_utf8_to_keysym()`
 *
 * @since 1.0.0: Initial implementation.
 * @since 1.9.0: Enable support for all noncharacters.
 */
XKB_EXPORT xkb_keysym_t
xkb_utf32_to_keysym(uint32_t codepoint);

/**
 * Convert a keysym to its *uppercase* form.
 *
 * If there is no such form, the keysym is returned unchanged.
 *
 * The conversion rules are the *simple* (i.e. one-to-one) Unicode case
 * mappings (with some exceptions, see hereinafter) and do not depend
 * on the locale. If you need the special case mappings (i.e. not
 * one-to-one or locale-dependent), prefer to work with the Unicode
 * representation instead, when possible.
 *
 * Exceptions to the Unicode mappings:
 *
 * | Lower keysym | Lower letter | Upper keysym | Upper letter | Comment |
 * | ------------ | ------------ | ------------ | ------------ | ------- |
 * | `ssharp`     | `U+00DF`: ß  | `SSHARP`     | `U+1E9E`: ẞ  | [Council for German Orthography] |
 *
 * [Council for German Orthography]: https://www.rechtschreibrat.com/regeln-und-woerterverzeichnis/
 *
 * @since 0.8.0: Initial implementation, based on `libX11`.
 * @since 1.8.0: Use Unicode 16.0 mappings for complete Unicode coverage.
 * @since 1.12.0: Update to Unicode 17.0.
 */
XKB_EXPORT xkb_keysym_t
xkb_keysym_to_upper(xkb_keysym_t keysym);

/**
 * Convert a keysym to its *lowercase* form.
 *
 * If there is no such form, the keysym is returned unchanged.
 *
 * The conversion rules are the *simple* (i.e. one-to-one) Unicode case
 * mappings and do not depend on the locale. If you need the special
 * case mappings (i.e. not one-to-one or locale-dependent), prefer to
 * work with the Unicode representation instead, when possible.
 *
 * @since 0.8.0: Initial implementation, based on `libX11`.
 * @since 1.8.0: Use Unicode 16.0 mappings for complete Unicode coverage.
 * @since 1.12.0: Update to Unicode 17.0.
 */
XKB_EXPORT xkb_keysym_t
xkb_keysym_to_lower(xkb_keysym_t keysym);

/** @} */

/**
 * @defgroup context Library Context
 * Creating, destroying and using library contexts.
 *
 * Every keymap compilation request must have a context associated with
 * it.  The context keeps around state such as the include path.
 *
 * @{
 */

/**
 * @page envvars Environment Variables
 *
 * The user may set some environment variables which affect the library:
 *
 * - `XKB_CONFIG_ROOT`, `XKB_CONFIG_UNVERSIONED_EXTENSIONS_PATH`,
 *   `XKB_CONFIG_VERSIONED_EXTENSIONS_PATH`, `XKB_CONFIG_EXTRA_PATH`,
 *   `XDG_CONFIG_DIR`, `HOME` - see @ref include-path.
 * - `XKB_LOG_LEVEL` - see `xkb_context::xkb_context_set_log_level()`.
 * - `XKB_LOG_VERBOSITY` - see `xkb_context::xkb_context_set_log_verbosity()`.
 * - `XKB_DEFAULT_RULES`, `XKB_DEFAULT_MODEL`, `XKB_DEFAULT_LAYOUT`,
 *   `XKB_DEFAULT_VARIANT`, `XKB_DEFAULT_OPTIONS` - see `xkb_rule_names`.
 */

/**
 * @enum xkb_context_flags
 * Flags for context creation.
 */
enum xkb_context_flags {
    /** Do not apply any context flags. */
    XKB_CONTEXT_NO_FLAGS = 0,
    /**
     * Create this context with an empty include path.
     *
     * This may be useful e.g.:
     * - to have full control over the included paths;
     * - for clients that do not need to access the XKB directories, e.g.
     *   if only retrieving keymap from the Wayland or X server. It avoids
     *   potential issues with directory access permissions.
     */
    XKB_CONTEXT_NO_DEFAULT_INCLUDES = (1 << 0),
    /**
     * Don’t take RMLVO names from the environment.
     *
     * @since 0.3.0
     */
    XKB_CONTEXT_NO_ENVIRONMENT_NAMES = (1 << 1),
    /**
     * Disable the use of secure_getenv for this context, so that privileged
     * processes can use environment variables. Client uses at their own risk.
     *
     * @since 1.5.0
     */
    XKB_CONTEXT_NO_SECURE_GETENV = (1 << 2)
};

/**
 * Create a new context.
 * @memberof xkb_context
 *
 * @param[in] flags Optional flags for the context, or 0.
 *
 * @returns A new context, or `NULL` on failure.
 */
XKB_EXPORT struct xkb_context *
xkb_context_new(enum xkb_context_flags flags);

/**
 * Take a new reference on a context.
 * @memberof xkb_context
 *
 * @param[in] context The context object.
 *
 * @returns The passed in context.
 */
XKB_EXPORT struct xkb_context *
xkb_context_ref(struct xkb_context *context);

/**
 * Release a reference on a context, and possibly free it.
 * @memberof xkb_context
 *
 * @param[in] context The context.  If it is `NULL`, this function does nothing.
 */
XKB_EXPORT void
xkb_context_unref(struct xkb_context *context);

/**
 * Store custom user data in the context.
 * @memberof xkb_context
 *
 * This may be useful in conjunction with `xkb_context_set_log_fn()`
 * or other callbacks.
 *
 * @param[in,out] context
 *   The context object.
 * @param[in] user_data
 *   User data object.
 *   @transfer_borrowed{@p *context}
 */
XKB_EXPORT void
xkb_context_set_user_data(struct xkb_context *context, void *user_data);

/**
 * Retrieves stored user data from the context.
 * @memberof xkb_context
 *
 * @param[in] context The context object.
 *
 * @returns **[Borrowed](@ref transfer-retained)** stored user data.  If the user
 * data wasn’t set, or the passed-in context is `NULL`, returns `NULL`.
 *
 * This may be useful to access private user data from callbacks like a
 * custom logging function.
 **/
XKB_EXPORT void *
xkb_context_get_user_data(struct xkb_context *context);

/** @} */

/**
 * @defgroup include-path Include Paths
 * Manipulating the include paths in a context.
 *
 * The include paths are the file-system paths that are searched when an
 * include statement is encountered during keymap compilation.
 *
 * The default include paths are, in that lookup order:
 *
 * <dl>
 * <dt>User</dt>
 * <dd>
 * - The path `$XDG_CONFIG_HOME/xkb`, where `$XDG_CONFIG_HOME` is the value of
 *   the environment variable `XDG_CONFIG_HOME`, with the usual fallback to
 *   `$HOME/.config/` if unset.
 *
 *   See @ref custom-configuration "" for further information.
 * - @deprecated The *legacy* path `$HOME/.xkb`, where `$HOME` is the value of
 *   the environment variable `HOME`.
 *   <!-- [HACK] blank required by Doxygen -->
 *
 * </dd>
 * <dt>System</dt>
 * <dd>
 * - The `XKB_CONFIG_EXTRA_PATH` environment variable, if defined, otherwise the
 *   system configuration directory, defined at library configuration time
 *   (usually `/etc/xkb`).
 *
 *   One can adapt the @ref custom-configuration "" instructions by replacing
 *   `$XDG_CONFIG_HOME` with the system configuration directory in the
 *   file locations.
 * - Each subdirectory of each XKB extensions directory (versioned, then
 *   unversioned if no corresponding versioned subdirectory), listed in
 *   lexicographic order. The extensions directories are defined by the
 *   environment variables `XKB_CONFIG_VERSIONED_EXTENSIONS_PATH` and
 *   `XKB_CONFIG_UNVERSIONED_EXTENSIONS_PATH` and default to the system XKB
 *   root extensions directories, defined at library configuration time (usually
 *   `/usr/share/xkeyboard-config-<VERSION>.d` and
 *   `/usr/share/xkeyboard-config.d`).
 *
 *   See @ref packaging-keyboard-layouts "" for further information.
 * - The `XKB_CONFIG_ROOT` environment variable, if defined, otherwise
 *   the system XKB root, defined at library configuration time
 *   (usually `/usr/share/xkeyboard-config-<VERSION>` or `/usr/share/X11/xkb`).
 *
 *   @warning Do not modify the system XKB root files, because they will be
 *   overwritten by any update of the `xkeyboard-config`/`xkb-data` package.
 * - Since 1.12.2: if the previous path failed, it falls back to the *legacy
 *   X11 path* defined at compilation time (usually `/usr/share/X11/xkb`).
 *   This fallback is skipped if `XKB_CONFIG_ROOT` is explicitly set to an
 *   empty string.
 * </dd>
 * </dl>
 *
 * @{
 */

/**
 * Append a new entry to the context’s include path.
 * @memberof xkb_context
 *
 * @returns 1 on success, or 0 if the include path could not be added or is
 * inaccessible.
 */
XKB_EXPORT int
xkb_context_include_path_append(struct xkb_context *context, const char *path);

/**
 * Append the default include paths to the context’s include path.
 * @memberof xkb_context
 *
 * @returns 1 on success, or 0 if no default include path could be added.
 */
XKB_EXPORT int
xkb_context_include_path_append_default(struct xkb_context *context);

/**
 * Reset the context’s include path to the default.
 * @memberof xkb_context
 *
 * Removes all entries from the context’s include path, and inserts the
 * default paths.
 *
 * @returns 1 on success, or 0 if the primary include path could not be added.
 */
XKB_EXPORT int
xkb_context_include_path_reset_defaults(struct xkb_context *context);

/**
 * Remove all entries from the context’s include path.
 * @memberof xkb_context
 */
XKB_EXPORT void
xkb_context_include_path_clear(struct xkb_context *context);

/**
 * Get the number of paths in the context’s include path.
 * @memberof xkb_context
 */
XKB_EXPORT unsigned int
xkb_context_num_include_paths(struct xkb_context *context);

/**
 * Get a specific include path from the context’s include path.
 * @memberof xkb_context
 *
 * @returns The include path at the specified index.  If the index is
 * invalid, returns `NULL`.
 */
XKB_EXPORT const char *
xkb_context_include_path_get(struct xkb_context *context, unsigned int index);

/** @} */

/**
 * @defgroup logging Logging Handling
 * Manipulating how logging from this library is handled.
 *
 * @{
 */

/**
 * @enum xkb_log_level
 * Specifies a logging level.
 */
enum xkb_log_level {
    XKB_LOG_LEVEL_CRITICAL = 10, /**< Log critical internal errors only. */
    XKB_LOG_LEVEL_ERROR = 20,    /**< Log all errors. */
    XKB_LOG_LEVEL_WARNING = 30,  /**< Log warnings and errors. */
    XKB_LOG_LEVEL_INFO = 40,     /**< Log information, warnings, and errors. */
    XKB_LOG_LEVEL_DEBUG = 50     /**< Log everything. */
};

/**
 * Set the current logging level.
 * @memberof xkb_context
 *
 * @param[in,out] context The context in which to set the logging level.
 * @param[in]     level   The logging level to use.  Only messages from this
 *                        level and below will be logged.
 *
 * The default level is `::XKB_LOG_LEVEL_ERROR`.  The environment variable
 * `XKB_LOG_LEVEL`, if set in the time the context was created, overrides the
 * default value.  It may be specified as a level number or name.
 */
XKB_EXPORT void
xkb_context_set_log_level(struct xkb_context *context,
                          enum xkb_log_level level);

/**
 * Get the current logging level.
 * @memberof xkb_context
 */
XKB_EXPORT enum xkb_log_level
xkb_context_get_log_level(struct xkb_context *context);

/**
 * Sets the current logging verbosity.
 * @memberof xkb_context
 *
 * The library can generate a number of warnings which are not helpful to
 * ordinary users of the library.  The verbosity may be increased if more
 * information is desired (e.g. when developing a new keymap).
 *
 * The default verbosity is 0.  The environment variable `XKB_LOG_VERBOSITY`,
 * if set in the time the context was created, overrides the default value.
 *
 * @param[in,out] context   The context in which to use the set verbosity.
 * @param[in]     verbosity The verbosity to use.  Currently used values are
 * 1 to 10, higher values being more verbose.  0 would result in no verbose
 * messages being logged.
 *
 * Most verbose messages are of level `::XKB_LOG_LEVEL_WARNING` or lower.
 */
XKB_EXPORT void
xkb_context_set_log_verbosity(struct xkb_context *context, int verbosity);

/**
 * Get the current logging verbosity of the context.
 * @memberof xkb_context
 */
XKB_EXPORT int
xkb_context_get_log_verbosity(struct xkb_context *context);

/**
 * A custom function to handle logging messages.
 * @memberof xkb_context
 *
 * @param[in,out] context
 *   The context in which the logging message was emitted.
 *   @transfer_borrowed{@p *context}
 * @param[in] level
 *   The logging level of the message.
 * @param[in] format
 *   The format string, as in `vprintf(3)`.
 * @param[in] args
 *   The variable argument list for @a format, as in `vprintf(3)`.
 *
 * You may use `xkb_context::xkb_context_set_user_data()` on the context, and
 * then call `xkb_context::xkb_context_get_user_data()` from within this
 * function to provide it with additional private context.
 *
 * @sa `xkb_context::xkb_context_set_log_fn()`
 * @sa `xkb_context::xkb_context_set_user_data()`
 * @sa `xkb_context::xkb_context_get_user_data()`
 *
 * @since 1.14.0
 */
typedef void (*xkb_context_log_fn_t)(struct xkb_context *context,
                                     enum xkb_log_level level,
                                     const char *format,
                                     va_list args);

/**
 * Set a custom function to handle logging messages.
 * @memberof xkb_context
 *
 * @param[in,out] context
 *   The context in which to use the set logging function.
 * @param[in]     log_fn
 *   The function that will be called for logging messages.
 *   Passing `NULL` restores the default function, which logs to stderr.
 *   @transfer_borrowed{@p *context}
 *
 * By default, log messages from this library are printed to stderr.  This
 * function allows you to replace the default behavior with a custom
 * handler.  The handler is only called with messages which match the
 * current logging level and verbosity settings for the context.
 * level is the logging level of the message.  @a format and @a args are
 * the same as in the `vprintf(3)` function.
 *
 * You may use `xkb_context::xkb_context_set_user_data()` on the context, and
 * then call `xkb_context::xkb_context_get_user_data()` from within the logging
 * function to provide it with additional private context.
 *
 * @sa `xkb_context_log_fn_t`
 */
XKB_EXPORT void
xkb_context_set_log_fn(struct xkb_context *context,
                       xkb_context_log_fn_t log_fn);

/** @} */

/**
 * @defgroup keymap Keymap
 * Keyboard keymap.
 *
 * @snippet{doc} doc/keymap-text-format-v1-v2.md keymap-definition
 */

/**
 * @defgroup keymap-creation Keymap Creation
 * @ingroup keymap
 * Creating and destroying keymaps.
 *
 * @{
 */

/**
 * @enum xkb_keymap_compile_flags
 * Flags for keymap compilation.
 */
enum xkb_keymap_compile_flags {
    /** Do not apply any flags. */
    XKB_KEYMAP_COMPILE_NO_FLAGS = 0,
    /**
     * Make the parser operate in *strict* mode.
     *
     * This is useful mainly for debugging.
     *
     * When this flag is set, the following will raise an error:
     * - field type mismatch (e.g. a number instead of a string)
     * - unknown global variable
     * - unknown statement field
     * - unknown declaration
     * - unknown compound statement
     * - unknown action/action parameter
     * - invalid action parameter value
     *
     * @since 1.14.0
     */
    XKB_KEYMAP_COMPILE_STRICT_MODE = (1 << 0)
};

/**
 * @defgroup keymap-formats Keymap formats
 * @ingroup keymap-creation
 * @ingroup keymap-serialization
 * @brief Keymap formats for parsing and serializing keymaps
 * <!-- this group enables displaying keymap formats in multiple groups -->
 *
 * @{
 */

/**
 * @enum xkb_keymap_format
 * The possible keymap formats.
 *
 * See @ref keymap-text-format-v1-v2 "" for the complete description of the
 * formats and @ref keymap-support "" for detailed differences between the
 * formats.
 *
 * @remark A keymap can be parsed in one format and serialized in another,
 * thanks to automatic fallback mechanisms.
 *
 * <table>
 * <caption>
 * Keymap format to use depending on the target protocol
 * </caption>
 * <thead>
 * <tr>
 * <th colspan="2">Protocol</th>
 * <th colspan="2">xkbcommon keymap format</th>
 * </tr>
 * <tr>
 * <th>Name</th>
 * <th>Keymap format</th>
 * <th>Parsing</th>
 * <th>Serialization</th>
 * </tr>
 * </thead>
 * <tbody>
 * <tr>
 * <th>X11</th>
 * <td>XKB</td>
 * <td>
 * `::XKB_KEYMAP_FORMAT_TEXT_V1`
 * </td>
 * <td>
 * *Always* use `::XKB_KEYMAP_FORMAT_TEXT_V1`, since the other formats are
 * incompatible.
 * </td>
 * </tr>
 * <tr>
 * <th>Wayland</th>
 * <td><code>[xkb_v1]</code></td>
 * <td>
 * <dl>
 * <dt>Wayland compositors<dt>
 * <dd>
 * The format depends on the keyboard layout database (usually [xkeyboard-config]).
 * Note that since v2 is a superset of v1, compositors are encouraged to use
 * `::XKB_KEYMAP_FORMAT_TEXT_V2` whenever possible.
 * </dd>
 * <dt>Client apps</dt>
 * <dd>
 * Clients should use `::XKB_KEYMAP_FORMAT_TEXT_V1` to parse the keymap sent
 * by a Wayland compositor, at least until `::XKB_KEYMAP_FORMAT_TEXT_V2`
 * stabilizes.
 * </dd>
 * </td>
 * <td>
 * At the time of writing (July 2025), the Wayland <code>[xkb_v1]</code> keymap
 * format is only defined as “libxkbcommon compatible”. In theory it enables
 * flexibility, but the set of supported features varies depending on the
 * xkbcommon version and xkbcommon keymap format used. Unfortunately there
 * is currently no Wayland API for keymap format *negotiation*.
 *
 * Therefore the **recommended** serialization format is
 * `::XKB_KEYMAP_FORMAT_TEXT_V1`, in order to ensure maximum compatibility for
 * interchange.
 *
 * Serializing using `::XKB_KEYMAP_FORMAT_TEXT_V2` should be considered
 * **experimental**, as some clients may fail to parse the resulting string.
 * </td>
 * </tr>
 * </tbody>
 * </table>
 *
 * [xkb_v1]: https://wayland.freedesktop.org/docs/html/apa.html#protocol-spec-wl_keyboard-enum-keymap_format
 * [xkeyboard-config]: https://gitlab.freedesktop.org/xkeyboard-config/xkeyboard-config
 */
enum xkb_keymap_format {
    /**
     * The classic XKB text format, as generated by `xkbcomp -xkb`.
     *
     * @important This format should *always* be used when *serializing* a
     * keymap for **X11**.
     *
     * @important For the **Wayland** <code>[xkb_v1]</code> format, it is
     * advised to use this format as well for serializing, in order to ensure
     * maximum compatibility for interchange.
     *
     * @note In case serializing a keymap with *more than 4 layouts*, use
     * `xkb_keymap::xkb_keymap_serialize()` and select the layouts to serialize
     * using `xkb_keymap_serialize_config::layouts`.
     *
     * [xkb_v1]: https://wayland.freedesktop.org/docs/html/apa.html#protocol-spec-wl_keyboard-enum-keymap_format
     */
    XKB_KEYMAP_FORMAT_TEXT_V1 = 1,
    /**
     * Xkbcommon extensions of the classic XKB text format, **incompatible with
     * X11**.
     *
     * @important Do *not* use when *serializing* a keymap for **X11**
     * (incompatible).
     *
     * @important Considered *experimental* when *serializing* for **Wayland**:
     * at the time of writing (July 2025), there is only one XKB keymap format
     * <code>[xkb_v1]</code> in Wayland and no Wayland API for keymap format
     * *negotiation*, so the clients may not be able to parse the keymap if it
     * uses v2-specific features. Therefore a compositor may *parse* keymaps
     * using `::XKB_KEYMAP_FORMAT_TEXT_V2` but it should serialize them using
     * `::XKB_KEYMAP_FORMAT_TEXT_V1` and rely on the automatic *fallback*
     * mechanisms.
     *
     * @since 1.11.0
     *
     * [xkb_v1]: https://wayland.freedesktop.org/docs/html/apa.html#protocol-spec-wl_keyboard-enum-keymap_format
     */
    XKB_KEYMAP_FORMAT_TEXT_V2 = 2
};

/** @} */

/**
 * Create a keymap from a [RMLVO] [builder].
 * @memberof xkb_keymap
 *
 * The primary keymap entry point: creates a new XKB keymap from a set of
 * [RMLVO] \(Rules + Model + Layouts + Variants + Options) names.
 *
 * @param[in] rmlvo   The [RMLVO] [builder] to use.
 * @param[in] format  The text format of the keymap file to compile.
 * @param[in] flags   Optional flags for the keymap, or 0.
 *
 * @returns A keymap compiled according to the [RMLVO] names, or `NULL` if
 * the compilation failed. @transfer_owned{The returned keymap,
 * the `xkb_context` associated with @p rmlvo}
 *
 * @sa `xkb_keymap_new_from_names2()`
 * @sa `struct xkb_rmlvo_builder`
 *
 * @since 1.11.0: Initial implementation.
 * @since 1.14.0: Parser is lenient by default.
 *
 * [RMLVO]: @ref RMLVO-intro
 * [builder]: @ref xkb_rmlvo_builder
 */
XKB_EXPORT struct xkb_keymap *
xkb_keymap_new_from_rmlvo(const struct xkb_rmlvo_builder *rmlvo,
                          enum xkb_keymap_format format,
                          enum xkb_keymap_compile_flags flags);

/**
 * Create a keymap from [RMLVO] names.
 * @memberof xkb_keymap
 *
 * Same as `xkb_keymap_new_from_names2()`, but with the keymap format fixed to:
 * `::XKB_KEYMAP_FORMAT_TEXT_V2`.
 *
 * @deprecated Use `xkb_keymap_new_from_names2()` instead.
 *
 * @sa `xkb_keymap_new_from_names2()`
 * @sa `struct xkb_rule_names`
 * @sa `xkb_keymap_new_from_rmlvo()`
 *
 * @since 1.11.0: Deprecated
 * @since 1.11.0: Use internally `::XKB_KEYMAP_FORMAT_TEXT_V2` instead of
 * `::XKB_KEYMAP_FORMAT_TEXT_V1`
 * @since 1.14.0: Parser is lenient by default.
 *
 * [RMLVO]: @ref RMLVO-intro
 */
XKB_EXPORT struct xkb_keymap *
xkb_keymap_new_from_names(struct xkb_context *context,
                          const struct xkb_rule_names *names,
                          enum xkb_keymap_compile_flags flags);

/**
 * Create a keymap from [RMLVO] names.
 * @memberof xkb_keymap
 *
 * The primary keymap entry point: creates a new XKB keymap from a set of
 * [RMLVO] \(Rules + Model + Layouts + Variants + Options) names.
 *
 * @param[in] context
 *   The context in which to create the keymap.
 *   @transfer_owned{the returned keymap}
 * @param[in] names
 *   The [RMLVO] names to use.  See `xkb_rule_names`.
 * @param[in] format
 *   The text format of the keymap file to compile.
 * @param[in] flags
 *   Optional flags for the keymap, or 0.
 *
 * @returns A keymap compiled according to the [RMLVO] names, or `NULL` if
 * the compilation failed.
 *
 * @sa `struct xkb_rule_names`
 * @sa `xkb_keymap_new_from_rmlvo()`
 *
 * @since 1.11.0: Initial implementation
 * @since 1.14.0: Parser is lenient by default.
 *
 * [RMLVO]: @ref RMLVO-intro
 */
XKB_EXPORT struct xkb_keymap *
xkb_keymap_new_from_names2(struct xkb_context *context,
                           const struct xkb_rule_names *names,
                           enum xkb_keymap_format format,
                           enum xkb_keymap_compile_flags flags);

/**
 * Create a keymap from a keymap file.
 * @memberof xkb_keymap
 *
 * @param[in] context
 *   The context in which to create the keymap.
 *   @transfer_owned{the returned keymap}
 * @param[in] file
 *   The keymap file to compile.
 * @param[in] format
 *   The text format of the keymap file to compile.
 * @param[in] flags
 *   Optional flags for the keymap, or 0.
 *
 * @returns A keymap compiled from the given XKB keymap file, or `NULL` if
 * the compilation failed.
 *
 * The file must contain a complete keymap.  For example, in the
 * `::XKB_KEYMAP_FORMAT_TEXT_V1` format, this means the file must contain one
 * top level `%xkb_keymap` section, which in turn contains other required
 * sections.
 *
 * @since 1.14.0: Parser is lenient by default.
 */
XKB_EXPORT struct xkb_keymap *
xkb_keymap_new_from_file(struct xkb_context *context, FILE *file,
                         enum xkb_keymap_format format,
                         enum xkb_keymap_compile_flags flags);

/**
 * Create a keymap from a keymap string.
 * @memberof xkb_keymap
 *
 * This is just like `xkb_keymap_new_from_file()`, but instead of a file, gets
 * the keymap as one enormous string.
 *
 * @param[in] context
 *   The context in which to create the keymap.
 *   @transfer_owned{the returned keymap}
 * @param[in] string
 *   A `NUL`-terminated keymap string to compile.
 * @param[in] format
 *   The text format of the keymap file to compile.
 * @param[in] flags
 *   Optional flags for the keymap, or 0.
 *
 * @returns A keymap compiled from the given string, or `NULL` if
 * the compilation failed.
 *
 * @sa `xkb_keymap_new_from_file()`
 *
 * @since 1.14.0: Parser is lenient by default.
 */
XKB_EXPORT struct xkb_keymap *
xkb_keymap_new_from_string(struct xkb_context *context, const char *string,
                           enum xkb_keymap_format format,
                           enum xkb_keymap_compile_flags flags);

/**
 * Create a keymap from a memory buffer.
 * @memberof xkb_keymap
 *
 * This is just like `xkb_keymap_new_from_string()`, but takes a @p length
 * argument so the input string does not have to be zero-terminated.
 *
 * @param[in] context
 *   The context in which to create the keymap.
 *   @transfer_owned{the returned keymap}
 * @param[in] buffer
 *   A keymap buffer to compile.
 * @param[in] length
 *   The length of @p buffer.
 * @param[in] format
 *   The text format of the keymap file to compile.
 * @param[in] flags
 *   Optional flags for the keymap, or 0.
 *
 * @returns A keymap compiled from the given buffer, or `NULL` if
 * the compilation failed.
 *
 * @sa `xkb_keymap_new_from_string()`
 *
 * @since 0.3.0: Initial implementation
 * @since 1.14.0: Parser is lenient by default.
 */
XKB_EXPORT struct xkb_keymap *
xkb_keymap_new_from_buffer(struct xkb_context *context, const char *buffer,
                           size_t length, enum xkb_keymap_format format,
                           enum xkb_keymap_compile_flags flags);

/**
 * Take a new reference on a keymap.
 * @memberof xkb_keymap
 *
 * @returns The passed in keymap.
 */
XKB_EXPORT struct xkb_keymap *
xkb_keymap_ref(struct xkb_keymap *keymap);

/**
 * Release a reference on a keymap, and possibly free it.
 * @memberof xkb_keymap
 *
 * @param[in] keymap The keymap.  If it is `NULL`, this function does nothing.
 */
XKB_EXPORT void
xkb_keymap_unref(struct xkb_keymap *keymap);

/** @} */

/**
 * @defgroup keymap-serialization Keymap Serialization
 * @ingroup keymap
 * Serializing keymaps.
 *
 * @{
 */

/**
 * Get the keymap as a string in the format from which it was created.
 * @sa `xkb_keymap::xkb_keymap_get_as_string()`
 **/
#define XKB_KEYMAP_USE_ORIGINAL_FORMAT ((enum xkb_keymap_format) -1)

/**
 * @enum xkb_keymap_serialize_flags
 * Flags to control keymap serialization.
 *
 * @since 1.12.0
 */
enum xkb_keymap_serialize_flags {
    /**
     * Do not apply any flags
     *
     * @since 1.12.0
     */
    XKB_KEYMAP_SERIALIZE_NO_FLAGS = 0,
    /**
     * Enable pretty-printing
     *
     * @since 1.12.0
     */
    XKB_KEYMAP_SERIALIZE_PRETTY = (1 << 0),
    /**
     * Do not drop unused bits (key types, compatibility entries)
     *
     * @since 1.12.0
     */
    XKB_KEYMAP_SERIALIZE_KEEP_UNUSED = (1 << 1),
    /**
     * Make the serializer operate in *strict* mode.
     *
     * This is useful mainly for debugging.
     *
     * When this flag is set, the following will raise an error:
     * - Exceeded layout count for the corresponding format
     *   (see `::XKB_ERROR_LAYOUT_COUNT_LIMIT_EXCEEDED`)
     *
     * @since 1.14.0
     */
    XKB_KEYMAP_SERIALIZE_STRICT_MODE = (1 << 2),
    /**
     * Force default values to be explicit.
     *
     * This is useful mainly for debugging.
     *
     * @since 1.14.0
     */
    XKB_KEYMAP_SERIALIZE_EXPLICIT_DEFAULT_VALUES = (1 << 3),
    /**
     * Force [virtual modifier] encoding to be explicit.
     *
     * This is useful mainly for debugging.
     *
     * @since 1.14.0
     *
     * [virtual modifier]: @ref virtual-modifier-def
     */
    XKB_KEYMAP_SERIALIZE_EXPLICIT_VMODS = (1 << 4),
    /**
     * Force key values to be explicit.
     *
     * This is useful mainly for debugging, as it may increase considerably
     * the size of the serialization.
     *
     * @since 1.14.0
     */
    XKB_KEYMAP_SERIALIZE_EXPLICIT_KEY_VALUES = (1 << 5)
};

/**
 * @struct xkb_keymap_serialize_config
 * @ingroup abi-struct-contract
 *
 * Serialization configuration for `xkb_keymap::xkb_keymap_serialize()`.
 *
 * @note This struct uses a **size-based versioning**;
 * see @ref abi-struct-contract for further details.
 *
 * @sa `struct xkb_keymap_serialize_result`
 *
 * @since 1.14.0
 */
struct xkb_keymap_serialize_config {
    /**
     * Size of this structure in bytes.
     *
     * @sa @ref abi-struct-contract
     *
     * @since 1.14.0
     */
    uint32_t size;
    /**
     * Mask of [serialization flags].
     *
     * @pre Value must be a mask of the enumerators of
     * `enum xkb_keymap_serialize_flags`.
     *
     * @par Default
     * `0`: `::XKB_KEYMAP_SERIALIZE_NO_FLAGS`
     *
     * @since 1.14.0
     *
     * [serialization flags]: @ref xkb_keymap_serialize_flags
     */
    uint32_t flags;
    /**
     * Target [keymap format].
     *
     * @pre Value must be a valid enumerator of `enum xkb_keymap_format`,
     * or `::XKB_KEYMAP_USE_ORIGINAL_FORMAT`.
     *
     * @since 1.14.0
     *
     * [keymap format]: @ref xkb_keymap_format
     */
    uint32_t format;
    /**
     * [Mask of layouts] to serialize.
     *
     * If `0`, then all the keymap layouts are serialized.
     *
     * @sa `xkb_layout_mask_t`
     *
     * @since 1.14.0
     *
     * [Mask of layouts]: @ref xkb_layout_mask_t
     */
    xkb_layout_mask_t layouts;
};

/**
 * @struct xkb_keymap_serialize_result
 * @ingroup abi-struct-contract
 *
 * Result of `xkb_keymap::xkb_keymap_serialize()`.
 *
 * @note This struct uses a **size-based versioning**;
 * see @ref abi-struct-contract for further details.
 *
 * @sa `struct xkb_keymap_serialize_config`
 *
 * @since 1.14.0
 */
struct xkb_keymap_serialize_result {
    /**
     * Size of this structure in bytes.
     *
     * @sa @ref abi-struct-contract
     *
     * @since 1.14.0
     */
    uint32_t size;
    /**
     * Mask of the original layouts actually included in #serialized.
     *
     * Valid only if the function returns `::XKB_SUCCESS`; otherwise unspecified.
     *
     * @sa `xkb_keymap_serialize_config::layouts`
     *
     * @since 1.14.0
     */
    xkb_layout_mask_t layouts;
    /**
     * A newly *allocated* keymap serialization, or `NULL` on failure.
     *
     * The caller of `xkb_keymap::xkb_keymap_serialize()` must free it.
     *
     * @since 1.14.0
     */
    char *serialized;
    /**
     * Length of #serialized, in bytes, including any terminating `NUL` byte.
     *
     * Valid only if the function returns `::XKB_SUCCESS`; otherwise unspecified.
     *
     * @since 1.14.0
     */
    size_t length;
};

/**
 * Serialize a compiled keymap to a string.
 * @memberof xkb_keymap
 *
 * On success, returns a newly *allocated* serialized keymap in
 * [`result->serialized`][serialized], together with additional metadata.
 * It is suitable to use with `xkb_keymap_new_from_string()`.
 *
 * Use this function instead of `xkb_keymap_get_as_string()` or
 * `xkb_keymap_get_as_string2()` when more control on serializing
 * or its result is required.
 *
 * @note This function enables to serialize an X11-<em>incompatible</em> keymap
 * with more than 4 layouts to an X11-<em>compatible</em> keymap with up to 4
 * layouts:
 * - set [`config->format`][format] to `::XKB_KEYMAP_FORMAT_TEXT_V1`,
 * - set up to 4 bits in [`config->layouts`][layouts] to select a subset of
 *   layouts to serialized.
 *
 * @param[in]     keymap   The keymap to serialize.
 * @param[in]     config   Configuration guiding the serialization.
 * @param[in,out] result   Result of the serialization.
 *
 * @pre @p config must point to a zero-initialized struct with
 * [`size`](@ref xkb_keymap_serialize_config::size) set per
 * @ref abi-struct-contract.
 *
 * @pre @p result must point to a zero-initialized struct with
 * [`size`](@ref xkb_keymap_serialize_result::size) set per
 * @ref abi-struct-contract.
 *
 * @invariant The library writes only to fields of @p result that fall
 * within [`result->size`](@ref xkb_keymap_serialize_result::size).
 *
 * @post If the return value is `::XKB_SUCCESS`, the caller is responsible
 * for freeing [`result->serialized`][serialized].
 *
 * @post Otherwise, [`result->serialized`][serialized] is set to `NULL` and
 * all fields of @p result beyond it are left unspecified.
 *
 * @returns `::XKB_SUCCESS` on success; otherwise an [error code].
 * Possible errors are:
 * - Errors from ABI @ref abi-struct-resolution.
 * - `::XKB_ERROR_ALLOCATION_FAILURE`
 * - `::XKB_ERROR_UNSUPPORTED_KEYMAP_SERIALIZATION_FLAGS`
 * - ::`XKB_ERROR_UNSUPPORTED_KEYMAP_FORMAT`
 * - `::XKB_ERROR_OUT_OF_KEYMAP_RANGE_LAYOUT`
 * - `::XKB_ERROR_LAYOUT_COUNT_LIMIT_EXCEEDED`
 *
 * @since 1.14.0
 *
 * [format]: @ref xkb_keymap_serialize_config::format
 * [layouts]: @ref xkb_keymap_serialize_config::layouts
 * [serialized]: @ref xkb_keymap_serialize_result::serialized
 *
 * [error code]: @ref xkb_status
 */
XKB_EXPORT enum xkb_status
xkb_keymap_serialize(const struct xkb_keymap *keymap,
                     const struct xkb_keymap_serialize_config *config,
                     struct xkb_keymap_serialize_result *result);

/**
 * Get the compiled keymap as a string.
 * @memberof xkb_keymap
 *
 * Same as `xkb_keymap::xkb_keymap_get_as_string2()` using
 * `::XKB_KEYMAP_SERIALIZE_NO_FLAGS`.
 *
 * @sa `xkb_keymap::xkb_keymap_serialize()`
 * @sa `xkb_keymap::xkb_keymap_get_as_string2()`
 *
 * @since 1.12.0: Drop unused types and compatibility entries and do not
 * pretty-print.
 */
XKB_EXPORT char *
xkb_keymap_get_as_string(struct xkb_keymap *keymap,
                         enum xkb_keymap_format format);

/**
 * Get the compiled keymap as a string.
 * @memberof xkb_keymap
 *
 * @param[in] keymap
 *   The keymap to get as a string.<br/>
 *   @transfer_legacy_immutable_call{keymap}
 * @param[in] format The keymap format to use for the string.  You can pass
 * in the special value `::XKB_KEYMAP_USE_ORIGINAL_FORMAT` to use the format
 * from which the keymap was originally created. When used as an *interchange*
 * format such as Wayland <code>[xkb_v1]</code>, the format should be explicit.
 * @param[in] flags  Optional flags to control the serialization, or 0.
 *
 * @returns The keymap as a `NULL`-terminated string, or `NULL` if unsuccessful.
 *
 * @transfer_owned_allocated{string}
 *
 * The returned string may be fed back into `xkb_keymap_new_from_string()`
 * to get the exact same keymap (possibly in another process, etc.).
 *
 * @sa `xkb_keymap_serialize()`
 * @sa `xkb_keymap_get_as_string()`
 * @sa `xkb_keymap_new_from_string()`
 *
 * @since 1.12.0
 *
 * [xkb_v1]: https://wayland.freedesktop.org/docs/html/apa.html#protocol-spec-wl_keyboard-enum-keymap_format
 */
XKB_EXPORT char *
xkb_keymap_get_as_string2(struct xkb_keymap *keymap,
                          enum xkb_keymap_format format,
                          enum xkb_keymap_serialize_flags flags);

/** @} */

/**
 * @defgroup keymap-components Keymap Components
 * @ingroup keymap
 * Enumeration of state components in a keymap.
 *
 * @{
 */

/**
 * Get the minimum keycode in the keymap.
 * @memberof xkb_keymap
 *
 * @param[in] keymap
 *   The keymap to query.<br/>
 *   @transfer_legacy_immutable_call{keymap}
 *
 * @sa `xkb_keycode_t`
 *
 * @since 0.3.1
 */
XKB_EXPORT xkb_keycode_t
xkb_keymap_min_keycode(struct xkb_keymap *keymap);

/**
 * Get the maximum keycode in the keymap.
 * @memberof xkb_keymap
 *
 * @param[in] keymap
 *   The keymap to query.<br/>
 *   @transfer_legacy_immutable_call{keymap}
 *
 * @sa `xkb_keycode_t`
 *
 * @since 0.3.1
 */
XKB_EXPORT xkb_keycode_t
xkb_keymap_max_keycode(struct xkb_keymap *keymap);

/**
 * @struct xkb_keymap_key_iterator
 * Iterator over a keymap’s keys.
 *
 * @warning This struct should be considered **opaque:**
 * *do not inspect nor modify its fields!*
 *
 * @transient_single_ownership{xkb_keymap_key_iterator,xkb_keymap}
 *
 * @sa `xkb_keycode_t`
 * @sa `xkb_keymap_key_iterator_init()`
 *
 * @since 1.14.0
 */
struct xkb_keymap_key_iterator {
    /**
     * @private
     * @opaque_field
     */
    const void *opaque0;
    /**
     * @private
     * @opaque_field
     */
    const void *opaque1;
};

/**
 * @enum xkb_keymap_key_iterator_flags
 * Flags for `xkb_keymap_key_iterator_config::flags`.
 *
 * @since 1.14.0
 */
enum xkb_keymap_key_iterator_flags {
    /**
     * Do not apply any flags:
     * - iterate keys in *ascending* order;
     * - iterate only *bound* keys, i.e. keys with some group.
     *
     * @since 1.14.0
     */
    XKB_KEYMAP_KEY_ITERATOR_NO_FLAGS = 0,
    /**
     * Iterate keys in *descending* order.
     *
     * @since 1.14.0
     */
    XKB_KEYMAP_KEY_ITERATOR_DESCENDING_ORDER = (1 << 0),
    /**
     * @parblock
     * Iterate all keys, including *unbound* keys, i.e. keys with no groups.
     * @endparblock
     *
     * @since 1.14.0
     */
    XKB_KEYMAP_KEY_ITERATOR_INCLUDE_UNBOUND = (1 << 1)
};

/**
 * @struct xkb_keymap_key_iterator_config
 * @ingroup abi-struct-contract
 *
 * Options for initializing an `xkb_keymap_key_iterator`.
 *
 * @note This struct uses a **size-based versioning**;
 * see @ref abi-struct-contract for further details.
 *
 * @sa `xkb_keymap_key_iterator::xkb_keymap_key_iterator_init()`
 *
 * @since 1.14.0
 */
struct xkb_keymap_key_iterator_config {
    /**
     * Size of this structure in bytes.
     *
     * @sa @ref abi-struct-contract
     *
     * @since 1.14.0
     */
    uint32_t size;
    /**
     * [Flags] to control the iterator behavior.
     *
     * @pre Value must be a mask of the enumerators of
     * `enum xkb_keymap_key_iterator_flags`.
     *
     * @par Default
     * `0`: `::XKB_KEYMAP_KEY_ITERATOR_NO_FLAGS`
     *
     * @since 1.14.0
     *
     * [Flags]: @ref xkb_keymap_key_iterator_flags
     */
    uint32_t flags;
    /**
     * [Keycode] to start the iteration from.
     *
     * This field is ignored if set to `0`, in which case it defaults to:
     * - the *highest* keycode defined in the corresponding keymap if `#flags`
     *   contains `::XKB_KEYMAP_KEY_ITERATOR_DESCENDING_ORDER`;
     * - otherwise the *lowest* defined keycode in the keymap.
     *
     * @remark The resulting #start keycode is *not* guaranteed to be returned
     * by `xkb_keymap_key_iterator::xkb_keymap_key_iterator_next()`: it depends
     * on:
     * - Whether the keycode is *valid* and the corresponding key is *defined*
     *   (i.e. has a name), otherwise it falls back to the next defined key in
     *   the specified direction, if any.
     * - The rest of the configuration, e.g.
     *   `::XKB_KEYMAP_KEY_ITERATOR_INCLUDE_UNBOUND`.
     *
     * @since 1.14.0
     *
     * [Keycode]: @ref xkb_keycode_t
     */
    xkb_keycode_t start;
};

/**
 * Initialize an iterator over a keymap’s keys.
 * @memberof xkb_keymap_key_iterator
 *
 * @figure@figcaption
 * Intended use
 * @endfigcaption
 * @snippet{trimleft} "test/keymap.c" xkb_keymap_key_iterator_init_example
 * @endfigure
 *
 * @param[in,out] iter
 *   Pointer to the iterator to initialize.
 * @param[in] keymap
 *   The keymap to iterate over.
 *   @transfer_borrowed{@p iter}
 * @param[in] config
 *   Configuration to control the iterator behavior, or `NULL` for the
 *   defaults: an `xkb_keymap_key_iterator_config` struct with `size`
 *   set per @ref abi-struct-contract and all other fields zeroed.
 *
 * @pre If @p config is not `NULL`, it must point to a zero-initialized struct
 * with [`config->size`](@ref xkb_keymap_key_iterator_config::size) set per
 * @ref abi-struct-contract.
 *
 * @returns `::XKB_SUCCESS` on success, otherwise an [error code]
 * corresponding to the failure. Possible errors are:
 * - Errors from ABI @ref abi-struct-resolution
 * - `::XKB_ERROR_UNSUPPORTED_KEY_ITERATOR_FLAGS`
 * - `::XKB_ERROR_INVALID_KEYCODE`
 *
 * @sa `struct xkb_keymap_key_iterator`
 * @sa `enum xkb_keymap_key_iterator_flags`
 * @sa `xkb_keymap_key_iterator_next()`
 *
 * @since 1.14.0
 *
 * [status code]: @ref xkb_status
 * [error code]: @ref xkb_status
 */
XKB_EXPORT enum xkb_status
xkb_keymap_key_iterator_init(
    struct xkb_keymap_key_iterator *iter,
    const struct xkb_keymap *keymap,
    const struct xkb_keymap_key_iterator_config *config
);

/**
 * Get the next [keycode] from a keymap’s keys iterator.
 * @memberof xkb_keymap_key_iterator
 *
 * The keycodes are returned in *ascending* order unless
 * `::XKB_KEYMAP_KEY_ITERATOR_DESCENDING_ORDER` was used to create the iterator.
 *
 * If a keymap is sparse, this function may be called fewer than
 * `max_keycode - min_keycode + 1` times.
 *
 * @param[in,out] iter The iterator to use.
 *
 * @returns A valid [keycode], otherwise `::XKB_KEYCODE_INVALID` in case there
 * are no more entries.
 *
 * @sa `xkb_keycode_t`
 * @sa `xkb_keymap_key_iterator_init()`
 *
 * @since 1.14.0
 *
 * [keycode]: @ref xkb_keycode_t
 */
XKB_EXPORT xkb_keycode_t
xkb_keymap_key_iterator_next(struct xkb_keymap_key_iterator *iter);

/**
 * The iterator used by `xkb_keymap_key_for_each()`.
 * @memberof xkb_keymap
 *
 * @sa `xkb_keymap_key_for_each()`
 *
 * @since 0.3.1
 */
typedef void
(*xkb_keymap_key_iter_t)(struct xkb_keymap *keymap, xkb_keycode_t key,
                         void *data);

/**
 * Run a specified function for every valid keycode in the keymap.
 * @memberof xkb_keymap
 *
 * @param[in] keymap
 *   The keymap to iterate over.<br/>
 *   @transfer_legacy_immutable_call{keymap}
 * @param[in] iter
 *   The pointer to the function to call on each valid keycode.
 * @param[in,out] data
 *   Private data to use inside @p iter.
 *
 * If a keymap is sparse, this function may be called fewer than
 * (max_keycode - min_keycode + 1) times with success.
 *
 * @sa `struct xkb_keymap_key_iterator`, which offers more control on the
 * iteration.
 * @sa `xkb_keymap_min_keycode()`
 * @sa `xkb_keymap_max_keycode()`
 * @sa `xkb_keycode_t`
 *
 * @since 0.3.1
 */
XKB_EXPORT void
xkb_keymap_key_for_each(struct xkb_keymap *keymap, xkb_keymap_key_iter_t iter,
                        void *data);

/**
 * Find the name of the key with the given keycode.
 * @memberof xkb_keymap
 *
 * This function always returns the canonical name of the key (see
 * description in `xkb_keycode_t`).
 *
 * @param[in] keymap
 *   The keymap to query.<br/>
 *   @transfer_legacy_immutable_call{keymap}
 * @param[in] key
 *   The key to query.
 *
 * @returns The key name. If no key with this keycode exists,
 * returns `NULL`.
 *
 * @sa `xkb_keycode_t`
 *
 * @since 0.6.0
 */
XKB_EXPORT const char *
xkb_keymap_key_get_name(struct xkb_keymap *keymap, xkb_keycode_t key);

/**
 * Find the keycode of the key with the given name.
 * @memberof xkb_keymap
 *
 * The name can be either a canonical name or an alias.
 *
 * @param[in] keymap
 *   The keymap to query.<br/>
 *   @transfer_legacy_immutable_call{keymap}
 * @param[in] name
 *   The key name to look up.
 *
 * @returns The matching keycode. If no key with this name exists,
 * returns `::XKB_KEYCODE_INVALID`.
 *
 * @sa `xkb_keycode_t`
 *
 * @since 0.6.0
 */
XKB_EXPORT xkb_keycode_t
xkb_keymap_key_by_name(struct xkb_keymap *keymap, const char *name);

/**
 * Get the number of modifiers in the keymap.
 * @memberof xkb_keymap
 *
 * @param[in] keymap
 *   The keymap to query.<br/>
 *   @transfer_legacy_immutable_call{keymap}
 *
 * @sa `xkb_mod_index_t`
 */
XKB_EXPORT xkb_mod_index_t
xkb_keymap_num_mods(struct xkb_keymap *keymap);

/**
 * Get the name of a modifier by index.
 * @memberof xkb_keymap
 *
 * @param[in] keymap
 *   The keymap to query.<br/>
 *   @transfer_legacy_immutable_call{keymap}
 * @param[in] idx
 *   The modifier index to look up.
 *
 * @returns The name.  If the index is invalid, returns `NULL`.
 *
 * @sa `xkb_mod_index_t`
 */
XKB_EXPORT const char *
xkb_keymap_mod_get_name(struct xkb_keymap *keymap, xkb_mod_index_t idx);

/**
 * Get the index of a modifier by name.
 * @memberof xkb_keymap
 *
 * @param[in] keymap
 *   The keymap to query.<br/>
 *   @transfer_legacy_immutable_call{keymap}
 * @param[in] name
 *   The modifier name to look up.
 *
 * @returns The index.  If no modifier with this name exists, returns
 * `::XKB_MOD_INVALID`.
 *
 * @sa `xkb_mod_index_t`
 */
XKB_EXPORT xkb_mod_index_t
xkb_keymap_mod_get_index(struct xkb_keymap *keymap, const char *name);

/**
 * Get the encoding of a modifier by name.
 * @memberof xkb_keymap
 *
 * In X11 terminology it corresponds to the mapping to the <em>[real modifiers]</em>.
 *
 * @param[in] keymap
 *   The keymap to query.<br/>
 *   @transfer_legacy_immutable_call{keymap}
 * @param[in] name
 *   The modifier name to look up.
 *
 * @returns The encoding of a modifier.  Note that it may be 0 if the name does
 * not exist or if the modifier is not mapped.
 *
 * @sa `xkb_keymap_mod_get_mask2()`
 *
 * @since 1.10.0
 *
 * [real modifiers]: @ref real-modifier-def
 */
XKB_EXPORT xkb_mod_mask_t
xkb_keymap_mod_get_mask(struct xkb_keymap *keymap, const char *name);

/**
 * Get the encoding of a modifier by index.
 * @memberof xkb_keymap
 *
 * In X11 terminology it corresponds to the mapping to the <em>[real modifiers]</em>.
 *
 * @param[in] keymap
 *   The keymap to query.<br/>
 *   @transfer_legacy_immutable_call{keymap}
 * @param[in] idx
 *   The modifier index to look up.
 *
 * @returns The encoding of a modifier.  Note that it may be 0 if the modifier is
 * not mapped.
 *
 * @sa `xkb_keymap_mod_get_mask()`
 *
 * @since 1.11.0
 *
 * [real modifiers]: @ref real-modifier-def
 */
XKB_EXPORT xkb_mod_mask_t
xkb_keymap_mod_get_mask2(struct xkb_keymap *keymap, xkb_mod_index_t idx);

/**
 * Get the number of layouts in the keymap.
 * @memberof xkb_keymap
 *
 * @param[in] keymap
 *   The keymap to query.<br/>
 *   @transfer_legacy_immutable_call{keymap}
 *
 * @returns The keymap layout count.
 *
 * @sa `xkb_layout_index_t`
 * @sa `struct xkb_rule_names`
 * @sa `xkb_keymap_num_layouts_for_key()`
 */
XKB_EXPORT xkb_layout_index_t
xkb_keymap_num_layouts(struct xkb_keymap *keymap);

/**
 * Get the name of a layout by index.
 * @memberof xkb_keymap
 *
 * @param[in] keymap
 *   The keymap to query.<br/>
 *   @transfer_legacy_immutable_call{keymap}
 * @param[in] idx
 *   The layout index to look up.
 *
 * @returns The name.  If the index is invalid, or the layout does not have
 * a name, returns `NULL`.
 *
 * @sa `xkb_layout_index_t` for notes on layout names.
 */
XKB_EXPORT const char *
xkb_keymap_layout_get_name(struct xkb_keymap *keymap, xkb_layout_index_t idx);

/**
 * Get the index of a layout by name.
 * @memberof xkb_keymap
 *
 * @param[in] keymap
 *   The keymap to query.<br/>
 *   @transfer_legacy_immutable_call{keymap}
 * @param[in] name
 *   The layout name to look up.
 *
 * @returns The index.  If no layout exists with this name, returns
 * `::XKB_LAYOUT_INVALID`.  If more than one layout in the keymap has this name,
 * returns the lowest index among them.
 *
 * @sa `xkb_layout_index_t` for notes on layout names.
 */
XKB_EXPORT xkb_layout_index_t
xkb_keymap_layout_get_index(struct xkb_keymap *keymap, const char *name);

/**
 * Get the number of LEDs in the keymap.
 * @memberof xkb_keymap
 *
 * @param[in] keymap
 *   The keymap to query.<br/>
 *   @transfer_legacy_immutable_call{keymap}
 *
 * @returns The keymap LED count.
 *
 * @warning The range [ 0...`xkb_keymap_num_leds()` ) includes all of the LEDs
 * in the keymap, but may also contain inactive LEDs.  When iterating over
 * this range, you need the handle this case when calling functions such as
 * `xkb_keymap_led_get_name()` or `xkb_state::xkb_state_led_index_is_active()`.
 *
 * @sa `xkb_led_index_t`
 */
XKB_EXPORT xkb_led_index_t
xkb_keymap_num_leds(struct xkb_keymap *keymap);

/**
 * Get the name of a LED by index.
 * @memberof xkb_keymap
 *
 * @param[in] keymap
 *   The keymap to query.<br/>
 *   @transfer_legacy_immutable_call{keymap}
 * @param[in] idx
 *   The LED index to look up.
 *
 * @returns The name.  If the index is invalid, returns `NULL`.
 */
XKB_EXPORT const char *
xkb_keymap_led_get_name(struct xkb_keymap *keymap, xkb_led_index_t idx);

/**
 * Get the index of a LED by name.
 * @memberof xkb_keymap
 *
 * @param[in] keymap
 *   The keymap to query.<br/>
 *   @transfer_legacy_immutable_call{keymap}
 * @param[in] name
 *   The LED name to look up.
 *
 * @returns The index.  If no LED with this name exists, returns
 * `::XKB_LED_INVALID`.
 */
XKB_EXPORT xkb_led_index_t
xkb_keymap_led_get_index(struct xkb_keymap *keymap, const char *name);

/**
 * Get the number of layouts for a specific key.
 * @memberof xkb_keymap
 *
 * This number can be different from `xkb_keymap_num_layouts()`, but is always
 * smaller.  It is the appropriate value to use when iterating over the
 * layouts of a key.
 *
 * @param[in] keymap
 *   The keymap to query.<br/>
 *   @transfer_legacy_immutable_call{keymap}
 * @param[in] key
 *   The key to query.
 *
 * @returns The number of layouts corresponding to the given key if it is valid
 * in the given keymap, otherwise 0 if the key is undefined or unbound.
 *
 * @sa `xkb_layout_index_t`
 */
XKB_EXPORT xkb_layout_index_t
xkb_keymap_num_layouts_for_key(struct xkb_keymap *keymap, xkb_keycode_t key);

/**
 * Get the number of shift levels for a specific key and layout.
 * @memberof xkb_keymap
 *
 * @param[in] keymap
 *   The keymap to query.<br/>
 *   @transfer_legacy_immutable_call{keymap}
 * @param[in] key
 *   The key to query.
 * @param[in] layout
 *   The layout index to query.<br/>
 *   If @p layout is out of range for this key (that is, larger or equal to
 *   the value returned by `xkb_keymap_num_layouts_for_key()`), it is brought
 *   back into range in a manner consistent with
 *   `xkb_state::xkb_state_key_get_layout()`.
 *
 * @returns The number of shift levels corresponding to the given key and layout
 * if they are valid in the given keymap, otherwise 0 if the key is undefined or
 * unbound.
 *
 * @sa `xkb_level_index_t`
 */
XKB_EXPORT xkb_level_index_t
xkb_keymap_num_levels_for_key(struct xkb_keymap *keymap, xkb_keycode_t key,
                              xkb_layout_index_t layout);

/**
 * Retrieves every possible modifier mask that produces the specified
 * shift level for a specific key and layout.
 * @memberof xkb_keymap
 *
 * This API is useful for inverse key transformation; i.e. finding out
 * which modifiers need to be active in order to be able to type the
 * keysym(s) corresponding to the specific key code, layout and level.
 *
 * @warning It returns only up to masks_size modifier masks. If the
 * buffer passed is too small, some of the possible modifier combinations
 * will not be returned.
 *
 * @param[in] keymap
 *   The keymap to query.<br/>
 *   @transfer_legacy_immutable_call{keymap}
 * @param[in] key
 *   The keycode of the key.
 * @param[in] layout
 *   The layout for which to get modifiers.
 * @param[in] level
 *   The shift level in the layout for which to get the modifiers.
 *   This should be smaller than: `xkb_keymap_num_levels_for_key(keymap, key)`.
 * @param[out] masks_out
 *   A buffer in which the requested masks should be stored.
 * @param[in] masks_size
 *   The capacity of the buffer pointed to by @p masks_out.
 *
 * If @c layout is out of range for this key (that is, larger or equal to
 * the value returned by `xkb_keymap_num_layouts_for_key()`), it is brought
 * back into range in a manner consistent with
 * `xkb_state::xkb_state_key_get_layout()`.
 *
 * @returns The number of modifier masks stored in the masks_out array.
 * If the key is not in the keymap or if the specified shift level cannot
 * be reached it returns 0 and does not modify the @p masks_out buffer.
 *
 * @sa `xkb_level_index_t`
 * @sa `xkb_mod_mask_t`
 *
 * @since 1.0.0
 *
 */
XKB_EXPORT size_t
xkb_keymap_key_get_mods_for_level(struct xkb_keymap *keymap,
                                  xkb_keycode_t key,
                                  xkb_layout_index_t layout,
                                  xkb_level_index_t level,
                                  xkb_mod_mask_t *masks_out,
                                  size_t masks_size);

/**
 * Get the keysyms obtained from pressing a key in a given layout and
 * shift level.
 * @memberof xkb_keymap
 *
 * This function is like `xkb_state::xkb_state_key_get_syms()`, only the layout
 * and shift level are not derived from the keyboard state but are instead
 * specified explicitly.
 *
 * @param[in] keymap
 *   The keymap to query.<br/>
 *   @transfer_legacy_immutable_call{keymap}
 * @param[in] key
 *   The keycode of the key.
 * @param[in] layout
 *   The layout for which to get the keysyms.
 * @param[in] level
 *   The shift level in the layout for which to get the keysyms.
 *   This should be smaller than: `xkb_keymap_num_levels_for_key(keymap, key)`.
 * @param[out] syms_out
 *   An immutable array of keysyms corresponding to the key in the given layout
 *   and shift level.
 *
 * If @c layout is out of range for this key (that is, larger or equal to
 * the value returned by `xkb_keymap_num_layouts_for_key()`), it is brought
 * back into range in a manner consistent with
 * `xkb_state::xkb_state_key_get_layout()`.
 *
 * @returns The number of keysyms in the syms_out array.  If no keysyms
 * are produced by the key in the given layout and shift level, returns 0
 * and sets @p syms_out to `NULL`.
 *
 * @sa `xkb_state::xkb_state_key_get_syms()`
 */
XKB_EXPORT int
xkb_keymap_key_get_syms_by_level(struct xkb_keymap *keymap,
                                 xkb_keycode_t key,
                                 xkb_layout_index_t layout,
                                 xkb_level_index_t level,
                                 const xkb_keysym_t **syms_out);

/**
 * Determine whether a key should repeat or not.
 * @memberof xkb_keymap
 *
 * A keymap may specify different repeat behaviors for different keys.
 * Most keys should generally exhibit repeat behavior; for example, holding
 * the `a` key down in a text editor should normally insert a single ‘a’
 * character every few milliseconds, until the key is released.  However,
 * there are keys which should not or do not need to be repeated.  For
 * example, repeating modifier keys such as Left/Right Shift or Caps Lock
 * is not generally useful or desired.
 *
 * @param[in] keymap
 *   The keymap to query.<br/>
 *   @transfer_legacy_immutable_call{keymap}
 * @param[in] key
 *   The keycode of the key.
 *
 * @returns 1 if the key should repeat, 0 otherwise.
 */
XKB_EXPORT int
xkb_keymap_key_repeats(struct xkb_keymap *keymap, xkb_keycode_t key);

/** @} */

/**
 * @defgroup keyboard-state Keyboard State
 * Creating, destroying and manipulating keyboard state objects.
 *
 * @{
 */

/**
 * @page server-client-state Server State and Client State
 * @parblock
 *
 * There are two distinct actors in most window-system architectures:
 *
 * <dl>
 * <dt>Server</dt>
 * <dd>
 * For example: a Wayland compositor, an X11 server or an evdev listener.
 *
 * Servers maintain the XKB state for a device according to input events from
 * the device, such as key presses and releases, and out-of-band events from
 * the user, like UI layout switchers.
 * </dd>
 * <dt>Client</dt>
 * <dd>
 * For example: a Wayland client or an X11 client.
 *
 * Clients do not listen to input from the device; instead, whenever the
 * server state changes, the server serializes the state and notifies the
 * clients that the state has changed; the clients then update the state
 * from the serialization.
 * </dd>
 * </dl>
 *
 * There are two corresponding APIs:
 *
 * <dl>
 * <dt>`xkb_machine`: the *server* API</dt>
 * <dd>
 * This is the recommended API for **server** applications. It enables the full
 * feature set that xkbcommon supports.
 *
 * `xkb_machine` is a [Mealy machine]&zwnj;: it is a finite-state machine that takes a
 * stream of raw key events – a pair ([keycode], [direction]) – as input, and
 * produces a stream of atomic [XKB events](@ref xkb_event) as output.
 *
 * The observable state of the machine is exposed via a companion `xkb_state`
 * object:
 * - Create it with `xkb_state::xkb_state_new_from_machine()`.
 * - Update it with `xkb_state::xkb_state_update_event()`.
 * - Query it (keysyms, modifiers, layout, LEDs) via the `xkb_state` query API.
 *
 * Note that the `xkb_machine` API supports events other than state
 * components changes, such as key press/release events, so that it enables
 * handling most of the XKB [key actions](@ref key-action-def).
 *
 * See the [example for a Wayland server] in the quick guide.
 *
 * @since 1.14.0
 * </dd>
 * <dt>`xkb_state`: the *client* API (and legacy server API)</dt>
 * <dd>
 * This is the API for **client** applications and the *legacy API* for
 * **server** applications.
 *
 * <dl>
 * <dt>*Client* applications</dt>
 * <dd>
 * Create the state object with `xkb_state::xkb_state_new_client()`, then update
 * it via `xkb_state::xkb_state_update_mask()` from server serializations.
 * </dd>
 * <dt>*Server* applications not using `xkb_machine`</dt>
 * <dd>
 * Create the state object with `xkb_state::xkb_state_new_server()`, or with the
 * legacy `xkb_state::xkb_state_new()` constructor, then update it via
 * `xkb_state::xkb_state_update_key()` for key events and
 * `xkb_state::xkb_state_update_synthetic()` for out-of-band inputs such as
 * layout switchers.
 * </dd>
 * </dl>
 *
 * @warning Some entry points in the `xkb_state` API are only meant for servers
 * and some are only meant for clients. Thus it is recommended to use the
 * specialized constructors (i.e. `xkb_state::xkb_state_new_client()`,
 * `xkb_state::xkb_state_new_server()`,
 * `xkb_state::xkb_state_new_from_machine()`), because they enforce correct
 * usage at runtime and log misuse as `::XKB_ERROR_UNSUPPORTED_STATE_API`.
 * Using `xkb_state::xkb_state_new()` does not enforce this: mixing entry
 * points may lead to *incorrect state*.
 *
 * @note Since version 1.14.0, *server* applications should use the
 * `xkb_machine` API, which supports more features.
 *
 * See the [examples for clients](@ref quick-guide-clients) in the quick guide.
 * </dd>
 * </dl>
 *
 * @endparblock
 *
 * [Mealy machine]: https://en.wikipedia.org/wiki/Mealy_machine
 * [keycode]: @ref xkb_keycode_t
 * [direction]: @ref xkb_key_direction
 * [state machine]: @ref xkb_machine
 * [keyboard events]: @ref xkb_event
 * [event batch]: @ref xkb_events
 * [event]: @ref xkb_event
 * [example for a Wayland server]: @ref quick-guide-wayland-server
 */

/**
 * @enum xkb_key_direction
 * Specifies the direction of the key (press / release) or a repetition.
 */
enum xkb_key_direction {
    /** The key was *released*. */
    XKB_KEY_UP,
    /** The key was *pressed*. */
    XKB_KEY_DOWN,
    /**
     * The key was *repeated*.
     *
     * This should be used by the compositor only if it handles key repetition
     * itself.
     *
     * @since 1.14.0
     */
    XKB_KEY_REPEATED
};


/**
 * @enum xkb_state_component
 * Component types for state objects, which belong to the following categories:
 *
 * - [modifier],
 * - [layout],
 * - [indicator] \(LED),
 * - [keyboard global control].
 *
 * This enum is bitmaskable, e.g.
 * `(::XKB_STATE_MODS_DEPRESSED | ::XKB_STATE_MODS_LATCHED)`
 * is valid to exclude locked modifiers.
 *
 * In XKB, the `DEPRESSED` components are also known as *base*.
 *
 * @remark Values `0x200..0x800` are reserved for future use.
 *
 * [modifier]: @ref modifier-def
 * [layout]: @ref layout-def
 * [indicator]: @ref indicator-def
 * [keyboard global control]: @ref xkb_keyboard_control_flags
 */
enum xkb_state_component {
    /**
     * Represents the *empty* set of state components.
     *
     * This is the identity value for state component bitmask operations.
     * It corresponds also to the result of updates operation when the state
     * components remain unchanged.
     *
     * @since 1.14.0
     */
    XKB_STATE_NO_COMPONENT = 0,
    /**
     * @parblock
     * [Depressed modifiers], i.e. a key is physically holding them.
     * @endparblock
     *
     * [Depressed modifiers]: @ref depressed-mod-def
     */
    XKB_STATE_MODS_DEPRESSED = (1 << 0),
    /**
     * @parblock
     * [Latched modifiers], i.e. will be unset after the next non-modifier
     * key press.
     * @endparblock
     *
     * [Latched modifiers]: @ref latched-mod-def
     */
    XKB_STATE_MODS_LATCHED = (1 << 1),
    /**
     * @parblock
     * [Locked modifiers], i.e. will be unset after the key provoking the
     * lock has been pressed again.
     * @endparblock
     *
     * [Locked modifiers]: @ref locked-mod-def
     */
    XKB_STATE_MODS_LOCKED = (1 << 2),
    /**
     * @parblock
     * [Effective modifiers], i.e. currently active and affect key
     * processing (derived from the other state components).
     * @endparblock
     * Use this unless you explicitly care how the state came about.
     *
     * [Effective modifiers]: @ref effective-modifier-encoding
     */
    XKB_STATE_MODS_EFFECTIVE = (1 << 3),
    /**
     * @parblock
     * [Depressed layout], i.e. a key is physically holding it.
     * @endparblock
     *
     * [Depressed layout]: @ref depressed-group-def
     */
    XKB_STATE_LAYOUT_DEPRESSED = (1 << 4),
    /**
     * @parblock
     * [Latched layout], i.e. will be unset after the next non-modifier
     * key press.
     * @endparblock
     *
     * [Latched layout]: @ref latched-group-def
     */
    XKB_STATE_LAYOUT_LATCHED = (1 << 5),
    /**
     * @parblock
     * [Locked layout], i.e. will be unset after the key provoking the lock
     * has been pressed again.
     * @endparblock
     *
     * [Locked layout]: @ref locked-group-def
     */
    XKB_STATE_LAYOUT_LOCKED = (1 << 6),
    /**
     * @parblock
     * Effective layout, i.e. currently active and affects key processing
     * (derived from the other state components).
     * @endparblock
     * Use this unless you explicitly care how the state came about.
     */
    XKB_STATE_LAYOUT_EFFECTIVE = (1 << 7),
    /**
     * [LEDs] \(derived from the other state components).
     *
     * [LEDs]: @ref indicator-def
     */
    XKB_STATE_LEDS = (1 << 8),
    /**
     * Effective [keyboard controls].
     *
     * @since 1.14.0
     *
     * [keyboard controls]: @ref xkb_keyboard_control_flags
     */
    XKB_STATE_CONTROLS_EFFECTIVE = (1 << 12)
};

/**
 * @enum xkb_keyboard_control_flags
 * _Boolean_ **global keyboard controls**, which affect the way xkbcommon
 * handles the keyboard as a whole.
 *
 * This enumeration is bit-maskable.
 *
 * @since 1.14.0
 */
enum xkb_keyboard_control_flags {
    /**
     * Do not apply any control.
     *
     * @since 1.14.0
     */
    XKB_KEYBOARD_CONTROL_NO_FLAGS = 0,
    /**
     * **Sticky keys** is an accessibility feature primarily aimed at helping
     * people that find it difficult or impossible to press two keys at once.
     *
     * The `::XKB_KEYBOARD_CONTROL_A11Y_STICKY_KEYS` control makes it easier for
     * them to type by changing the behavior of the *modifier* and *group switch*
     * keys. When *sticky keys* are enabled, <em>[set]</em> modifiers/group
     * switch are transformed into their corresponding <em>[latch]</em> version:
     * e.g. the user can first press a modifier, release it, then press another
     * key.
     *
     * @sa `::XKB_A11Y_STICKY_KEYS_LATCH_TO_LOCK`
     *
     * @since 1.14.0
     *
     * [set]:   @ref depressed-mod-def
     * [latch]: @ref latched-mod-def
     */
    XKB_KEYBOARD_CONTROL_A11Y_STICKY_KEYS = (1 << 0),
    /**
     * Enable **mouse keys** for controlling the mouse functions from the
     * keyboard.
     *
     * When mouse keys are enabled, all keys with [pointer actions] bound to
     * them generate pointer events instead of normal key press and release
     * events.
     *
     * @since 1.14.0
     *
     * [pointer actions]: @ref mouse-emulation-actions
     */
    XKB_KEYBOARD_CONTROL_MOUSE_KEYS = (1 << 1)
};

/** @} */

/**
 * @defgroup xkb-events Events
 * @ingroup keyboard-state
 * @brief Events and frames produced by the XKB state machine.
 *
 * @tableofcontents{html:2}
 *
 * @section events-overview Overview
 *
 * [Keyboard events] are the outputs of the [state machine]&zwnj;: they describe
 * every *observable* change resulting from processing a [raw key event] or a
 * [synthetic update].
 *
 * Events are produced by an `xkb_machine` via its `process_*` functions and
 * collected into an `xkb_events` batch. The batch is a **flat sequence** of
 * `xkb_event` entries, consumed sequentially with
 * `xkb_events::xkb_events_next()`.
 *
 * @figure
 * @figcaption Event pipeline @endfigcaption
 * ```c
 * xkb_machine_process_key(machine, keycode, direction, events);
 * while ((event = xkb_events_next(events)) != NULL) {
 *     switch (xkb_event_get_type(event)) {
 *     case XKB_EVENT_TYPE_INVALID: ...          // error marker
 *     case XKB_EVENT_TYPE_FRAME: ...            // frame boundary
 *     case XKB_EVENT_TYPE_KEY: ...              // key event
 *     case XKB_EVENT_TYPE_STATE_COMPONENTS: ... // state change
 *     ...
 *     }
 * }
 * ```
 * @endfigure
 *
 * @section events-atomicity Events and frames
 *
 * Two levels of *atomicity* apply:
 *
 * <dl>
 * <dt>[Event](@ref xkb_event) @anchor event-def</dt>
 * <dd>
 * An **atomic record**: a single, indivisible [state change], [hardware event],
 * or [frame boundary]. Each event is self-contained and consistent.
 * </dd>
 * <dt>Frame @anchor frame-def</dt>
 * <dd>
 * An atomic **transaction**: the sequence of events between two
 * `::XKB_EVENT_TYPE_FRAME` boundaries is applied *as a whole*. Querying the
 * keyboard state *within* a frame is not guaranteed to be consistent with
 * the events delivered so far; only the state after the complete frame is.
 * A frame is thus the *commit point* of the event pipeline.
 * </dd>
 * </dl>
 *
 * @section events-guarantees Guarantees
 *
 * - A `process_*` call produces **zero or more complete frames**; a batch
 *   never ends *mid-frame*. A key event may produce no frame at all for
 *   some configurations.
 * - Every frame is *terminated* by a `::XKB_EVENT_TYPE_FRAME` event; the
 *   first frame of a batch begins at its start.
 * - Events are consumed in order. A returned event is **[frame-borrowed]&zwnj;**:
 *
 *   @snippet{doc} include/xkbcommon/xkbcommon.h event-lifetime
 * - The batch is *reset* on each `process_*` call.
 *
 * @remark The frame semantics match the Wayland `wl_pointer::frame` and the
 * upcoming [`wl_keyboard::frame` request][wl_keyboard::frame], so that a
 * Wayland compositor may forward event grouping without reinterpretation.
 *
 * @sa `struct xkb_machine`: the event *producer*.
 * @sa `xkb_events::xkb_events_new()`, `xkb_events::xkb_events_next()`:
 * the event *collection*.
 * @sa `struct xkb_event`: the atomic record.
 * @sa `enum xkb_event_type`
 * @sa @ref server-client-state "".
 * @sa @ref ownership-model "".
 *
 * @since 1.14.0
 *
 * [keyboard events]: @ref xkb_event
 * [state machine]: @ref xkb_machine
 * [raw key event]: @ref xkb_machine::xkb_machine_process_key
 * [synthetic update]: @ref xkb_machine::xkb_machine_process_synthetic
 * [state change]: @ref XKB_EVENT_TYPE_STATE_COMPONENTS
 * [hardware event]: @ref XKB_EVENT_TYPE_KEY
 * [frame boundary]: @ref XKB_EVENT_TYPE_FRAME
 * [frame-borrowed]: @ref transfer-frame
 * [wl_keyboard::frame]: https://gitlab.freedesktop.org/wayland/wayland/-/merge_requests/500
 *
 * @{
 */

/* [event-lifetime]
@warning An event returned by `xkb_events::xkb_events_next()` is only valid
during the corresponding [frame] lifetime, i.e. until the call that returns
the event after the `::XKB_EVENT_TYPE_FRAME` terminating its [frame], and in
any case until the next call on the same `xkb_events` to either:
- `xkb_events::xkb_events_destroy()`
- `xkb_machine::xkb_machine_process_key()`
- `xkb_machine::xkb_machine_process_synthetic()`

@warning Do not store the `xkb_event` pointers beyond that point!

[frame]: @ref frame-def

[event-lifetime]
*/

/**
 * @struct xkb_event
 * Opaque keyboard **state event** object.
 *
 * @heap_item_single_ownership{xkb_events,An event is <em>valid only inside a
 * [frame]</em>.}
 *
 * Events are produced by `xkb_machine::xkb_machine_process_key()` and
 * `xkb_machine::xkb_machine_process_synthetic()` and collected into an
 * `xkb_events` batch. Each event represents one atomic state change or key
 * action within a frame.
 *
 * Inspect the event type with `xkb_event::xkb_event_get_type()`, then extract
 * data with the appropriate function:
 *
 * | Event type                                  | Getter |
 * | ------------------------------------------- | ------ |
 * | `::XKB_EVENT_TYPE_INVALID`                  | (no getter: denotes an error) |
 * | `::XKB_EVENT_TYPE_FRAME`                    | (no getter: denotes a frame boundary) |
 * | `::XKB_EVENT_TYPE_KEY`                      | `xkb_event::xkb_event_get_keycode()` |
 * | `::XKB_EVENT_TYPE_STATE_COMPONENTS`         | `xkb_event::xkb_event_get_components()` |
 * | `::XKB_EVENT_TYPE_POINTER_MOTION`           | `xkb_event::xkb_event_get_pointer_motion()` |
 * | `::XKB_EVENT_TYPE_POINTER_BUTTON`           | `xkb_event::xkb_event_get_pointer_button()` |
 * | `::XKB_EVENT_TYPE_TERMINATE_DISPLAY_SERVER` | (no getter) |
 * | `::XKB_EVENT_TYPE_SWITCH_VIRTUAL_CONSOLE`   | `xkb_event::xkb_event_get_virtual_console()` |
 *
 * @snippet{doc} include/xkbcommon/xkbcommon.h event-lifetime
 *
 * @sa `enum xkb_event_type`
 * @sa `struct xkb_events`
 *
 * @since 1.14.0
 *
 * [frame]: @ref frame-def
 */
struct xkb_event;

/**
 * @enum xkb_event_type
 * Denotes the type of a [state event](@ref xkb_event).
 *
 * @sa `xkb_event::xkb_event_get_type()`
 *
 * @since 1.14.0
 */
enum xkb_event_type {
    /**
     * **Invalid** event.
     *
     * This is *not* a real event type but an *error* indicator.
     *
     * @since 1.14.0
     */
    XKB_EVENT_TYPE_INVALID = 0,
    /**
     * **Frame** boundary.
     *
     * This is *not* a real event type but an indicator for the consumer
     * (a server) to commit current transaction.
     *
     * @sa [Frame](@ref frame-def) definition
     * @sa [Frame-borrowed](@ref transfer-frame)
     *
     * @since 1.14.0
     */
    XKB_EVENT_TYPE_FRAME,
    /**
     * **Key** event
     *
     * @sa `xkb_event::xkb_event_get_keycode()`
     *
     * @since 1.14.0
     */
    XKB_EVENT_TYPE_KEY,
    /**
     * **State components** change event
     *
     * @sa `xkb_event::xkb_event_get_components()`
     *
     * @since 1.14.0
     */
    XKB_EVENT_TYPE_STATE_COMPONENTS,
    /**
     * **Pointer _motion_** event
     *
     * @sa `xkb_event::xkb_event_get_pointer_motion()`
     *
     * @since 1.14.0
     */
    XKB_EVENT_TYPE_POINTER_MOTION,
    /**
     * **Pointer _button_** event
     *
     * @sa `xkb_event::xkb_event_get_pointer_button()`
     *
     * @since 1.14.0
     */
    XKB_EVENT_TYPE_POINTER_BUTTON,
    /**
     * **_Terminate_ display server** event
     *
     * This event is only generated by a [state machine] if it was created with
     * `::XKB_MACHINE_SERVER_ACTIONS` set.
     * See `xkb_machine_builder_config::machine_flags` for further details.
     *
     * @since 1.14.0
     *
     * [state machine]: @ref xkb_machine
     */
    XKB_EVENT_TYPE_TERMINATE_DISPLAY_SERVER,
    /**
     * **Switch virtual console** event
     *
     * This event is only generated by a [state machine] if it was created with
     * `::XKB_MACHINE_SERVER_ACTIONS` set.
     * See `xkb_machine_builder_config::machine_flags` for further details.
     *
     * @since 1.14.0
     *
     * [state machine]: @ref xkb_machine
     */
    XKB_EVENT_TYPE_SWITCH_VIRTUAL_CONSOLE
};

/**
 * Get the [type](@ref xkb_event_type) of an event.
 * @memberof xkb_event
 *
 * @param[in] event The event to process.
 *
 * @returns The event’s type on success, otherwise `::XKB_EVENT_TYPE_INVALID`.
 *
 * @since 1.14.0
 */
XKB_EXPORT enum xkb_event_type
xkb_event_get_type(const struct xkb_event *event);

/**
 * Get the [keycode] and [direction] associated to a [state event][event]
 * of type `::XKB_EVENT_TYPE_KEY`.
 * @memberof xkb_event
 *
 * @param[in]  event
 *   The event object to process.
 * @param[out] keycode
 *   A pointer to store the [keycode] of the key event.
 * @param[out] direction
 *   A pointer to store the [direction] of the key event.
 *
 * @pre The event must be `::XKB_EVENT_TYPE_KEY`.
 * Otherwise @p keycode and @p direction are *not* updated.
 *
 * @returns `::XKB_SUCCESS` on success, otherwise an [error code]&zwnj;:
 * - `::XKB_ERROR_EVENT_TYPE_MISMATCH` if the [event] type is incorrect.
 *
 * @sa `xkb_machine::xkb_machine_process_key()`
 *
 * @since 1.14.0
 *
 * [keycode]: @ref xkb_keycode_t
 * [direction]: @ref xkb_key_direction
 * [event]: @ref xkb_event
 * [error code]: @ref xkb_status
 */
XKB_EXPORT enum xkb_status
xkb_event_get_keycode(const struct xkb_event *event,
                      xkb_keycode_t *keycode,
                      enum xkb_key_direction *direction);

/**
 * @struct xkb_event_components
 * @ingroup abi-struct-contract
 *
 * Serialized [state components].
 *
 * @note This struct uses a **size-based versioning**;
 * see @ref abi-struct-contract for further details.
 *
 * @sa `enum xkb_state_component`
 * @sa `xkb_event::xkb_event_get_components()`
 * @sa `::XKB_EVENT_TYPE_STATE_COMPONENTS`
 *
 * @since 1.14.0
 *
 * [state components]: @ref xkb_state_component
 */
struct xkb_event_components {
    /**
     * Size of this structure in bytes.
     *
     * @sa @ref abi-struct-contract
     *
     * @since 1.14.0
     */
    uint32_t size;
    /**
     * Mask of the changed [state components].
     *
     * @invariant Value is a mask of the enumerators of
     * `enum xkb_state_component`.
     *
     * @since 1.14.0
     *
     * [state components]: @ref xkb_state_component
     */
    uint32_t changed;
    /**
     * Serialized *depressed* [modifiers].
     *
     * @sa `::XKB_STATE_MODS_DEPRESSED`
     *
     * @since 1.14.0
     *
     * [modifiers]: @ref xkb_mod_mask_t
     */
    xkb_mod_mask_t depressed_mods;
    /**
     * Serialized *latched* [modifiers].
     *
     * @sa `::XKB_STATE_MODS_LATCHED`
     *
     * @since 1.14.0
     *
     * [modifiers]: @ref xkb_mod_mask_t
     */
    xkb_mod_mask_t latched_mods;
    /**
     * Serialized *locked* [modifiers].
     *
     * @sa `::XKB_STATE_MODS_LOCKED`
     *
     * @since 1.14.0
     *
     * [modifiers]: @ref xkb_mod_mask_t
     */
    xkb_mod_mask_t locked_mods;
    /**
     * Serialized *effective* [modifiers].
     *
     * @sa `::XKB_STATE_MODS_EFFECTIVE`
     *
     * @since 1.14.0
     *
     * [modifiers]: @ref xkb_mod_mask_t
     */
    xkb_mod_mask_t mods;
    /**
     * Serialized *depressed* [layout].
     *
     * @sa `::XKB_STATE_LAYOUT_DEPRESSED`
     *
     * @since 1.14.0
     *
     * [layout]: @ref xkb_layout_index_t
     */
    xkb_layout_index_t depressed_layout;
    /**
     * Serialized *latched* [layout].
     *
     * @sa `::XKB_STATE_LAYOUT_LATCHED`
     *
     * @since 1.14.0
     *
     * [layout]: @ref xkb_layout_index_t
     */
    xkb_layout_index_t latched_layout;
    /**
     * Serialized *locked* [layout].
     *
     * @sa `::XKB_STATE_LAYOUT_LOCKED`
     *
     * @since 1.14.0
     *
     * [layout]: @ref xkb_layout_index_t
     */
    xkb_layout_index_t locked_layout;
    /**
     * Serialized *effective* [layout].
     *
     * @sa `::XKB_STATE_LAYOUT_EFFECTIVE`
     *
     * @since 1.14.0
     *
     * [layout]: @ref xkb_layout_index_t
     */
    xkb_layout_index_t layout;
    /**
     * Serialized [keyboard LEDs].
     *
     * @sa `::XKB_STATE_LEDS`
     *
     * @since 1.14.0
     *
     * [keyboard LEDs]: @ref xkb_led_mask_t
     */
    xkb_led_mask_t leds;
    /**
     * Serialized [keyboard controls].
     *
     * @invariant Value is a mask of the enumerators of
     * `enum xkb_keyboard_control_flags`.
     *
     * @sa `::XKB_STATE_CONTROLS_EFFECTIVE`
     *
     * @since 1.14.0
     *
     * [keyboard controls]: @ref xkb_keyboard_control_flags
     */
    uint32_t controls;
};

/**
 * Serialization of the [state components] corresponding to a
 * [state event][event] of type `::XKB_EVENT_TYPE_STATE_COMPONENTS`.
 * @memberof xkb_event
 *
 * @param[in] event
 *   The event object to process.
 * @param[in,out] components
 *   A pointer to an [event components] object to update with the [event].
 *
 * @pre The event must be of type `::XKB_EVENT_TYPE_STATE_COMPONENTS`.
 * Otherwise @p components is *not* updated.
 *
 * @pre @p components must point to a zero-initialized struct with
 * [`components->size`](@ref xkb_event_components::size) set per
 * @ref abi-struct-contract.
 *
 * @invariant The library writes only to fields of @p components that fall
 * within [`components->size`](@ref xkb_event_components::size).
 *
 * @returns `::XKB_SUCCESS` on success, otherwise an [error code]&zwnj;:
 * - Errors from ABI @ref abi-struct-resolution.
 * - `::XKB_ERROR_EVENT_TYPE_MISMATCH` if the [event] type is incorrect.
 *
 * @sa `::XKB_EVENT_TYPE_STATE_COMPONENTS`
 * @sa `struct xkb_event_components`
 *
 * @since 1.14.0
 *
 * [event]: @ref xkb_event
 * [state components]: @ref xkb_state_component
 * [event components]: @ref xkb_event_components
 * [error code]: @ref xkb_status
 */
XKB_EXPORT enum xkb_status
xkb_event_get_components(const struct xkb_event *event,
                         struct xkb_event_components *components);

/**
 * @enum xkb_pointer_motion_flags
 * Pointer motion flags for `xkb_event_pointer_motion`.
 *
 * @since 1.14.0
 */
enum xkb_pointer_motion_flags {
    /**
     * Do not apply any flags; the corresponding [pointer motion]&zwnj;:
     * - has *relative* coordinates,
     * - does not repeat.
     *
     * @since 1.14.0
     *
     * [pointer motion]: @ref xkb_event_pointer_motion
     */
    XKB_POINTER_MOTION_NO_FLAGS = 0,
    /**
     * The [pointer motion] repeats.
     *
     * @since 1.14.0
     *
     * [pointer motion]: @ref xkb_event_pointer_motion
     *
     */
    XKB_POINTER_MOTION_REPEATS = (1 << 0),
    /**
     * The [x coordinate] is absolute.
     *
     * @since 1.14.0
     *
     * [x coordinate]: @ref xkb_event_pointer_motion::x
     *
     */
    XKB_POINTER_MOTION_ABSOLUTE_X = (1 << 1),
    /**
     * The [y coordinate] is absolute.
     *
     * @since 1.14.0
     *
     * [y coordinate]: @ref xkb_event_pointer_motion::y
     *
     */
    XKB_POINTER_MOTION_ABSOLUTE_Y  = (1 << 2)
};

/**
 * @struct xkb_event_pointer_motion
 * @ingroup abi-struct-contract
 *
 * Description of a pointer motion.
 *
 * @note This struct uses a **size-based versioning**;
 * see @ref abi-struct-contract for further details.
 *
 * @sa `enum xkb_pointer_motion_flags`
 * @sa `xkb_event::xkb_event_get_pointer_motion()`
 * @sa `::XKB_EVENT_TYPE_POINTER_MOTION`
 *
 * @since 1.14.0
 */
struct xkb_event_pointer_motion {
    /**
     * Size of this structure in bytes.
     *
     * @sa @ref abi-struct-contract
     *
     * @since 1.14.0
     */
    uint32_t size;
    /**
     * [Motions flags](@ref xkb_pointer_motion_flags)
     *
     * @invariant Value is a mask of the enumerators of
     * `enum xkb_pointer_motion_flags`.
     *
     * @since 1.14.0
     */
    uint32_t flags;
    /**
     * **x** coordinate
     *
     * @sa `::XKB_POINTER_MOTION_ABSOLUTE_X`
     *
     * @since 1.14.0
     */
    int32_t x;
    /**
     * **y** coordinate
     *
     * @sa `::XKB_POINTER_MOTION_ABSOLUTE_Y`
     *
     * @since 1.14.0
     */
    int32_t y;
};

/**
 * Get the [pointer motion] corresponding to a [state event][event] of type
 * `::XKB_EVENT_TYPE_POINTER_MOTION`.
 * @memberof xkb_event
 *
 * @param[in] event
 *   The event object to process.
 * @param[in,out] motion
 *   A pointer to a [pointer motion] object to update with the [event].
 *
 * @pre The event must have the type `::XKB_EVENT_TYPE_POINTER_MOTION`.
 * Otherwise @p motion is *not* updated.
 *
 * @pre @p motion must point to a zero-initialized struct with
 * [`motion->size`](@ref xkb_event_pointer_motion::size) set per
 * @ref abi-struct-contract.
 *
 * @invariant The library writes only to fields of @p motion that fall
 * within [`motion->size`](@ref xkb_event_pointer_motion::size).
 *
 * @returns `::XKB_SUCCESS` on success, otherwise an [error code]&zwnj;:
 * - Errors from ABI @ref abi-struct-resolution.
 * - `::XKB_ERROR_EVENT_TYPE_MISMATCH` if the [event] type is incorrect.
 *
 * @sa `::XKB_EVENT_TYPE_POINTER_MOTION`
 * @sa `struct xkb_event_pointer_motion`
 *
 * @since 1.14.0
 *
 * [pointer motion]: @ref xkb_event_pointer_motion
 * [event]: @ref xkb_event
 * [error code]: @ref xkb_status
 */
XKB_EXPORT enum xkb_status
xkb_event_get_pointer_motion(const struct xkb_event *event,
                             struct xkb_event_pointer_motion *motion);

/**
 * @enum xkb_pointer_button_state
 * Specifies the state of a button (pressed/released).
 *
 * @sa `struct xkb_event_pointer_button`
 *
 * @since 1.14.0
 */
enum xkb_pointer_button_state {
    /**
     * The pointer button was *released*.
     *
     * @since 1.14.0
     */
    XKB_POINTER_BUTTON_RELEASED,
    /**
     * The pointer button was *pressed*.
     *
     * @since 1.14.0
     */
    XKB_POINTER_BUTTON_PRESSED
};

/**
 * @struct xkb_event_pointer_button
 * @ingroup abi-struct-contract
 *
 * Description of a pointer button action.
 *
 * @note This struct uses a **size-based versioning**;
 * see @ref abi-struct-contract for further details.
 *
 * @sa `xkb_event::xkb_event_get_pointer_button()`
 * @sa `::XKB_EVENT_TYPE_POINTER_BUTTON`
 *
 * @since 1.14.0
 */
struct xkb_event_pointer_button {
    /**
     * Size of this structure in bytes.
     *
     * @sa @ref abi-struct-contract
     *
     * @since 1.14.0
     */
    uint32_t size;
    /**
     * Button index
     *
     * @since 1.14.0
     */
    uint32_t button;
    /**
     * Number of *clicks* reported in this single event.
     *
     * - `0` denotes a plain press/release described in `#state`.
     * - A value greater than `0` denotes a complete press-release cycle:
     *   `1` for a single click, `2` for a double-click, etc.
     *
     *   *Timing* considerations (e.g. durations between each atomic button
     *   state change) are the responsibility of the display server.
     *
     * @since 1.14.0
     */
    uint8_t count;
    /**
     * Button [state](@ref xkb_pointer_button_state).
     *
     * Meaningful only when `#count` is `0`.
     *
     * @invariant Value is a mask of the enumerators of
     * `enum xkb_pointer_button_state`.
     *
     * @since 1.14.0
     */
    uint8_t state;
    /**
     * @private
     *
     * Reserved for future extensions.
     *
     * @pre Must be set to `0` by the owner.
     */
    uint8_t reserved0[2];
};

/**
 * Get the [pointer button] corresponding to a [state event][event] of type
 * `::XKB_EVENT_TYPE_POINTER_BUTTON`.
 * @memberof xkb_event
 *
 * @param[in] event
 *   The event object to process.
 * @param[in,out] button
 *   A pointer to a [pointer button] object to update with the [event].
 *
 * @pre The event must have the type `::XKB_EVENT_TYPE_POINTER_BUTTON`.
 * Otherwise @p button is *not* updated.
 *
 * @pre @p button must point to a zero-initialized struct with
 * [`button->size`](@ref xkb_event_pointer_button::size) set per
 * @ref abi-struct-contract.
 *
 * @invariant The library writes only to fields of @p button that fall
 * within [`button->size`](@ref xkb_event_pointer_button::size).
 *
 * @returns `::XKB_SUCCESS` on success, otherwise an [error code]&zwnj;:
 * - Errors from ABI @ref abi-struct-resolution.
 * - `::XKB_ERROR_EVENT_TYPE_MISMATCH` if the [event] type is incorrect.
 *
 * @sa `::XKB_EVENT_TYPE_POINTER_BUTTON`.
 * @sa `struct xkb_event_pointer_button`
 *
 * @since 1.14.0
 *
 * [pointer button]: @ref xkb_event_pointer_button
 * [event]: @ref xkb_event
 * [error code]: @ref xkb_status
 */
XKB_EXPORT enum xkb_status
xkb_event_get_pointer_button(const struct xkb_event *event,
                             struct xkb_event_pointer_button *button);

/**
 * Get the virtual console index or offset associated to a [state event][event]
 * of type `::XKB_EVENT_TYPE_SWITCH_VIRTUAL_CONSOLE`.
 * @memberof xkb_event
 *
 * @param[in]  event
 *   The event object to process.
 * @param[out] index_or_offset
 *   A pointer to store the absolute or relative virtual console target.
 * @param[out] is_offset
 *   A pointer to store whether @p index_or_offset is an *index* (`false`)
 *   or an *offset* (`true`).
 *
 * @pre The event must be `::XKB_EVENT_TYPE_SWITCH_VIRTUAL_CONSOLE`.
 * Otherwise @p index_or_offset and @p is_offset are *not* updated.
 *
 * @returns `::XKB_SUCCESS` on success, otherwise an [error code]&zwnj;:
 * - `::XKB_ERROR_EVENT_TYPE_MISMATCH` if the [event] type is incorrect.
 *
 * @sa `xkb_machine::xkb_machine_process_key()`
 *
 * @since 1.14.0
 *
 * [event]: @ref xkb_event
 * [error code]: @ref xkb_status
 */
XKB_EXPORT enum xkb_status
xkb_event_get_virtual_console(const struct xkb_event *event,
                              int8_t *index_or_offset, bool *is_offset);

/**
 * @struct xkb_events
 * Opaque keyboard event collection object.
 *
 * An `xkb_events` batch collects [keyboard events](@ref xkb_event)
 * produced atomically by a single call to a `process_*` function such as
 * `xkb_machine::xkb_machine_process_key()`. Events are consumed
 * sequentially via `xkb_events_next()`. The collection is reset on each
 * `process_*` call.
 *
 * @heap_single_ownership{xkb_events,xkb_context}
 *
 * @sa `xkb_events_new()`
 * @sa `xkb_events_next()`
 * @sa `xkb_events_destroy()`
 * @sa `xkb_machine::xkb_machine_process_key()`
 * @sa `xkb_machine::xkb_machine_process_synthetic()`
 *
 * @since 1.14.0
 */
struct xkb_events;

/**
 * @enum xkb_events_flags
 *
 * Flags for `xkb_events_config::flags`.
 *
 * @sa `xkb_events::xkb_events_new()`.
 *
 * @since 1.14.0
 */
enum xkb_events_flags {
    /**
     * Do not apply any flags: the corresponding [event collection]
     * will behave as a **batch** of [events].
     *
     * @since 1.14.0
     *
     * [event collection]: @ref xkb_events
     * [events]: @ref xkb_event
     */
    XKB_EVENTS_NO_FLAGS = 0
};

/**
 * @struct xkb_events_config
 * @ingroup abi-struct-contract
 *
 * Configuration for `xkb_events::xkb_events_new()`.
 *
 * @note This struct uses a **size-based versioning**;
 * see @ref abi-struct-contract for further details.
 *
 * @sa `xkb_events::xkb_events_new()`
 *
 * @since 1.14.0
 */
struct xkb_events_config {
    /**
     * Size of this structure in bytes.
     *
     * @sa @ref abi-struct-contract
     *
     * @since 1.14.0
     */
    uint32_t size;
    /**
     * [Flags] to control the behavior of [events collections].
     *
     * @pre Value must be a mask of the enumerators of `enum xkb_events_flags`.
     *
     * @par Default
     * `0`: `::XKB_EVENTS_NO_FLAGS`
     *
     * @since 1.14.0
     *
     * [Flags]: @ref xkb_events_flags
     * [events collections]: @ref xkb_events
     */
    uint32_t flags;
};

/**
 * Create a new [event] collection object.
 * @memberof xkb_events
 *
 * @param[in] context
 *   The context in which to create the object.
 *   @transfer_owned{the returned `xkb_events`}
 * @param[in] config
 *   Configuration to control the collection behavior, or `NULL` for
 *   the defaults: an `xkb_events_config` struct with `size` set per
 *   @ref abi-struct-contract and all other fields zeroed.
 * @param[out] status
 *   Pointer to store the resulting [status code], or `NULL` if not needed.
 *
 * @pre @p config must point to a zero-initialized struct with
 * [`config->size`](@ref xkb_events_config::size) set per
 * @ref abi-struct-contract.
 *
 * @returns A newly allocated [event] collection, or `NULL` on failure.
 * The caller owns the returned object and must release it with
 * `xkb_events_destroy()`.
 *
 * @post if `status` is not `NULL`, `*status` is set to `::XKB_SUCCESS`
 * on *success* or to an [error code] corresponding to the failure.
 * Possible errors are:
 * - Errors from ABI @ref abi-struct-resolution.
 * - `::XKB_ERROR_ALLOCATION_FAILURE`
 * - `::XKB_ERROR_UNSUPPORTED_EVENTS_FLAGS`
 *
 * @sa `struct xkb_events_config`
 * @sa `xkb_events_destroy()`
 * @sa `xkb_events_next()`
 * @sa `xkb_machine::xkb_machine_process_key()`
 *
 * @since 1.14.0
 *
 * [event]: @ref xkb_event
 * [status code]: @ref xkb_status
 * [error code]: @ref xkb_status
 */
XKB_EXPORT struct xkb_events *
xkb_events_new(struct xkb_context *context,
               const struct xkb_events_config *config,
               enum xkb_status *status);

/**
 * Free an [event] collection object.
 * @memberof xkb_events
 *
 * @param[in] events
 *     The [event] collection object.
 *     If it is `NULL`, this function does nothing.
 *
 * @sa `xkb_events_new()`
 *
 * @since 1.14.0
 *
 * [event]: @ref xkb_event
 */
XKB_EXPORT void
xkb_events_destroy(struct xkb_events *events);

/**
 * Get the next [event] from an [event] collection.
 * @memberof xkb_events
 *
 * @param[in] events The [event] collection.
 *
 * @returns The **[borrowed](@ref transfer-frame)** next [event],
 * or `NULL` if there are no more events to read.
 *
 * @snippet{doc} include/xkbcommon/xkbcommon.h event-lifetime
 *
 * @since 1.14.0
 *
 * [event]: @ref xkb_event
 * [frame]: @ref frame-def
 */
XKB_EXPORT const struct xkb_event *
xkb_events_next(struct xkb_events *events);

/** @} */

/**
 * @defgroup keyboard-server-state Keyboard server state machine
 * @ingroup keyboard-state
 *
 * Creating, destroying and manipulating *server* state machine.
 *
 * @{
 */

/**
 * @struct xkb_machine_builder
 * Opaque builder object to configure an `xkb_machine`.
 *
 * Create with `xkb_machine_builder_new()`, configure with the
 * `xkb_machine_builder_*()` functions, then build the state machine with
 * `xkb_machine::xkb_machine_new()`.
 * The builder object may be reused to create multiple `xkb_machine` objects
 * and destroyed when no longer needed. If a single `xkb_machine` object is
 * built, then the builder may be destroyed immediately after
 * `xkb_machine::xkb_machine_new()` returns.
 *
 * @ref_counted{xkb_machine_builder,xkb_keymap}
 *
 * @sa `struct xkb_machine_builder_config`
 * @sa `xkb_machine_builder::xkb_machine_builder_new()`
 * @sa `xkb_machine::xkb_machine_new()`
 *
 * @since 1.14.0
 */
struct xkb_machine_builder;

/**
 * @enum xkb_machine_builder_flags
 * Flags for `xkb_machine_builder_config::flags`.
 *
 * @sa `xkb_machine_builder::xkb_machine_builder_new()`
 *
 * @since 1.14.0
 */
enum xkb_machine_builder_flags {
    /**
     * Do not apply any flags.
     *
     * @since 1.14.0
     */
    XKB_MACHINE_BUILDER_NO_FLAGS = 0
};

/**
 * @enum xkb_machine_flags
 * Flags for `xkb_machine_builder_config::machine_flags`.
 *
 * @sa `xkb_machine_builder::xkb_machine_builder_new()`
 *
 * @since 1.14.0
 */
enum xkb_machine_flags {
    /**
     * Do not apply any flags.
     *
     * @since 1.14.0
     */
    XKB_MACHINE_NO_FLAGS = 0,
    /**
     * Enable **server actions**.
     *
     * When this flag is enabled, all keys with [server actions] bound to
     * them generate server events instead of usual key press and release
     * events.
     *
     * @since 1.14.0
     *
     * [server actions]: @ref server-actions
     */
    XKB_MACHINE_SERVER_ACTIONS = (1 << 0),
    /**
     * Disable automated fix for keys combining modifiers and layout switch.
     *
     * This flag is intended for debugging. See
     * @ref auto-fix-layout-switch-on-modifier-key "Automatic behavior fixes"
     * for further details.
     *
     * @since 1.14.0
     */
    XKB_MACHINE_DISABLE_LAYOUT_SWITCH_ON_MODIFIER_KEY_FIX = (1 << 1),
    /**
     * Make [modifier actions] unlock on key press rather than the default
     * on key release.
     *
     * It makes [`SetMods(…, clearLocks)`][SetMods],
     * [`LatchMods(…, clearLocks)`][LatchMods] and
     * [`LockMods(…, affect=unlock)`][LockMods] act if
     * [`unlockOnPress=true`][unlockOnPress] for actions without an
     * explicit [`unlockOnPress`][unlockOnPress] parameter.
     *
     * @since 1.14.0
     *
     * [modifier actions]: @ref modifiers-actions
     * [SetMods]: @ref set-mods-action
     * [LatchMods]: @ref latch-mods-action
     * [LockMods]: @ref lock-mods-action
     * [unlockOnPress]: @ref unlockOnPress
     */
    XKB_MACHINE_UNLOCK_MODS_ON_PRESS = (1 << 2)
};

/**
 * @struct xkb_machine_builder_config
 * @ingroup abi-struct-contract
 *
 * Configuration for `xkb_machine_builder::xkb_machine_builder_new()`.
 *
 * @note This struct uses a **size-based versioning**;
 * see @ref abi-struct-contract for further details.
 *
 * @sa `struct xkb_machine_builder`
 *
 * @since 1.14.0
 */
struct xkb_machine_builder_config {
    /**
     * Size of this structure in bytes.
     *
     * @sa @ref abi-struct-contract
     *
     * @since 1.14.0
     */
    uint32_t size;
    /**
     * [Flags] to control the behavior of [state machine builders].
     *
     * @pre Value must be a mask of the enumerators of
     * `enum xkb_machine_builder_flags`.
     *
     * @par Default
     * `0`: `::XKB_MACHINE_BUILDER_NO_FLAGS`
     *
     * @since 1.14.0
     *
     * [Flags]: @ref xkb_machine_builder_flags
     * [state machine builders]: @ref xkb_machine_builder
     */
    uint32_t builder_flags;
    /**
     * [Flags] to control the behavior of [state machines].
     *
     * @pre Value must be a mask of the enumerators of
     * `enum xkb_machine_flags`.
     *
     * @par Default
     * `0`: `::XKB_MACHINE_NO_FLAGS`
     *
     * @since 1.14.0
     *
     * [Flags]: @ref xkb_machine_flags
     * [state machines]: @ref xkb_machine
     */
    uint32_t machine_flags;
};

/**
 * Create a new `xkb_machine` builder object.
 * `xkb_machine` objects can then be created from the builder using
 * `xkb_machine::xkb_machine_new()`.
 * @memberof xkb_machine_builder
 *
 * @param[in] keymap
 *   The keymap which the state machine will use.
 *   @transfer_owned{the returned `xkb_machine`}
 * @param[in] config
 *   Configuration to control the builder behavior, or `NULL` for
 *   the defaults: an `xkb_machine_builder_config` struct with `size`
 *   set per @ref abi-struct-contract and all other fields zeroed.
 * @param[out] status
 *   Pointer to store the resulting [status code], or `NULL` if not needed.
 *
 * @pre @p config must point to a zero-initialized struct with
 * [`config->size`](@ref xkb_machine_builder_config::size) set per
 * @ref abi-struct-contract.
 *
 * @returns A new `xkb_machine` builder object, or `NULL` on failure.
 *
 * @post if `status` is not `NULL`, `*status` is set to `::XKB_SUCCESS`
 * on *success* or to an [error code] corresponding to the failure.
 * Possible errors are:
 * - Errors from ABI @ref abi-struct-resolution.
 * - `::XKB_ERROR_ALLOCATION_FAILURE`
 * - `::XKB_ERROR_UNSUPPORTED_MACHINE_BUILDER_FLAGS`
 * - `::XKB_ERROR_UNSUPPORTED_MACHINE_FLAGS`
 *
 * @sa `struct xkb_machine_builder_config`
 * @sa `xkb_machine_builder_ref()`
 * @sa `xkb_machine_builder_unref()`
 * @sa `xkb_machine::xkb_machine_new()`
 *
 * @since 1.14.0
 *
 * [status code]: @ref xkb_status
 * [error code]: @ref xkb_status
 */
XKB_EXPORT struct xkb_machine_builder *
xkb_machine_builder_new(struct xkb_keymap *keymap,
                        const struct xkb_machine_builder_config *config,
                        enum xkb_status *status);

/**
 * Take a new reference on an `xkb_machine` builder object.
 * @memberof xkb_machine_builder
 *
 * @param[in] builder The builder to reference.
 *
 * @returns The passed-in builder.
 *
 * @since 1.14.0
 */
XKB_EXPORT struct xkb_machine_builder *
xkb_machine_builder_ref(struct xkb_machine_builder *builder);

/**
 * Release a reference on an `xkb_machine` builder object, and possibly free it.
 * @memberof xkb_machine_builder
 *
 * @param[in] builder The `xkb_machine` builder. If it is `NULL`, this function
 *                    does nothing.
 *
 * @sa `xkb_machine_builder_new()`
 * @sa `xkb_machine_builder_ref()`
 *
 * @since 1.14.0
 */
XKB_EXPORT void
xkb_machine_builder_unref(struct xkb_machine_builder *builder);

/**
 * Get the keymap which a `xkb_machine_builder` object is using.
 * @memberof xkb_machine_builder
 *
 * @param[in] builder The state machine builder object.
 *
 * @returns The **[borrowed](@ref transfer-retained)** keymap which was passed
 * to `xkb_machine_builder_new()` when creating this `xkb_machine_builder`
 * object.
 *
 * @warning This function does not take a new reference on the keymap; you must
 * explicitly reference it yourself if you plan to use it beyond the
 * lifetime of the `xkb_machine_builder` object.
 *
 * @since 1.14.0
 */
XKB_EXPORT struct xkb_keymap *
xkb_machine_builder_get_keymap(const struct xkb_machine_builder *builder);

/**
 * @enum xkb_a11y_flags
 * @ingroup keyboard-state
 * Flags for `xkb_machine_builder_a11y_update::flags`.
 *
 * These flags configure the accessibility (*a11y*) features.
 *
 * @since 1.14.0
 */
enum xkb_a11y_flags {
    /**
     * Do not apply any flags.
     *
     * @since 1.14.0
     */
    XKB_A11Y_NO_FLAGS = 0,
    /**
     * If both `::XKB_A11Y_STICKY_KEYS_NO_SIMULTANEOUS_KEYS` and
     * `::XKB_KEYBOARD_CONTROL_A11Y_STICKY_KEYS` are activated, they enable
     * users to deactivate [sticky keys] whenever two keys or more are pressed
     * simultaneously.
     *
     * @sa `::XKB_KEYBOARD_CONTROL_A11Y_STICKY_KEYS`
     *
     * @since 1.14.0
     *
     * [sticky keys]: @ref XKB_KEYBOARD_CONTROL_A11Y_STICKY_KEYS
     */
    XKB_A11Y_STICKY_KEYS_NO_SIMULTANEOUS_KEYS = (1 << 0),
    /**
     * If both `::XKB_A11Y_STICKY_KEYS_LATCH_TO_LOCK` and
     * `::XKB_KEYBOARD_CONTROL_A11Y_STICKY_KEYS` are activated, they enable
     * users to [lock] modifier keys without requiring special locking keys.
     * The user can press a [latch] modifier twice in a row to lock it, and
     * then unlock it by pressing it one more time.
     *
     * @sa `::XKB_KEYBOARD_CONTROL_A11Y_STICKY_KEYS`
     *
     * @since 1.14.0
     *
     * [latch]: @ref latched-mod-def
     * [lock]:  @ref locked-mod-def
     */
    XKB_A11Y_STICKY_KEYS_LATCH_TO_LOCK = (1 << 1),
    /**
     * Without this option, the [latch] keys are only triggers if keys are
     * strictly *sequentially tapped*, e.g.:
     * 1. `ISO_Level2_Latch` ↓
     * 2. `ISO_Level2_Latch` ↑
     * 3. `A` ↓
     * 4. `A` ↑
     *
     * If one wants *multiple* active latches, they must be tapped in sequence:
     * e.g.:
     * 1. `ISO_Level2_Latch` ↓
     * 2. `ISO_Level2_Latch` ↑
     * 3. `ISO_Level3_Latch` ↓
     * 4. `ISO_Level3_Latch` ↑
     * 5. `A` ↓
     * 6. `A` ↑
     *
     * This option relaxes the strict sequence requirement and enables operating
     * keys that do not break latches *simultaneously* with a [latch] key, e.g.:
     * 1. `ISO_Level2_Latch` ↓
     * 2. `ISO_Level3_Latch` ↓
     * 3. `ISO_Level2_Latch` ↑
     * 4. `ISO_Level3_Latch` ↑
     * 5. `A` ↓
     * 6. `A` ↑
     *
     * This is an extension to the X11 XKB protocol and is enabled by default
     * when using `::XKB_KEYMAP_FORMAT_TEXT_V2`.
     *
     * @since 1.14.0
     *
     * [latch]: @ref latched-mod-def
     */
    XKB_A11Y_LATCH_SIMULTANEOUS_KEYS = (1 << 2)
};

/**
 * @struct xkb_machine_builder_a11y_update
 * @ingroup abi-struct-contract
 *
 * Accessibility update for
 * `xkb_machine_builder::xkb_machine_builder_update_a11y()`.
 *
 * @note This struct uses a **size-based versioning**;
 * see @ref abi-struct-contract for further details.
 *
 * @sa `enum xkb_a11y_flags`
 * @sa `xkb_machine_builder::xkb_machine_builder_update_a11y()`
 *
 * @since 1.14.0
 */
struct xkb_machine_builder_a11y_update {
    /**
     * Size of this structure in bytes.
     *
     * @sa @ref abi-struct-contract
     *
     * @since 1.14.0
     */
    uint32_t size;
    /**
     * Mask of [accessibility flags] to modify.
     *
     * @pre Value must be a mask of the enumerators of
     * `enum xkb_a11y_flags`.
     *
     * @par Default
     * `0`: `::XKB_A11Y_NO_FLAGS`
     *
     * @since 1.14.0
     *
     * [accessibility flags]: @ref xkb_a11y_flags
     */
    uint32_t affect_flags;
    /**
     * Mask of [accessibility flags] to set or unset.
     *
     * Flags in #affect_flags but not in #flags are cleared.
     * Flags outside #affect_flags are not changed.
     *
     * @pre Value must be a mask of the enumerators of
     * `enum xkb_a11y_flags`.
     *
     * @par Default
     * `0`: `::XKB_A11Y_NO_FLAGS`
     *
     * @since 1.14.0
     *
     * [accessibility flags]: @ref xkb_a11y_flags
     */
    uint32_t flags;
};

/**
 * Update the accessibility flags of an `xkb_machine_builder` object.
 * @memberof xkb_machine_builder
 *
 * @param[in,out] builder The `xkb_machine` builder object to modify.
 * @param[in]     update  Accessibility update object.
 *
 * @pre @p update must point to a zero-initialized struct with
 * [`update->size`](@ref xkb_machine_builder_a11y_update::size) set per
 * @ref abi-struct-contract.
 *
 * @returns `::XKB_SUCCESS` on success, otherwise an [error code].
 * Possible errors are:
 * - Errors from ABI @ref abi-struct-resolution
 * - `::XKB_ERROR_UNSUPPORTED_A11Y_FLAGS`
 *
 * @sa `struct xkb_machine_builder_a11y_update`
 *
 * @since 1.14.0
 *
 * [error code]: @ref xkb_status
 */
XKB_EXPORT enum xkb_status
xkb_machine_builder_update_a11y(
    struct xkb_machine_builder *builder,
    const struct xkb_machine_builder_a11y_update *update
);

/**
 * @struct xkb_machine_builder_mods_remap_update
 * @ingroup abi-struct-contract
 *
 * Modifiers remapping update for
 * `xkb_machine_builder::xkb_machine_builder_update_mods_remap()`.
 *
 * Remap a modifier combination, e.g. to make `Control+Alt` act as
 * `LevelThree` (`AltGr`). This helps improve *compatibility* across platforms.
 *
 * The remapping takes effect only using
 * `xkb_machine::xkb_machine_process_key()` and under certain
 * conditions:
 *
 * - The corresponding *effective* modifiers are active.
 * - The key being processed has a type that does *not* use any of the *source*
 *   modifiers.
 * - There is no other remapping entry with the source modifiers being a
 *   superset of this entry. E.g. `Control+Alt` has priority over `Control`.
 *
 * @figure@figcaption
 * Example: remap `Control+Alt` to `LevelThree`.
 * @endfigcaption
 * @snippet{trimleft} "test/server-state.c" xkb_machine_builder_mods_remap_update_example
 * @endfigure
 *
 * @note This struct uses a **size-based versioning**;
 * see @ref abi-struct-contract for further details.
 *
 * @sa `xkb_keymap::xkb_keymap_mod_get_mask()`
 * @sa `xkb_machine_builder::xkb_machine_builder_update_mods_remap()`
 *
 * @since 1.14.0
 */
struct xkb_machine_builder_mods_remap_update {
    /**
     * Size of this structure in bytes.
     *
     * @sa @ref abi-struct-contract
     *
     * @since 1.14.0
     */
    uint32_t size;
    /**
     * Modifier combination to remap, using their [encoding].
     * Must be non-zero, unless both #source and #target are 0 to clear all
     * entries.
     *
     * @since 1.14.0
     *
     * [encoding]: @ref modifiers-encoding
     */
    xkb_mod_mask_t source;
    /**
     * Modifier combination to remap to, using their [encoding], or 0 to remove
     * the entry for #source. If both #source and #target are 0, all
     * entries are cleared.
     *
     * @since 1.14.0
     *
     * [encoding]: @ref modifiers-encoding
     */
    xkb_mod_mask_t target;
};

/**
 * Update the modifiers remapping of an `xkb_machine_builder` object.
 * @memberof xkb_machine_builder
 *
 * @param[in,out] builder The `xkb_machine` builder object to modify.
 * @param[in]     update  Modifiers remapping update object.
 *
 * @pre @p update must point to a zero-initialized struct with
 * [`update->size`](@ref xkb_machine_builder_mods_remap_update::size)
 * set per @ref abi-struct-contract.
 *
 * @returns `::XKB_SUCCESS` on success, otherwise an [error code].
 * Possible errors are:
 * - Errors from ABI @ref abi-struct-resolution.
 * - `::XKB_ERROR_ALLOCATION_FAILURE`
 * - `::XKB_ERROR_UNSUPPORTED_MODIFIER_MASK`
 *
 * @sa `struct xkb_machine_builder_mods_remap_update`
 *
 * @since 1.14.0
 *
 * [error code]: @ref xkb_status
 */
XKB_EXPORT enum xkb_status
xkb_machine_builder_update_mods_remap(
    struct xkb_machine_builder *builder,
    const struct xkb_machine_builder_mods_remap_update *update
);

/**
 * @struct xkb_machine_builder_shortcut_override_update
 * @ingroup abi-struct-contract
 *
 * Update a layout substitution of the shortcut layout overrides for
 * `xkb_machine_builder::xkb_machine_builder_update_shortcut_override()`
 *
 * When any of the specified modifiers (see #mods and #affect_mods) is active,
 * the effective layout #source is substituted with layout #target in key
 * processing. This ensures a consistent user experience with keyboard
 * shortcuts across the layouts.
 *
 * @figure@figcaption
 * Example: substitute layout #0 with layout #1 when any of the modifiers
 * `Control`, `Alt` and `Super` triggers shortcut overrides.
 * @endfigcaption
 * @snippet{trimleft} "test/server-state.c" shortcut_layout_update_example_1
 * @endfigure
 *
 * @figure@figcaption
 * Example: all layouts will behave as if using the *first* layout any of the
 * modifiers `Control`, `Alt` and `Super` triggers shortcut overrides.
 * @endfigcaption
 * @snippet{trimleft} "test/server-state.c" shortcut_layout_update_example_2
 * @endfigure
 *
 * @figure@figcaption
 * Example: substitute layout #0 with #2 for modifiers `Control` and `Alt`,
 * substitute layout #1 with #3 for modifier `Super`.
 * @endfigcaption
 * @snippet{trimleft} "test/server-state.c" shortcut_layout_update_example_3
 * @endfigure
 *
 * @note This struct uses a **size-based versioning**;
 * see @ref abi-struct-contract for further details.
 *
 * @sa `xkb_layout_index_t`
 * @sa @ref modifiers-encoding
 * @sa `xkb_machine_builder::xkb_machine_builder_update_shortcut_override()`
 *
 * @since 1.14.0
 */
struct xkb_machine_builder_shortcut_override_update {
    /**
     * Size of this structure in bytes.
     *
     * @sa @ref abi-struct-contract
     *
     * @since 1.14.0
     */
    uint32_t size;
    /**
     * Source layout to substitute.
     *
     * If set to `::XKB_LAYOUT_INVALID`, then #source and #target are ignored
     * and all the active substitution entries are modified with the other
     * fields.
     *
     * @since 1.14.0
     */
    xkb_layout_index_t source;
    /**
     * Target layout to substitute to #source when any of the specified
     * modifiers (see #mods and #affect_mods) are active.
     *
     * If set to `::XKB_LAYOUT_INVALID` or #source, then the substitution is
     * deactivated for layout #source.
     *
     * @since 1.14.0
     */
    xkb_layout_index_t target;
    /**
     * Modifiers affected by the update, using their [encoding].
     *
     * If set to `0`, then #affect_mods and #mods are ignored.
     *
     * See #mods.
     *
     * @since 1.14.0
     *
     * [encoding]: @ref modifiers-encoding
     */
    xkb_mod_mask_t affect_mods;
    /**
     * Modifiers triggering the layout substitution, using their [encoding].
     *
     * - If there was no previous mapping (#source, #target):
     *   - Modifiers in both #affect_mods and #mods are set.
     * - Otherwise:
     *   - Previous modifiers in #affect_mods but not in #mods are cleared.
     *   - Previous modifiers outside #affect_mods are left unchanged.
     *   - Modifiers in #affect_mods and #mods but not in previous modifiers
     *     are added.
     *
     * @since 1.14.0
     *
     * [encoding]: @ref modifiers-encoding
     */
    xkb_mod_mask_t mods;
};

/**
 * Update layout substitution of the shortcut layout overrides.
 * @memberof xkb_machine_builder
 *
 * @param[in,out] builder The `xkb_machine` builder object to modify.
 * @param[in]     update  Shortcut layout substitution update object.
 *
 * @pre @p update must point to a zero-initialized struct with
 * [`update->size`](@ref xkb_machine_builder_shortcut_override_update::size)
 * set per @ref abi-struct-contract.
 *
 * @returns `::XKB_SUCCESS` on success, otherwise an [error code].
 * Possible errors are:
 * - Errors from ABI @ref abi-struct-resolution.
 * - `::XKB_ERROR_ALLOCATION_FAILURE`
 * - `::XKB_ERROR_UNSUPPORTED_MODIFIER_MASK`
 * - `::XKB_ERROR_OUT_OF_KEYMAP_RANGE_LAYOUT`
 *
 * @sa `struct xkb_machine_builder_shortcut_override_update`
 *
 * @since 1.14.0
 *
 * [error code]: @ref xkb_status
 */
XKB_EXPORT enum xkb_status
xkb_machine_builder_update_shortcut_override(
    struct xkb_machine_builder *builder,
    const struct xkb_machine_builder_shortcut_override_update *update
);

/**
 * Create a new keyboard state machine object.
 * @memberof xkb_machine
 *
 * This entry point is intended for *server* applications; *client* applications
 * should not run a state machine locally: instead they should use the
 * `xkb_state` API and process server state update using
 * `xkb_state::xkb_state_update_mask()`.
 * See @ref server-client-state for further information.
 *
 * @param[in] builder
 *   The [builder](@ref xkb_machine_builder) object from which
 *   to create the state machine.
 * @param[out] status
 *   Pointer to store the resulting [status code], or `NULL` if not needed.
 *
 * @returns A new keyboard state machine object, or `NULL` on failure.
 * @transfer_owned{The returned `xkb_machine`,the `xkb_keymap` associated
 * with @p builder}
 *
 * @post if `status` is not `NULL`, `*status` is set to `::XKB_SUCCESS`
 * on *success* or to an [error code] corresponding to the failure.
 * Possible errors are:
 * - `::XKB_ERROR_ALLOCATION_FAILURE`
 *
 * @sa `xkb_machine_builder::xkb_machine_builder_new()`
 *
 * @since 1.14.0
 *
 * [status code]: @ref xkb_status
 * [error code]: @ref xkb_status
 */
XKB_EXPORT struct xkb_machine *
xkb_machine_new(const struct xkb_machine_builder *builder,
                enum xkb_status *status);

/**
 * Take a new reference on a `xkb_machine` object.
 * @memberof xkb_machine
 *
 * @param[in] machine The state machine.
 *
 * @returns The passed in object.
 *
 * @since 1.14.0
 */
XKB_EXPORT struct xkb_machine *
xkb_machine_ref(struct xkb_machine *machine);

/**
 * Release a reference on a `xkb_machine` object, and possibly free it.
 * @memberof xkb_machine
 *
 * @param[in] machine The state machine.  If it is `NULL`, this function does nothing.
 *
 * @since 1.14.0
 */
XKB_EXPORT void
xkb_machine_unref(struct xkb_machine *machine);

/**
 * Get the keymap which a `xkb_machine` object is using.
 * @memberof xkb_machine
 *
 * @param[in] machine The state machine.
 *
 * @returns
 * The [borrowed] keymap which was used to create the `xkb_machine` object, i.e.
 * the keymap passed to `xkb_machine_builder::xkb_machine_builder_new()` when
 * creating the corresponding [builder](@ref xkb_machine_builder) used in
 * `xkb_machine_new()`.
 *
 * @warning This function does not take a new reference on the keymap; you must
 * explicitly reference it yourself if you plan to use it beyond the
 * lifetime of the `xkb_machine` object.
 *
 * [borrowed]: @ref transfer-retained
 *
 * @since 1.14.0
 */
XKB_EXPORT struct xkb_keymap *
xkb_machine_get_keymap(const struct xkb_machine *machine);

/**
 * @enum xkb_layout_out_of_range_mode
 * Modes defining how to bring out-of-range [layout indices] into range.
 *
 * @sa `xkb_machine::xkb_machine_set_layout_out_of_range_policy()`
 *
 * @since 1.14.0
 *
 * [layout indices]: @ref xkb_layout_index_t
 */
enum xkb_layout_out_of_range_mode {
    /**
     * Wrap into range using integer modulus (default).
     *
     * @since 1.14.0
     */
    XKB_LAYOUT_OUT_OF_RANGE_WRAP = 0,
    /**
     * @parblock
     * Clamp into range, i.e. invalid indices are corrected to the closest
     * valid bound (0 or highest [layout index](@ref xkb_layout_index_t)).
     * @endparblock
     *
     * @since 1.14.0
     */
    XKB_LAYOUT_OUT_OF_RANGE_CLAMP,
    /**
     * Redirect to a specific [layout index](@ref xkb_layout_index_t).
     *
     * @sa `xkb_layout_out_of_range_policy::redirect`
     *
     * @since 1.14.0
     */
    XKB_LAYOUT_OUT_OF_RANGE_REDIRECT
};

/**
 * @struct xkb_layout_out_of_range_policy
 * @ingroup abi-struct-contract
 * Configures the policy used to bring out-of-range layout indices into range.
 *
 * If #mode is `::XKB_LAYOUT_OUT_OF_RANGE_REDIRECT`, `redirect` specifies
 * the target layout index; otherwise `redirect` is ignored.
 *
 * @note This struct uses a **size-based versioning**;
 * see @ref abi-struct-contract for further details.
 *
 * @sa `enum xkb_layout_out_of_range_mode`
 * @sa `xkb_machine::xkb_machine_set_layout_out_of_range_policy()`
 *
 * @since 1.14.0
 */
struct xkb_layout_out_of_range_policy {
    /**
     * Size of this structure in bytes.
     *
     * @sa @ref abi-struct-contract
     *
     * @since 1.14.0
     */
    uint32_t size;
    /**
     * [Policy] to use to handle out-of-range layout indices.
     *
     * @pre Value must be a valid enumerator of
     * `enum xkb_layout_out_of_range_mode`.
     *
     * @par Default
     * `0`: `::XKB_LAYOUT_OUT_OF_RANGE_WRAP`
     *
     * @since 1.14.0
     *
     * [Policy]: @ref xkb_layout_out_of_range_mode
     */
    uint32_t mode;
    /**
     * [Layout index to redirect] to when #mode is
     * `::XKB_LAYOUT_OUT_OF_RANGE_REDIRECT`. Ignored otherwise.
     *
     * @sa `xkb_layout_index_t`
     *
     * @since 1.14.0
     *
     * [Layout index to redirect]: @ref xkb_layout_index_t
     */
    xkb_layout_index_t redirect;
};

/**
 * Set the [layout out-of-range policy] of a [state machine].
 * @memberof xkb_machine
 *
 * @par Layout out of range
 * @parblock
 * If the effective layout, after taking into account the [depressed], [latched]
 * and [locked] layout, is out of range (negative or greater than the maximum
 * layout index), it is brought into range according to the current
 * [out-of-range layout policy](@ref xkb_layout_out_of_range_policy).
 * @endparblock
 *
 * @param[in,out] machine
 *   The XKB [state machine] object.
 * @param[in] policy
 *   The [policy] to apply.
 * @param[out] events
 *   The event batch to collect events into. It will be reset before collecting.
 *
 * @pre @p policy must point to a zero-initialized struct with
 * [`policy->size`](@ref xkb_layout_out_of_range_policy::size) set per
 * @ref abi-struct-contract.
 *
 * @returns `::XKB_SUCCESS` on success, otherwise an error code.
 * Possible errors are:
 * - Errors from ABI @ref abi-struct-resolution.
 * - `::XKB_ERROR_UNSUPPORTED_LAYOUT_OUT_OF_RANGE_MODE`
 * - `::XKB_ERROR_OUT_OF_KEYMAP_RANGE_LAYOUT`
 *
 * @sa `enum xkb_layout_out_of_range_mode`
 * @sa `struct xkb_layout_out_of_range_policy`
 *
 * @since 1.14.0
 *
 * [state machine]: @ref xkb_machine
 * [policy]: @ref xkb_layout_out_of_range_policy
 * [layout out-of-range policy]: @ref xkb_layout_out_of_range_policy
 * [depressed]: @ref depressed-group-def
 * [latched]: @ref latched-group-def
 * [locked]: @ref locked-group-def
 */
XKB_EXPORT enum xkb_status
xkb_machine_set_layout_out_of_range_policy(
    struct xkb_machine *machine,
    const struct xkb_layout_out_of_range_policy *policy,
    struct xkb_events *events
);

/**
 * Process a key event – a pair ([keycode], [direction]) – through the XKB
 * [state machine], and collect the resulting [keyboard events] into an
 * [event batch].
 * @memberof xkb_machine
 *
 * Use this function for in-band (device) inputs.
 * Use `xkb_machine_process_synthetic()` instead to update the state machine in
 * response to out-of-band (non-device) inputs, such as UI layout switchers or
 * accessibility settings changes.
 *
 * A series of calls to this function should be consistent; that is, a call
 * with `::XKB_KEY_DOWN` for a key should be matched by an `::XKB_KEY_UP`; if a
 * key is pressed twice, it should be released twice; etc. Otherwise (e.g. due
 * to missed input events), situations like “stuck modifiers” may occur.
 *
 * @param[in,out] machine    The XKB [state machine] object.
 * @param[in]     key        The keycode of the key being operated.
 * @param[in]     direction  The direction of the key operation.
 * @param[out]    events     The event batch to collect events into. It will be
 *                           reset before collecting.
 *
 * @returns `::XKB_SUCCESS` on success, otherwise an error code.
 *
 * @sa `xkb_machine_process_synthetic()`
 *
 * @since 1.14.0
 *
 * [keycode]: @ref xkb_keycode_t
 * [direction]: @ref xkb_key_direction
 * [state machine]: @ref xkb_machine
 * [keyboard events]: @ref xkb_event
 * [event batch]: @ref xkb_events
 */
XKB_EXPORT enum xkb_status
xkb_machine_process_key(struct xkb_machine *machine,
                        xkb_keycode_t key, enum xkb_key_direction direction,
                        struct xkb_events *events);

/**
 * @struct xkb_state_components_update
 * @ingroup abi-struct-contract
 * Latched and locked state components for an out-of-band state update.
 *
 * Carries the modifier, layout and boolean controls assignments for
 * `xkb_synthetic_update`.
 * Used to update latched and locked modifiers and layouts atomically via
 * `xkb_machine::xkb_machine_process_synthetic()`.
 *
 * Which fields are considered is determined by `components`:
 * - `::XKB_STATE_MODS_LATCHED`       → `affect_latched_mods`, `latched_mods`
 * - `::XKB_STATE_MODS_LOCKED`        → `affect_locked_mods`, `locked_mods`
 * - `::XKB_STATE_LAYOUT_LATCHED`     → `latched_layout`
 * - `::XKB_STATE_LAYOUT_LOCKED`      → `locked_layout`
 * - `::XKB_STATE_CONTROLS_EFFECTIVE` → `affect_controls`, `controls`
 *
 * @note This struct uses a **size-based versioning**;
 * see @ref abi-struct-contract for further details.
 *
 * @sa `struct xkb_synthetic_update`
 * @sa `xkb_machine::xkb_machine_process_synthetic()`
 *
 * @since 1.14.0
 */
struct xkb_state_components_update {
    /**
     * Size of this structure in bytes.
     *
     * @sa @ref abi-struct-contract
     *
     * @since 1.14.0
     */
    uint32_t size;
    /**
     * Mask of [state components](@ref xkb_state_component) to update.
     *
     * The following components are meaningful:
     * - `::XKB_STATE_MODS_LATCHED`
     * - `::XKB_STATE_MODS_LOCKED`
     * - `::XKB_STATE_LAYOUT_LATCHED`
     * - `::XKB_STATE_LAYOUT_LOCKED`
     * - `::XKB_STATE_CONTROLS_EFFECTIVE`
     *
     * Other components are ignored.
     *
     * @pre Value must be a mask of the enumerators of
     * `enum xkb_state_component`.
     *
     * @par Default
     * `0`: `::XKB_STATE_NO_COMPONENT`
     *
     * @since 1.14.0
     */
    uint32_t components;
    /**
     * Mask of [latched modifiers] to affect.
     *
     * Only modifiers present in this mask are considered when updating
     * `#latched_mods`. Only considered if `::XKB_STATE_MODS_LATCHED` is
     * set in `#components`.
     *
     * @since 1.14.0
     *
     * [latched modifiers]: @ref latched-mod-def
     */
    xkb_mod_mask_t affect_latched_mods;
    /**
     * Modifiers to set as [latched] or unlatched.
     *
     * Only modifiers in `#affect_latched_mods` are considered. Only
     * considered if `::XKB_STATE_MODS_LATCHED` is set in `#components`.
     *
     * @since 1.14.0
     *
     * [latched]: @ref latched-mod-def
     */
    xkb_mod_mask_t latched_mods;
    /**
     * Mask of [locked modifiers] to affect.
     *
     * Only modifiers present in this mask are considered when updating
     * `#locked_mods`. Only considered if `::XKB_STATE_MODS_LOCKED` is
     * set in `#components`.
     *
     * @since 1.14.0
     *
     * [locked modifiers]: @ref locked-mod-def
     */
    xkb_mod_mask_t affect_locked_mods;
    /**
     * Modifiers to set as [locked] or unlocked.
     *
     * Only modifiers in `#affect_locked_mods` are considered. Only
     * considered if `::XKB_STATE_MODS_LOCKED` is set in `#components`.
     *
     * @since 1.14.0
     *
     * [locked]: @ref locked-mod-def
     */
    xkb_mod_mask_t locked_mods;
    /**
     * Layout to latch.
     *
     * May be out of range (including negative); the layout is brought into
     * range according to the current out-of-range layout policy. Only
     * considered if `::XKB_STATE_LAYOUT_LATCHED` is set in `#components`.
     *
     * @sa `xkb_layout_index_t`
     *
     * @since 1.14.0
     */
    int32_t latched_layout;
    /**
     * Layout to lock.
     *
     * May be out of range (including negative); the layout is brought into
     * range according to the current out-of-range layout policy. Only
     * considered if `::XKB_STATE_LAYOUT_LOCKED` is set in `#components`.
     *
     * @sa `xkb_layout_index_t`
     *
     * @since 1.14.0
     */
    int32_t locked_layout;
    /**
     * Mask of boolean [keyboard controls] to affect.
     *
     * Only considered if `::XKB_STATE_CONTROLS_EFFECTIVE` is set in
     * `#components`.
     *
     * Only controls present in this mask are considered when updating
     * `#controls`.
     *
     * @pre Value must be a mask of the enumerators of
     * `enum xkb_keyboard_control_flags`.
     *
     * @par Default
     * `0`: `::XKB_KEYBOARD_CONTROL_NO_FLAGS`
     *
     * @since 1.14.0
     *
     * [keyboard controls]: @ref xkb_keyboard_control_flags
     */
    uint32_t affect_controls;
    /**
     * Boolean [keyboard controls] to enable or disable.
     *
     * Only considered if `::XKB_STATE_CONTROLS_EFFECTIVE` is set in
     * `#components`.
     *
     * Only controls in `#affect_controls` are considered.
     *
     * @pre Value must be a mask of the enumerators of
     * `enum xkb_keyboard_control_flags`.
     *
     * @par Default
     * `0`: `::XKB_KEYBOARD_CONTROL_NO_FLAGS`
     *
     * @since 1.14.0
     *
     * [keyboard controls]: @ref xkb_keyboard_control_flags
     */
    uint32_t controls;
};

/**
 * @struct xkb_synthetic_update
 * @ingroup abi-struct-contract
 * Request to process an out-of-band atomic update through an `xkb_machine` or
 * `xkb_state`.
 *
 * Used with `xkb_state::xkb_state_update_synthetic()` and
 * `xkb_machine::xkb_machine_process_synthetic()` to atomically
 * apply any combination of:
 * - Latched and locked modifier and layout changes (via `components`)
 * - Boolean keyboard control changes (via `components`)
 *
 * A `NULL` pointer means “not set / no change”.
 *
 * @note This struct uses a **size-based versioning**;
 * see @ref abi-struct-contract for further details.
 *
 * @sa `xkb_state::xkb_state_update_synthetic()`
 * @sa `xkb_machine::xkb_machine_process_synthetic()`
 * @sa `struct xkb_state_components_update`
 *
 * @since 1.14.0
 */
struct xkb_synthetic_update {
    /**
     * Size of this structure in bytes.
     *
     * @sa @ref abi-struct-contract
     *
     * @since 1.14.0
     */
    uint32_t size;
    /**
     * @private
     *
     * Reserved for future extensions.
     *
     * @pre Must be set to `0` by the owner.
     */
    uint32_t reserved0;
    /**
     * Components updates, or `NULL` for no change.
     *
     * @sa `enum xkb_state_component`
     *
     * @since 1.14.0
     */
    const struct xkb_state_components_update *components;
};

/**
 * Process a *synthetic* (out-of-band) atomic update through the XKB
 * [state machine], and collect the resulting [keyboard events] into an
 * [event batch].
 * @memberof xkb_machine
 *
 * Use this function to update the state machine in response to
 * out-of-band (non-device) inputs, such as UI layout switchers or
 * accessibility settings changes.
 * Use `xkb_machine_process_key()` instead for in-band (device) inputs.
 *
 * All changes specified in @p update are applied atomically as a single
 * *frame*: the resulting events reflect the **net** state change at the
 * end of the frame, not intermediate steps. In particular, a
 * `::XKB_EVENT_TYPE_STATE_COMPONENTS` event in the batch represents the
 * cumulative state change for the entire frame — individual intermediate
 * state transitions are not observable.
 *
 * Only latched, locked and control components can be updated out-of-band;
 * depressed components can only change through key presses via
 * `xkb_machine_process_key()`.
 *
 * @param[in,out] machine The XKB [state machine] object.
 * @param[in]     update  The update to apply.
 * @param[out]    events  The event batch to collect events into. It will be
 *                        reset before collecting.
 *
 * @pre @p update must point to a zero-initialized struct with
 * [`update->size`](@ref xkb_synthetic_update::size) set per
 * @ref abi-struct-contract.
 *
 * @returns `::XKB_SUCCESS` on success, otherwise an error code.
 * Possible errors are:
 * - Errors from ABI @ref abi-struct-resolution.
 * - `::XKB_ERROR_UNSUPPORTED_LAYOUT_INDEX`
 *
 * @sa `struct xkb_synthetic_update`
 * @sa `struct xkb_state_components_update`
 * @sa `xkb_machine_process_key()`
 *
 * @since 1.14.0
 *
 * [state machine]: @ref xkb_machine
 * [keyboard events]: @ref xkb_event
 * [event batch]: @ref xkb_events
 */
XKB_EXPORT enum xkb_status
xkb_machine_process_synthetic(struct xkb_machine *machine,
                              const struct xkb_synthetic_update *update,
                              struct xkb_events *events);

/** @} */

/**
 * @defgroup xkb-state Keyboard state objects
 * @ingroup keyboard-state
 *
 * Creating, destroying and manipulating *client*, *server companion* and
 * *legacy server* state.
 *
 * @{
 */

/**
 * @defgroup keyboard-client-state Client keyboard state
 *
 * *Client*-specific API.
 */

/**
 * @defgroup keyboard-server-companion-state Server companion keyboard state
 *
 * `xkb_machine` *companion*-specific API.
 */

/**
 * @defgroup keyboard-legacy-state Legacy server keyboard state
 *
 * *Server*-specific API.
 */

/**
 * @struct xkb_state_client_config
 * @ingroup keyboard-client-state
 * Reserved for future extensions.
 *
 * @sa `xkb_state::xkb_state_new_client()`
 *
 * @since 1.14.0
 */
struct xkb_state_client_config;

/**
 * Create a new keyboard state object for **client** applications.
 * @memberof xkb_state
 * @ingroup keyboard-client-state
 *
 * The state is driven by **serialized state updates** via
 * `xkb_state_update_mask()`.
 *
 * This is the *recommended* constructor for new client applications:
 * - it restricts `xkb_state` operations to a safe client-oriented subset;
 * - it creates `xkb_state` objects with much *smaller* memory footprint
 *   than with `xkb_state_new()`.
 *
 * @param[in] keymap
 *   The keymap which the state will use.
 *   @transfer_borrowed{the returned `xkb_state`}
 * @param[in] config
 *   The configuration to control the state behavior, or `NULL` to use
 *   the defaults.  Currently only `NULL` is accepted.
 * @param[out] status
 *   Pointer to store the resulting [status code], or `NULL` if not needed.
 *
 * @returns A new keyboard state object, or `NULL` on failure.
 *
 * @post if `status` is not `NULL`, `*status` is set to `::XKB_SUCCESS`
 * on *success* or to an [error code] corresponding to the failure.
 * Possible errors are:
 * - Errors from ABI @ref abi-struct-resolution.
 * - `::XKB_ERROR_ALLOCATION_FAILURE`
 *
 * @important `xkb_state` objects created with this constructor cannot be used
 * with the following API:
 * - `xkb_state_update_event()`
 * - `xkb_state_update_key()`
 * - `xkb_state_update_synthetic()`
 * - `xkb_state_update_latched_locked()` *(deprecated)*
 *
 * @sa `struct xkb_state_client_config`
 *
 * @since 1.14.0
 *
 * [status code]: @ref xkb_status
 * [error code]: @ref xkb_status
 */
XKB_EXPORT struct xkb_state *
xkb_state_new_client(struct xkb_keymap *keymap,
                     const struct xkb_state_client_config *config,
                     enum xkb_status *status);
/**
 * @struct xkb_state_server_config
 * @ingroup keyboard-legacy-state
 * Reserved for future extensions.
 *
 * @sa `xkb_state::xkb_state_new_server()`
 *
 * @since 1.14.0
 */
struct xkb_state_server_config;

/**
 * Create a new keyboard state object for **server** applications.
 * @memberof xkb_state
 * @ingroup keyboard-legacy-state
 *
 * State driven directly by **key events**, via
 * `xkb_state_update_key()` or by *synthetic input events*,
 * via `xkb_state_update_synthetic()`.
 *
 * Use this constructor for *server* applications that do not use
 * the full-featured `xkb_machine` API: it restricts `xkb_state`
 * operations to a safe server-oriented subset.
 *
 * @param[in] keymap
 *   The keymap which the state will use.
 *   @transfer_borrowed{the returned `xkb_state`}
 * @param[in] config
 *   The configuration to control the state behavior, or `NULL` to use
 *   the defaults.  Currently only `NULL` is accepted.
 * @param[out] status
 *   Pointer to store the resulting [status code], or `NULL` if not needed.
 *
 * @returns A new keyboard state object, or `NULL` on failure.
 *
 * @post if `status` is not `NULL`, `*status` is set to `::XKB_SUCCESS`
 * on *success* or to an [error code] corresponding to the failure.
 * Possible errors are:
 * - Errors from ABI @ref abi-struct-resolution.
 * - `::XKB_ERROR_ALLOCATION_FAILURE`
 *
 * @important Contrary to `xkb_state_new()`, `xkb_state` objects created
 * with this constructor cannot be used with the following API:
 * - `xkb_state_update_mask()`
 * - `xkb_state_update_event()`
 *
 * @note Prefer `xkb_machine` for new server applications.
 * This constructor exists for *compatibility* with code predating
 * the `xkb_machine` API.
 *
 * @sa `struct xkb_state_server_config`
 *
 * @since 1.14.0
 *
 * [status code]: @ref xkb_status
 * [error code]: @ref xkb_status
 */
XKB_EXPORT struct xkb_state *
xkb_state_new_server(struct xkb_keymap *keymap,
                     const struct xkb_state_server_config *config,
                     enum xkb_status *status);

/**
 * Create a new keyboard state object as an observer of an `xkb_machine`.
 * @memberof xkb_state
 * @ingroup keyboard-server-companion-state
 *
 * Constructor for *server* applications using the `xkb_machine` API:
 * - keymap referenced from @p machine’s keymap;
 * - initialized with @p machine’s state;
 * - creates `xkb_state` objects with much *smaller* memory footprint
 *   than with `xkb_state_new()`;
 * - `xkb_state` operations are restricted to a safe server-oriented subset;
 * - serving as a <em>[query companion]</em> of the corresponding `xkb_machine`.
 *
 * See @ref server-client-state for further information.
 *
 * @note The created state must be kept in sync with the machine using
 * `xkb_state_update_event()`.
 *
 * @note The returned state is independent of the machine’s lifetime.
 *
 * @param[in] machine
 *   The [state machine] whose keymap the new state will use.
 * @param[out] status
 *   Pointer to store the resulting [status code], or `NULL` if not needed.
 *
 * @returns A new keyboard state object, or `NULL` on failure.
 * @transfer_owned{The returned `xkb_state`,the `xkb_keymap` associated with
 * @p machine}
 *
 * @post if `status` is not `NULL`, `*status` is set to `::XKB_SUCCESS`
 * on *success* or to an [error code] corresponding to the failure.
 * Possible errors are:
 * - `::XKB_ERROR_ALLOCATION_FAILURE`
 *
 * @important `xkb_state` objects created with this constructor
 * cannot be used with the following API:
 * - `xkb_state_update_mask()`
 * - `xkb_state_update_key()`
 * - `xkb_state_update_synthetic()`
 * - `xkb_state_update_latched_locked()` *(deprecated)*
 *
 * @sa `struct xkb_machine`
 *
 * @since 1.14.0
 *
 * [state machine]: @ref xkb_machine
 * [query companion]: @ref state-server-companion-role
 * [status code]: @ref xkb_status
 * [error code]: @ref xkb_status
 */
XKB_EXPORT struct xkb_state *
xkb_state_new_from_machine(const struct xkb_machine *machine,
                           enum xkb_status *status);

/**
 * Create a new keyboard state object.
 * @memberof xkb_state
 *
 * @note This is the legacy constructor, predating the `xkb_machine` API.
 * It imposes no restrictions on which update functions may be called,
 * making it easy to accidentally mix incompatible update paths. Prefer
 * the following specialized constructors, which enforce correct API usage
 * at runtime and optimal performance:
 *
 * <dl>
 * <dt>Client</dt>
 * <dd>`xkb_state_new_client()`</dd>
 * <dt>Server</dt>
 * <dd>`xkb_state_new_server()`, or better yet: use the `xkb_machine` API</dd>
 * <dt>Query companion for `xkb_machine`</dt>
 * <dd>`xkb_state_new_from_machine()`</dd>
 * </dl>
 *
 * @param[in] keymap
 *   The keymap which the state will use.
 *   @transfer_owned{the returned `xkb_state`}
 *
 * @returns A new keyboard state object, or `NULL` on failure.
 */
XKB_EXPORT struct xkb_state *
xkb_state_new(struct xkb_keymap *keymap);

/**
 * Take a new reference on a keyboard state object.
 * @memberof xkb_state
 *
 * @param[in] state The [state](@ref xkb_state) to reference.
 *
 * @returns The passed-in object.
 */
XKB_EXPORT struct xkb_state *
xkb_state_ref(struct xkb_state *state);

/**
 * Release a reference on a keyboard state object, and possibly free it.
 * @memberof xkb_state
 *
 * @param[in] state The state.  If it is `NULL`, this function does nothing.
 */
XKB_EXPORT void
xkb_state_unref(struct xkb_state *state);

/**
 * Get the keymap which a keyboard state object is using.
 * @memberof xkb_state
 *
 * @param[in] state
 *   The keyboard state object.<br/>
 *   @transfer_legacy_immutable_call{state}
 *
 * @returns The [borrowed] keymap which was passed to the constructor
 * when creating this state object:
 * - `xkb_state_new()`
 * - `xkb_state_new_client()`
 * - `xkb_state_new_server()`
 * - `xkb_state_new_from_machine()`
 *
 * @warning This function does not take a new reference on the keymap; you must
 * explicitly reference it yourself if you plan to use it beyond the
 * lifetime of the state.
 *
 * [borrowed]: @ref transfer-retained
 */
XKB_EXPORT struct xkb_keymap *
xkb_state_get_keymap(struct xkb_state *state);

/**
 * Update a keyboard state from a set of explicit masks.
 * @memberof xkb_state
 * @ingroup keyboard-client-state
 *
 * This entry point is intended for *client* applications; see
 * @ref server-client-state for details. *Server* applications should use
 * either the recommended modern `xkb_machine` API with the corresponding
 * `xkb_state_update_event()` or the legacy `xkb_state_update_synthetic()`
 * API instead.
 *
 * @param[in,out] state            The keyboard state object.
 * @param[in]     depressed_mods   Modifiers to set as depressed.
 * @param[in]     latched_mods     Modifiers to set as latched.
 * @param[in]     locked_mods      Modifiers to set as locked.
 * @param[in]     depressed_layout Layout to set as depressed.
 * @param[in]     latched_layout   Layout to set as latched.
 * @param[in]     locked_layout    Layout to set as locked.
 *
 * @pre *All* parameters must represent a *consistent* snapshot of the server
 * keyboard state at a single point in time.  In case the server provides only a
 * single layout state (e.g. the effective layout in the Wayland protocol), it
 * should be used for @p locked_layout, while @p depressed_layout and
 * @p latched_layout are both set to `0`.
 *
 * @important If @p state was not created with `xkb_state_new_client()` or
 * `xkb_state_new()`, the call is *rejected* without updating the state,
 * and the misuse is logged as `::XKB_ERROR_UNSUPPORTED_STATE_API`.
 * The return value is `0` in this case, which is indistinguishable from
 * a no-op update.
 *
 * @returns A mask of state components that have changed as a result of
 * the update.  If nothing in the state has changed, returns 0
 * (`::XKB_STATE_NO_COMPONENT`).
 *
 * @sa `enum xkb_state_component`
 * @sa `xkb_state_update_synthetic()`
 * @sa `xkb_state_update_event()`
 *
 * @since 1.14.0: Reject call if the [state role](@ref xkb-state-roles)
 * is incorrect.
 */
XKB_EXPORT enum xkb_state_component
xkb_state_update_mask(struct xkb_state *state,
                      xkb_mod_mask_t depressed_mods,
                      xkb_mod_mask_t latched_mods,
                      xkb_mod_mask_t locked_mods,
                      xkb_layout_index_t depressed_layout,
                      xkb_layout_index_t latched_layout,
                      xkb_layout_index_t locked_layout);

/**
 * Update the keyboard state [components](@ref xkb_state_component) from an
 * [event](@ref xkb_event).
 * @memberof xkb_state
 * @ingroup keyboard-server-companion-state
 *
 * This entry point serves the <em>[companion role]</em> of `xkb_machine`.
 * It is intended for *server* applications and should not be used by *client*
 * applications; see @ref server-client-state for details.
 *
 * It enables server applications to use `xkb_state` as the observable state
 * companion to an `xkb_machine`: feed each event produced by
 * `xkb_machine::xkb_machine_process_key()` or
 * `xkb_machine::xkb_machine_process_synthetic()` into this
 * function to keep the observable state in sync.
 *
 * @param[in,out] state
 *   The keyboard state object.
 * @param[in] event
 *   The state event to update from.
 * @param[out] changed
 *   A pointer to the mask of state components that have changed as a result
 *   of the update, or `NULL` to ignore.  If nothing in the state has changed,
 *   the mask is set to 0 (`::XKB_STATE_NO_COMPONENT`).
 *
 * @pre @p state must be created with `xkb_state_new_from_machine()`
 * or `xkb_state_new()`, otherwise the call is *rejected* without updating the
 * state and the misuse is logged as `::XKB_ERROR_UNSUPPORTED_STATE_API`.
 *
 * @returns
 * - `::XKB_SUCCESS` on success;
 * - `::XKB_ERROR_UNSUPPORTED_STATE_API` without updating the state if @p state
 *   was not created with `xkb_state_new_from_machine()` or `xkb_state_new()`.
 * - Otherwise another [error code](@ref xkb_status).
 *
 * @note This function returns an error code rather than a state component
 * delta (unlike other `xkb_state_update_*()` functions), in order to align
 * with `xkb_state_update_synthetic()` API. The delta is optionally available
 * via the @p changed parameter.
 *
 * @sa `xkb_state_new_from_machine()`
 *
 * @since 1.14.0
 *
 * [companion role]: @ref state-server-companion-role
 */
XKB_EXPORT enum xkb_status
xkb_state_update_event(struct xkb_state *state,
                       const struct xkb_event *event,
                       enum xkb_state_component *changed);

/**
 * Update the keyboard state to reflect a given key being pressed or
 * released.
 * @memberof xkb_state
 * @ingroup keyboard-legacy-state
 *
 * This entry point is intended for *server* applications and should not be used
 * by *client* applications; see @ref server-client-state for details.
 *
 * A series of calls to this function should be consistent; that is, a call
 * with `::XKB_KEY_DOWN` for a key should be matched by an `::XKB_KEY_UP`; if a
 * key is pressed twice, it should be released twice; etc. Otherwise (e.g. due
 * to missed input events), situations like “stuck modifiers” may occur.
 *
 * This function is often used in conjunction with the function
 * `xkb_state_key_get_syms()` (or `xkb_state_key_get_one_sym()`), for example,
 * when handling a key event.  In this case, you should prefer to get the
 * keysyms *before* updating the key, such that the keysyms reported for
 * the key event are not affected by the event itself.  This is the
 * conventional behavior.
 *
 * @note This is the legacy server entry point and only supports a restricted
 * set of xkbcommon features.  Since 1.14.0, prefer `xkb_machine` for new
 * server applications to enable the full feature set.
 *
 * @param[in,out] state     The keyboard state object.
 * @param[in]     key       The key being operated.
 * @param[in]     direction The direction of the key operation.
 *
 * @important If @p state was not created with `xkb_state_new_server()` or
 * `xkb_state_new()`, the call is *rejected* without updating the state,
 * and the misuse is logged as `::XKB_ERROR_UNSUPPORTED_STATE_API`.
 * The return value is `0` in this case, which is indistinguishable from
 * a no-op update.
 *
 * @returns A mask of state components that have changed as a result of
 * the update.  If nothing in the state has changed, returns 0
 * (`::XKB_STATE_NO_COMPONENT`).
 *
 * @sa `xkb_state_update_mask()`
 *
 * @since 1.14.0: Reject call if the [state role](@ref xkb-state-roles)
 * is incorrect.
 */
XKB_EXPORT enum xkb_state_component
xkb_state_update_key(struct xkb_state *state, xkb_keycode_t key,
                     enum xkb_key_direction direction);

/**
 * Apply a *synthetic* (out-of-band) atomic update to the keyboard state.
 * @memberof xkb_state
 * @ingroup keyboard-legacy-state
 *
 * This entry point is intended for *server* applications and should not be used
 * by *client* applications; see @ref server-client-state for details.
 *
 * - Use this function to update the keyboard state in response to
 *   out-of-band (non-device) inputs, such as UI layout switchers or
 *   accessibility settings changes.
 * - Use `xkb_state_update_key()` instead for in-band (device) inputs.
 * - Use `xkb_state_update_event()` instead when updating from an
 *   [event](@ref xkb_event) produced by `xkb_machine`.
 *
 * Only latched, locked and control components can be updated out-of-band;
 * depressed components can only change through key presses via
 * `xkb_state_update_key()`.
 *
 * @par Layout out of range
 * @parblock
 * If the effective layout, after taking into account the depressed, latched
 * and locked layout, is out of range (negative or greater than the maximum
 * layout index), it is brought into range according to the current
 * [out-of-range layout policy](@ref xkb_layout_out_of_range_policy).
 * @endparblock
 *
 * @note This entry point serves the legacy server use case and only supports a
 * restricted set of xkbcommon features.  Since 1.14.0, prefer `xkb_machine`
 * for new server applications to enable the full feature set.
 *
 * @param[in,out] state
 *   The keyboard state object.
 * @param[in] update
 *   The update to apply.
 * @param[out] changed
 *   A pointer to the mask of state components that have changed as a result of
 *   the update, or `NULL` to ignore.  If nothing in the state has changed, the
 *   mask is set to 0 (`::XKB_STATE_NO_COMPONENT`).
 *
 * @important If @p state was not created with `xkb_state_new_server()` or
 * `xkb_state_new()`, the call is *rejected* without updating the state,
 * and the misuse is logged as `::XKB_ERROR_UNSUPPORTED_STATE_API`.
 * The return value is `0` in this case, which is indistinguishable from
 * a no-op update.
 *
 * @pre @p update must point to a zero-initialized struct with
 * [`update->size`](@ref xkb_synthetic_update::size) set per
 * @ref abi-struct-contract.
 *
 * @returns
 * - `::XKB_SUCCESS` on success;
 * - `::XKB_ERROR_UNSUPPORTED_STATE_API` without updating the state if @p state
 *   was not created with `xkb_state_new_server()` or `xkb_state_new()`.
 * - Otherwise another [error code](@ref xkb_status).
 *
 * @note This function returns an error code rather than a state component
 * delta (unlike other `xkb_state_update_*()` functions), in order to align
 * with the `xkb_machine::xkb_machine_process_synthetic()` API. The delta
 * is optionally available via the @p changed parameter.
 *
 * @sa `struct xkb_synthetic_update`
 * @sa `xkb_state_update_key()`
 * @sa `xkb_machine::xkb_machine_process_synthetic()`
 *
 * @since 1.14.0
 */
XKB_EXPORT enum xkb_status
xkb_state_update_synthetic(struct xkb_state *state,
                           const struct xkb_synthetic_update *update,
                           enum xkb_state_component *changed);

/**
 * Update the keyboard state to change the latched and locked state of
 * the modifiers and layout.
 * @memberof xkb_state
 * @ingroup keyboard-legacy-state
 *
 * @deprecated Use `xkb_state_update_synthetic()` instead.
 *
 * This entry point is intended for *server* applications and should not be used
 * by *client* applications; see @ref server-client-state for details.
 *
 * Use this function to update the latched and locked state according to
 * out-of-band (non-device) inputs, such as UI layout switchers.
 *
 * @par Layout out of range
 * @parblock
 * If the effective layout, after taking into account the depressed, latched and
 * locked layout, is out of range (negative or greater than the maximum layout),
 * it is brought into range. Currently the wrapping behavior cannot be configured
 * using the `xkb_state` API (the `xkb_machine` API does enable configuration).
 * It defaults to wrapping the layout using integer modulus (with negative values
 * wrapping from the end).
 * @endparblock
 *
 * @param[in,out] state The keyboard state object.
 * @param[in]     affect_latched_mods See @p latched_mods.
 * @param[in]     latched_mods
 *     Modifiers to set as latched or unlatched. Only modifiers in
 *     @p affect_latched_mods are considered.
 * @param[in]     affect_latched_layout See @p latched_layout.
 * @param[in]     latched_layout
 *     Layout to latch. Only considered if @p affect_latched_layout is `true`.
 *     May be out of range (including negative) -- see note above.
 * @param[in]     affect_locked_mods See @p locked_mods.
 * @param[in]     locked_mods
 *     Modifiers to set as locked or unlocked. Only modifiers in
 *     @p affect_locked_mods are considered.
 * @param[in]     affect_locked_layout See @p locked_layout.
 * @param[in]     locked_layout
 *     Layout to lock. Only considered if @p affect_locked_layout is `true`.
 *     May be out of range (including negative) -- see note above.
 *
 * @important If @p state was not created with `xkb_state_new_server()` or
 * `xkb_state_new()`, the call is *rejected* without updating the state,
 * and the misuse is logged as `::XKB_ERROR_UNSUPPORTED_STATE_API`.
 * The return value is `0` in this case, which is indistinguishable from
 * a no-op update.
 *
 * @returns A mask of state components that have changed as a result of
 * the update.  If nothing in the state has changed, returns 0
 * (`::XKB_STATE_NO_COMPONENT`).
 *
 * @sa `xkb_state_update_synthetic()`
 *
 * @since 1.14.0: Reject call if the [state role](@ref xkb-state-roles)
 * is incorrect.
 */
XKB_EXPORT enum xkb_state_component
xkb_state_update_latched_locked(struct xkb_state *state,
                                xkb_mod_mask_t affect_latched_mods,
                                xkb_mod_mask_t latched_mods,
                                bool affect_latched_layout,
                                int32_t latched_layout,
                                xkb_mod_mask_t affect_locked_mods,
                                xkb_mod_mask_t locked_mods,
                                bool affect_locked_layout,
                                int32_t locked_layout);

/**
 * Get the keysyms obtained from pressing a particular key in a given
 * keyboard state.
 * @memberof xkb_state
 *
 * Get the keysyms for a key according to the current active layout,
 * modifiers and shift level for the key, as determined by a keyboard
 * state.
 *
 * @param[in]  state
 *   The keyboard state object.<br/>
 *   @transfer_legacy_immutable_call{state}
 * @param[in]  key
 *   The keycode of the key.
 * @param[out] syms_out
 *   An immutable array of keysyms corresponding the
 *   key in the given keyboard state.
 *
 * As an extension to XKB, this function can return more than one keysym.
 * If you do not want to handle this case, you can use
 * `xkb_state_key_get_one_sym()` for a simpler interface.
 *
 * @returns The number of keysyms in the syms_out array.  If no keysyms
 * are produced by the key in the given keyboard state, returns 0 and sets
 * syms_out to `NULL`.
 *
 * This function performs Capitalization @ref keysym-transformations.
 *
 * @since 1.9.0: This function now performs @ref keysym-transformations.
 */
XKB_EXPORT int
xkb_state_key_get_syms(struct xkb_state *state, xkb_keycode_t key,
                       const xkb_keysym_t **syms_out);

/**
 * Get the Unicode/UTF-8 string obtained from pressing a particular key
 * in a given keyboard state.
 * @memberof xkb_state
 *
 * @param[in]  state
 *   The keyboard state object.<br/>
 *   @transfer_legacy_immutable_call{state}
 * @param[in]  key    The keycode of the key.
 * @param[out] buffer A buffer to write the string into.
 * @param[in]  size   Capacity of the buffer.
 *
 * @warning If the buffer passed is too small, the string is truncated
 * (though still `NULL`-terminated).
 *
 * @returns The number of bytes required for the string, excluding the
 * `NULL` byte.  If there is nothing to write, returns 0.
 *
 * You may check if truncation has occurred by comparing the return value
 * with the size of @p buffer, similarly to the `snprintf(3)` function.
 * You may safely pass `NULL` and 0 to @p buffer and @p size to find the
 * required size (without the `NULL`-byte).
 *
 * This function performs *Capitalization* and *Control*
 * @ref keysym-transformations "".
 *
 * @since 0.4.1
 */
XKB_EXPORT int
xkb_state_key_get_utf8(struct xkb_state *state, xkb_keycode_t key,
                       char *buffer, size_t size);

/**
 * Get the Unicode/UTF-32 codepoint obtained from pressing a particular
 * key in a given keyboard state.
 * @memberof xkb_state
 *
 * @param[in]  state
 *   The keyboard state object.<br/>
 *   @transfer_legacy_immutable_call{state}
 * @param[in]  key
 *   The keycode of the key.
 *
 * @returns The UTF-32 representation for the key, if it consists of only
 * a single codepoint.  Otherwise, returns 0.
 *
 * This function performs *Capitalization* and *Control*
 * @ref keysym-transformations "".
 *
 * @since 0.4.1
 */
XKB_EXPORT uint32_t
xkb_state_key_get_utf32(struct xkb_state *state, xkb_keycode_t key);

/**
 * Get the single keysym obtained from pressing a particular key in a
 * given keyboard state.
 * @memberof xkb_state
 *
 * This function is similar to `xkb_state_key_get_syms()`, but intended
 * for users which cannot or do not want to handle the case where
 * multiple keysyms are returned (in which case this function is
 * preferred).
 *
 * @param[in]  state
 *   The keyboard state object.<br/>
 *   @transfer_legacy_immutable_call{state}
 * @param[in]  key
 *   The keycode of the key.
 *
 * @returns The keysym.  If the key does not have exactly one keysym,
 * returns `::XKB_KEY_NoSymbol`.
 *
 * This function performs Capitalization @ref keysym-transformations.
 *
 * @sa `xkb_state_key_get_syms()`
 */
XKB_EXPORT xkb_keysym_t
xkb_state_key_get_one_sym(struct xkb_state *state, xkb_keycode_t key);

/**
 * Get the effective layout index for a key in a given keyboard state.
 * @memberof xkb_state
 *
 * @param[in]  state
 *   The keyboard state object.<br/>
 *   @transfer_legacy_immutable_call{state}
 * @param[in]  key
 *   The keycode of the key.
 *
 * @returns The layout index for the key in the given keyboard state.  If
 * the given keycode is invalid, or if the key is not included in any
 * layout at all, returns `::XKB_LAYOUT_INVALID`.
 *
 * @invariant If the returned layout is valid, the following always holds:
 * ```c
 * xkb_state_key_get_layout(state, key) < xkb_keymap_num_layouts_for_key(keymap, key)
 * ```
 */
XKB_EXPORT xkb_layout_index_t
xkb_state_key_get_layout(struct xkb_state *state, xkb_keycode_t key);

/**
 * Get the effective shift level for a key in a given keyboard state and
 * layout.
 * @memberof xkb_state
 *
 * @param[in] state
 *   The keyboard state.<br/>
 *   @transfer_legacy_immutable_call{state}
 * @param[in] key
 *   The keycode of the key.
 * @param[in] layout
 *   The layout for which to get the shift level.
 *   This must be smaller than: `xkb_keymap_num_layouts_for_key(keymap, key)`.
 *   Usually it would be: `xkb_state_key_get_layout(state, key)`
 *
 * @returns The shift level index.  If the key or layout are invalid,
 * returns `::XKB_LEVEL_INVALID`.
 *
 * @invariant If the returned level is valid, the following always holds:
 * ```c
 * xkb_state_key_get_level(state, key, layout) < xkb_keymap_num_levels_for_key(keymap, key, layout)
 * ```
 */
XKB_EXPORT xkb_level_index_t
xkb_state_key_get_level(struct xkb_state *state, xkb_keycode_t key,
                        xkb_layout_index_t layout);

/**
 * @enum xkb_state_match
 * Match flags for `xkb_state::xkb_state_mod_indices_are_active()` and
 * `xkb_state::xkb_state_mod_names_are_active()`, specifying the conditions for a
 * successful match.  `::XKB_STATE_MATCH_NON_EXCLUSIVE` is bitmaskable with
 * the other modes.
 */
enum xkb_state_match {
    /** Returns `true` if any of the modifiers are active. */
    XKB_STATE_MATCH_ANY = (1 << 0),
    /** Returns `true` if all of the modifiers are active. */
    XKB_STATE_MATCH_ALL = (1 << 1),
    /**
     * @parblock
     * Makes matching non-exclusive, i.e. will not return `false` if a
     * modifier not specified in the arguments is active.
     * @endparblock
     */
    XKB_STATE_MATCH_NON_EXCLUSIVE = (1 << 16)
};

/**
 * Serialization of the *boolean* [global keyboard controls], to be used on the
 * server side of serialization.
 * @memberof xkb_state
 *
 * This entry point is intended for *server* applications;
 * see @ref server-client-state "" for details.
 *
 * @param[in] state
 *   The keyboard state.
 * @param[in] components
 *   A mask of the keyboard control state components to serialize.
 *   State components other than `::XKB_STATE_CONTROLS_EFFECTIVE` are ignored.
 *
 * @returns A `xkb_keyboard_control_flags` mask representing the enabled
 * keyboard controls for the given @p components.
 *
 * @since 1.14.0
 *
 * [global keyboard controls]: @ref xkb_keyboard_control_flags
 */
XKB_EXPORT enum xkb_keyboard_control_flags
xkb_state_serialize_controls(const struct xkb_state *state,
                             enum xkb_state_component components);

/**
 * The counterpart to `xkb_state::xkb_state_update_mask()` for modifiers, to be
 * used on the server side of serialization.
 * @memberof xkb_state
 *
 * This entry point is intended for *server* applications;
 * see @ref server-client-state "" for details.
 * *Client* applications should use the `xkb_state_mod_*_is_active` API.
 *
 * @warning The serialization is lossy and will not survive round trips.
 * It must only be used to feed *client* state objects created with either
 * `xkb_state_new_client()` or `xkb_state_new()`, and must not be used to
 * update the *server* state.
 *
 * @param[in] state
 *   The keyboard state.<br/>
 *   @transfer_legacy_immutable_call{state}
 * @param[in] components
 *   A mask of the modifier state components to serialize.
 *   State components other than `XKB_STATE_MODS_*` are ignored.
 *   If `::XKB_STATE_MODS_EFFECTIVE` is included, all other state components
 *   are ignored.
 *
 * @returns A `xkb_mod_mask_t` representing the given components of the
 * modifier state.
 */
XKB_EXPORT xkb_mod_mask_t
xkb_state_serialize_mods(struct xkb_state *state,
                         enum xkb_state_component components);

/**
 * The counterpart to `xkb_state::xkb_state_update_mask()` for layouts, to be
 * used on the server side of serialization.
 * @memberof xkb_state
 *
 * This entry point is intended for *server* applications;
 * see @ref server-client-state "" for details.
 * *Client* applications should use the `xkb_state_layout_*_is_active` API.
 *
 * @warning The serialization is lossy and will not survive round trips.
 * It must only be used to feed *client* state objects created with either
 * `xkb_state_new_client()` or `xkb_state_new()`, and must not be used to
 * update the *server* state.
 *
 * @param[in] state
 *   The keyboard state.<br/>
 *   @transfer_legacy_immutable_call{state}
 * @param[in] components
 *   A mask of the layout state components to serialize.
 *   State components other than `XKB_STATE_LAYOUT_*` are ignored.
 *   If `::XKB_STATE_LAYOUT_EFFECTIVE` is included, all other state components
 *   are ignored.
 *
 * @returns A layout index representing the given components of the
 * layout state.
 */
XKB_EXPORT xkb_layout_index_t
xkb_state_serialize_layout(struct xkb_state *state,
                           enum xkb_state_component components);

/**
 * Test whether a modifier is active in a given keyboard state by name.
 * @memberof xkb_state
 *
 * @warning For [virtual modifiers], this function may *overmatch* in case
 * there are virtual modifiers with overlapping mappings to [real modifiers].
 *
 * @param[in]  state
 *   The keyboard state object.<br/>
 *   @transfer_legacy_immutable_call{state}
 * @param[in]  name
 *   The modifier name, as a `NULL`-terminated string.
 * @param[in]  type
 *   The component of the state against which to match the given modifiers.
 *
 * @returns 1 if the modifier is active, 0 if it is not.  If the modifier
 * name does not exist in the keymap, returns -1.
 *
 * @since 0.1.0: Works only with *real* modifiers
 * @since 1.8.0: Works also with *virtual* modifiers
 *
 * [virtual modifiers]: @ref virtual-modifier-def
 * [real modifiers]: @ref real-modifier-def
 */
XKB_EXPORT int
xkb_state_mod_name_is_active(struct xkb_state *state, const char *name,
                             enum xkb_state_component type);

/**
 * Test whether a set of modifiers are active in a given keyboard state by
 * name.
 * @memberof xkb_state
 *
 * @warning For [virtual modifiers], this function may *overmatch* in case
 * there are virtual modifiers with overlapping mappings to [real modifiers].
 *
 * @param[in] state
 *   The keyboard state.<br/>
 *   @transfer_legacy_immutable_call{state}
 * @param[in] type
 *   The component of the state against which to match the given modifiers.
 * @param[in] match
 *   The manner by which to match the state against the given modifiers.
 * @param[in] ...
 *   The set of modifier names to test, terminated by a `NULL` argument
 *   (sentinel).
 *
 * @returns 1 if the modifiers are active, 0 if they are not.  If any of
 * the modifier names do not exist in the keymap, returns -1. If @p match
 * contains invalid flags, returns -2.
 *
 * @since 0.1.0: Works only with *real* modifiers
 * @since 1.8.0: Works also with *virtual* modifiers
 * @since 1.14.0: Reject invalid @p match flags
 *
 * [virtual modifiers]: @ref virtual-modifier-def
 * [real modifiers]: @ref real-modifier-def
 */
XKB_EXPORT int
xkb_state_mod_names_are_active(struct xkb_state *state,
                               enum xkb_state_component type,
                               enum xkb_state_match match,
                               ...);

/**
 * Test whether a modifier is active in a given keyboard state by index.
 * @memberof xkb_state
 *
 * @warning For [virtual modifiers], this function may *overmatch* in case
 * there are virtual modifiers with overlapping mappings to [real modifiers].
 *
 * @param[in] state
 *   The keyboard state.<br/>
 *   @transfer_legacy_immutable_call{state}
 * @param[in] idx
 *   The index of the modifier to test.
 * @param[in] type
 *   The component of the state against which to match the given modifiers.
 *
 * @returns 1 if the modifier is active, 0 if it is not.  If the modifier
 * index is invalid in the keymap, returns -1.
 *
 * @since 0.1.0: Works only with *real* modifiers
 * @since 1.8.0: Works also with *virtual* modifiers
 *
 * [virtual modifiers]: @ref virtual-modifier-def
 * [real modifiers]: @ref real-modifier-def
 */
XKB_EXPORT int
xkb_state_mod_index_is_active(struct xkb_state *state, xkb_mod_index_t idx,
                              enum xkb_state_component type);

/**
 * Test whether a set of modifiers are active in a given keyboard state by
 * index.
 * @memberof xkb_state
 *
 * @warning For [virtual modifiers], this function may *overmatch* in case
 * there are virtual modifiers with overlapping mappings to [real modifiers].
 *
 * @param[in] state
 *   The keyboard state.<br/>
 *   @transfer_legacy_immutable_call{state}
 * @param[in] type
 *   The component of the state against which to match the given modifiers.
 * @param[in] match
 *   The manner by which to match the state against the given modifiers.
 * @param[in] ...
 *   The set of modifier indices to test, terminated by a `::XKB_MOD_INVALID`
 *   argument (sentinel).
 *
 * @returns 1 if the modifiers are active, 0 if they are not.  If any of
 * the modifier indices are invalid in the keymap, returns -1. If @p match
 * contains invalid flags, returns -2.
 *
 * @since 0.1.0: Works only with *real* modifiers
 * @since 1.8.0: Works also with *virtual* modifiers
 * @since 1.14.0: Reject invalid @p match flags
 *
 * [virtual modifiers]: @ref virtual-modifier-def
 * [real modifiers]: @ref real-modifier-def
 */
XKB_EXPORT int
xkb_state_mod_indices_are_active(struct xkb_state *state,
                                 enum xkb_state_component type,
                                 enum xkb_state_match match,
                                 ...);

/**
 * @page consumed-modifiers Consumed Modifiers
 * @parblock
 *
 * Some functions, like `xkb_state::xkb_state_key_get_syms()`, look at the state
 * of the modifiers in the keymap and derive from it the correct shift level
 * to use for the key.  For example, in a US layout, pressing the key
 * labeled `<A>` while the Shift modifier is active, generates the keysym
 * `A`.  In this case, the Shift modifier is said to be *consumed*.
 * However, the Num Lock modifier does not affect this translation at all,
 * even if it is active, so it is not consumed by this translation.
 *
 * It may be desirable for some application to not reuse consumed modifiers
 * for further processing, e.g. for hotkeys or keyboard shortcuts.  To
 * understand why, consider some requirements from a standard shortcut
 * mechanism, and how they are implemented:
 *
 * 1. The shortcut’s modifiers must match exactly to the state.  For
 *    example, it is possible to bind separate actions to `<Alt><Tab>`
 *    and to `<Alt><Shift><Tab>`.  Further, if only `<Alt><Tab>` is
 *    bound to an action, pressing `<Alt><Shift><Tab>` should not
 *    trigger the shortcut.
 *    Effectively, this means that the modifiers are compared using the
 *    equality operator (`==`).
 *
 * 2. Only relevant modifiers are considered for the matching.  For example,
 *    Caps Lock and Num Lock should not generally affect the matching, e.g.
 *    when matching `<Alt><Tab>` against the state, it does not matter
 *    whether Num Lock is active or not.  These relevant, or *significant*,
 *    modifiers usually include Alt, Control, Shift, Super and similar.
 *    Effectively, this means that non-significant modifiers are masked out,
 *    before doing the comparison as described above.
 *
 * 3. The matching must be independent of the layout/keymap.  For example,
 *    the `<Plus>` (+) symbol is found on the first level on some layouts,
 *    but requires holding Shift on others.  If you simply bind the action
 *    to the `<Plus>` keysym, it would work for the unshifted kind, but
 *    not for the others, because the match against Shift would fail.  If
 *    you bind the action to `<Shift><Plus>`, only the shifted kind would
 *    work.  So what is needed is to recognize that Shift is used up in the
 *    translation of the keysym itself, and therefore should not be included
 *    in the matching.
 *    Effectively, this means that consumed modifiers (Shift in this example)
 *    are masked out as well, before doing the comparison.
 *
 * In summary, this is approximately how the matching would be performed:
 *
 * ```c
 *   (keysym == shortcut_keysym) &&
 *   ((state_mods & ~consumed_mods & significant_mods) == shortcut_mods)
 * ```
 *
 * @c state_mods are the modifiers reported by
 * `xkb_state::xkb_state_mod_index_is_active()` and similar functions.
 * @c consumed_mods are the modifiers reported by
 * `xkb_state::xkb_state_mod_index_is_consumed()` and similar functions.
 * @c significant_mods are decided upon by the application/toolkit/user;
 * it is up to them to decide whether these are configurable or hard-coded.
 *
 * @endparblock
 */

/**
 * @enum xkb_consumed_mode
 * Consumed modifiers mode.
 *
 * There are several possible methods for deciding which modifiers are
 * consumed and which are not, each applicable for different systems or
 * situations. The mode selects the method to use.
 *
 * Keep in mind that in all methods, the keymap may decide to *preserve*
 * a modifier, meaning it is not reported as consumed even if it would
 * have otherwise.
 */
enum xkb_consumed_mode {
    /**
     * This is the mode defined in the XKB specification and used by libX11.
     *
     * A modifier is consumed if and only if it *may affect* key translation.
     *
     * For example, if `Control+Alt+<Backspace>` produces some assigned keysym,
     * then when pressing just `<Backspace>`, `Control` and `Alt` are consumed,
     * even though they are not active, since if they *were* active they would
     * have affected key translation.
     */
    XKB_CONSUMED_MODE_XKB,
    /**
     * This is the mode used by the GTK+ toolkit.
     *
     * The mode consists of the following two independent heuristics:
     *
     * - The currently active set of modifiers, excluding modifiers which do
     *   not affect the key (as described for @ref XKB_CONSUMED_MODE_XKB), are
     *   considered consumed, if the keysyms produced when all of them are
     *   active are different from the keysyms produced when no modifiers are
     *   active.
     *
     * - A single modifier is considered consumed if the keysyms produced for
     *   the key when it is the only active modifier are different from the
     *   keysyms produced when no modifiers are active.
     */
    XKB_CONSUMED_MODE_GTK
};

/**
 * Get the mask of modifiers consumed by translating a given key.
 * @memberof xkb_state
 *
 * @param[in] state
 *   The keyboard state.<br/>
 *   @transfer_legacy_immutable_call{state}
 * @param[in] key
 *   The keycode of the key.
 * @param[in] mode
 *   The consumed modifiers mode to use; see the [enum description].
 *
 * @returns a mask of the consumed [real modifiers] modifiers.
 *
 * @since 0.7.0
 *
 * [enum description]: @ref xkb_consumed_mode
 * [real modifiers]: @ref real-modifier-def
 */
XKB_EXPORT xkb_mod_mask_t
xkb_state_key_get_consumed_mods2(struct xkb_state *state, xkb_keycode_t key,
                                 enum xkb_consumed_mode mode);

/**
 * Same as `xkb_state_key_get_consumed_mods2()` with mode `::XKB_CONSUMED_MODE_XKB`.
 * @memberof xkb_state
 *
 * @since 0.4.1
 */
XKB_EXPORT xkb_mod_mask_t
xkb_state_key_get_consumed_mods(struct xkb_state *state, xkb_keycode_t key);

/**
 * Test whether a modifier is consumed by keyboard state translation for a key.
 * @memberof xkb_state
 *
 * @warning For [virtual modifiers], this function may *overmatch* in case
 * there are virtual modifiers with overlapping mappings to [real modifiers].
 *
 * @param[in] state
 *   The keyboard state.<br/>
 *   @transfer_legacy_immutable_call{state}
 * @param[in] key   The keycode of the key.
 * @param[in] idx   The index of the modifier to check.
 * @param[in] mode  The consumed modifiers mode to use; see enum description.
 *
 * @returns 1 if the modifier is consumed, 0 if it is not.  If the modifier
 * index is not valid in the keymap, returns -1.
 *
 * @sa `xkb_state_mod_mask_remove_consumed()`
 * @sa `xkb_state_key_get_consumed_mods()`
 *
 * @since 0.7.0: Works only with *real* modifiers
 * @since 1.8.0: Works also with *virtual* modifiers
 *
 * [virtual modifiers]: @ref virtual-modifier-def
 * [real modifiers]: @ref real-modifier-def
 */
XKB_EXPORT int
xkb_state_mod_index_is_consumed2(struct xkb_state *state,
                                 xkb_keycode_t key,
                                 xkb_mod_index_t idx,
                                 enum xkb_consumed_mode mode);

/**
 * Same as `xkb_state_mod_index_is_consumed2()` with mode `::XKB_CONSUMED_MODE_XKB`.
 * @memberof xkb_state
 *
 * @warning For [virtual modifiers], this function may *overmatch* in case
 * there are virtual modifiers with overlapping mappings to [real modifiers].
 *
 * @since 0.4.1: Works only with *real* modifiers
 * @since 1.8.0: Works also with *virtual* modifiers
 *
 * [virtual modifiers]: @ref virtual-modifier-def
 * [real modifiers]: @ref real-modifier-def
 */
XKB_EXPORT int
xkb_state_mod_index_is_consumed(struct xkb_state *state, xkb_keycode_t key,
                                xkb_mod_index_t idx);

/**
 * Remove consumed modifiers from a modifier mask for a key.
 * @memberof xkb_state
 *
 * @deprecated Use `xkb_state_key_get_consumed_mods2()` instead.
 *
 * Takes the given modifier mask, and removes all modifiers which are
 * consumed for that particular key (as in `xkb_state_mod_index_is_consumed()`).
 *
 * @returns a mask of [real modifiers] modifiers.
 *
 * @sa `xkb_state_mod_index_is_consumed()`
 *
 * @since 0.5.0: Works only with *real* modifiers
 * @since 1.8.0: Works also with *virtual* modifiers
 *
 * [real modifiers]: @ref real-modifier-def
 */
XKB_EXPORT xkb_mod_mask_t
xkb_state_mod_mask_remove_consumed(struct xkb_state *state, xkb_keycode_t key,
                                   xkb_mod_mask_t mask);

/**
 * Test whether a layout is active in a given keyboard state by name.
 * @memberof xkb_state
 *
 * @param[in] state
 *   The keyboard state.<br/>
 *   @transfer_legacy_immutable_call{state}
 * @param[in] name
 *   The layout name to test (`NULL`-terminated string).
 * @param[in] type
 *   The component of the state against which to match the given layout.
 *
 * @returns 1 if the layout is active, 0 if it is not.  If no layout with
 * this name exists in the keymap, return -1.
 *
 * If multiple layouts in the keymap have this name, the one with the lowest
 * index is tested.
 *
 * @sa `xkb_layout_index_t`
 */
XKB_EXPORT int
xkb_state_layout_name_is_active(struct xkb_state *state, const char *name,
                                enum xkb_state_component type);

/**
 * Test whether a layout is active in a given keyboard state by index.
 * @memberof xkb_state
 *
 * @param[in] state
 *   The keyboard state.<br/>
 *   @transfer_legacy_immutable_call{state}
 * @param[in] idx
 *   The layout index to test.
 * @param[in] type
 *   The component of the state against which to match the given layout.
 *
 * @returns 1 if the layout is active, 0 if it is not.  If the layout index
 * is not valid in the keymap, returns -1.
 *
 * @sa `xkb_layout_index_t`
 */
XKB_EXPORT int
xkb_state_layout_index_is_active(struct xkb_state *state,
                                 xkb_layout_index_t idx,
                                 enum xkb_state_component type);

/**
 * Test whether a LED is active in a given keyboard state by name.
 * @memberof xkb_state
 *
 * @param[in] state
 *   The keyboard state.<br/>
 *   @transfer_legacy_immutable_call{state}
 * @param[in] name
 *   The LED name to test (`NULL`-terminated string).
 *
 * @returns 1 if the LED is active, 0 if it not.  If no LED with this name
 * exists in the keymap, returns -1.
 *
 * @sa `xkb_led_index_t`
 */
XKB_EXPORT int
xkb_state_led_name_is_active(struct xkb_state *state, const char *name);

/**
 * Test whether a LED is active in a given keyboard state by index.
 * @memberof xkb_state
 *
 * @param[in] state
 *   The keyboard state.<br/>
 *   @transfer_legacy_immutable_call{state}
 * @param[in] idx
 *   The LED index to test.
 *
 * @returns 1 if the LED is active, 0 if it not.  If the LED index is not
 * valid in the keymap, returns -1.
 *
 * @sa `xkb_led_index_t`
 */
XKB_EXPORT int
xkb_state_led_index_is_active(struct xkb_state *state, xkb_led_index_t idx);

/** @} */

/* Leave this include last, so it can pick up our types, etc. */
#include <xkbcommon/xkbcommon-compat.h>

#ifdef __cplusplus
} /* extern "C" */
#endif

#endif /* _XKBCOMMON_H_ */
