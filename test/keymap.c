/*
 * Copyright © 2016 Intel Corporation
 * SPDX-License-Identifier: MIT
 *
 * Author: Mike Blumenkrantz <zmike@osg.samsung.com>
 */

#include "config.h"
#include "test-config.h"

#include <assert.h>
#include <limits.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "xkbcommon/xkbcommon.h"
#include "xkbcommon/xkbcommon-status.h"
#include "xkbcommon/xkbcommon-keysyms.h"
#include "evdev-scancodes.h"
#include "test.h"
#include "context.h"
#include "keymap.h"
#include "keymap-formats.h"
#include "utils.h"

#define KEY_LVL3 84
#define KEY_LVL5 195

#define GOLDEN_TESTS_OUTPUTS "keymaps/"

static void
test_supported_formats(void)
{
    assert(xkb_keymap_parse_format(NULL) == 0);
    assert(xkb_keymap_parse_format("") == 0);
    assert(xkb_keymap_parse_format("x") == 0);
    assert(xkb_keymap_parse_format("v") == 0);
    assert(xkb_keymap_parse_format("vx") == 0);
    assert(xkb_keymap_parse_format("0b1") == 0); /* only base 10 */
    assert(xkb_keymap_parse_format("0o1") == 0); /* only base 10 */
    assert(xkb_keymap_parse_format("0x1") == 0); /* only base 10 */
    assert(xkb_keymap_parse_format("+1") == 0);
    assert(xkb_keymap_parse_format(" 1") == 0);
    assert(xkb_keymap_parse_format("1 ") == XKB_KEYMAP_FORMAT_TEXT_V1);
    assert(xkb_keymap_parse_format("01") == XKB_KEYMAP_FORMAT_TEXT_V1);

    const struct {
        int value;
        enum xkb_keymap_format expected;
        const char* const* labels;
    } entries[] = {
        { .value = -1                            , .labels = NULL, .expected = 0 },
        { .value = 0                             , .labels = NULL, .expected = 0 },
        { .value = 100000000                     , .labels = NULL, .expected = 0 },
        { .value = XKB_KEYMAP_USE_ORIGINAL_FORMAT, .labels = NULL, .expected = 0 },
        {
          .value = XKB_KEYMAP_FORMAT_TEXT_V1,
          .labels = (const char* const[]) { "xkb_v1", "v1", NULL },
          .expected = XKB_KEYMAP_FORMAT_TEXT_V1
        },
        {
          .value = XKB_KEYMAP_FORMAT_TEXT_V2,
          .labels = (const char* const[]) { "xkb_v2", "v2", NULL },
          .expected = XKB_KEYMAP_FORMAT_TEXT_V2
        },
    };
    char buf[15] = { 0 };
    for (size_t k = 0; k < ARRAY_SIZE(entries); k++) {
        assert(xkb_keymap_is_supported_format(entries[k].value) ==
               !!entries[k].expected);
        /* Canonical label */
        if (entries[k].labels) {
            assert_streq_not_null("Canonical format label", entries[k].labels[0],
                                  xkb_keymap_get_format_label(entries[k].value));
        }
        /* Parse labels */
        for (size_t l = 0; entries[k].labels && entries[k].labels[l]; l++) {
            assert_printf(xkb_keymap_parse_format(entries[k].labels[l]) ==
                          entries[k].expected,
                          "%s: expected %d, got: %d\n",
                          entries[k].labels[l], entries[k].value,
                          xkb_keymap_parse_format(entries[k].labels[l]));
        }
        /* Parse serialized numeric value */
        const int ret = snprintf(buf, sizeof(buf), "%d", entries[k].value);
        assert(ret > 0 && ret < (int) sizeof(buf));
        assert(xkb_keymap_parse_format(buf) == entries[k].expected);
    }

    const enum xkb_keymap_format *formats;
    const size_t count = xkb_keymap_supported_formats(&formats);
    assert(count == 2);
    enum xkb_keymap_format previous = 0; /* Lower bound */
    for (size_t k = 0; k < count; k++) {
        /* Ascending order */
        assert(previous < formats[k]);
        /* Valid numeric format */
        assert(xkb_keymap_is_supported_format(formats[k]));
        /* Valid label */
        const int ret = snprintf(buf, sizeof(buf), "%d", formats[k]);
        assert(ret > 0 && ret < (int) sizeof(buf));
        assert(xkb_keymap_parse_format(buf) == formats[k]);

        previous = formats[k];
    }
}

static void
test_max_refcnt(void)
{
    struct xkb_context *ctx = test_get_context(CONTEXT_NO_FLAG);
    assert(ctx);

    static const char degenerated_keymap[] = "xkb_keymap {};";
    struct xkb_keymap * const keymap = xkb_keymap_new_from_buffer(
        ctx, degenerated_keymap, sizeof(degenerated_keymap),
        XKB_KEYMAP_FORMAT_TEXT_V1, XKB_KEYMAP_COMPILE_NO_FLAGS
    );
    assert(keymap);
    assert(keymap->refcnt == 1);
    static_assert(XKB_ERROR_SATURATED_REFERENCE_COUNTER == 6, "");
    struct test_log_id_data saturated_errors  = { .id = "XKB-006" };
    struct test_log_msg_func_config log_msg_config_tests[] = {
        { .f = test_log_id_func, .data = &saturated_errors },
    };
    struct test_log_msg_config log_msg_config = {
        .tests = log_msg_config_tests,
        .num_tests = ARRAY_SIZE(log_msg_config_tests),
    };

    xkb_context_set_log_level(ctx, XKB_LOG_LEVEL_ERROR);
    xkb_context_set_user_data(ctx, &log_msg_config);
    xkb_context_set_log_fn(ctx, test_log_msg);

    keymap->refcnt = UINT_MAX - 1;
    assert(xkb_keymap_ref(keymap));    /* now at max → exactly one log entry */
    assert(keymap->refcnt == UINT_MAX);
    assert(saturated_errors.count == 1);

    assert(xkb_keymap_ref(keymap));   /* no-op, no new warning */
    assert(keymap->refcnt == UINT_MAX);
    assert(saturated_errors.count == 1);

    xkb_keymap_unref(keymap);          /* no-op: object not freed */
    assert(keymap->refcnt == UINT_MAX);
    assert(saturated_errors.count == 1);

    keymap->refcnt = 1;                /* restore so the test doesn’t leak */
    xkb_keymap_unref(keymap);          /* now really freed (ASan/LSan checks) */
    assert(saturated_errors.count == 1);

    xkb_context_unref(ctx);
}

static void
test_xkb_key(void)
{
    struct xkb_context *context = test_get_context(CONTEXT_NO_FLAG);
    assert(context);

    static_assert(XKB_KEYCODE_MAX_CONTIGUOUS == 0xfff, "Out-of-sync");
    static const struct {
        const char *keymap;
        struct {
            xkb_keycode_t target;
            xkb_keycode_t exact;
            xkb_keycode_t ascending;
            xkb_keycode_t descending;
        } keycodes[10];
    } tests[] = {
        {
            .keymap = "xkb_keymap {};",
            /* FIXME: seems silly to allocate 256 keycodes for an empty keymap! */
            .keycodes = {
                {
                    .target = 0 /* min */,
                    .exact = XKB_KEYCODE_INVALID,
                    .ascending = XKB_KEYCODE_INVALID,
                    .descending = XKB_KEYCODE_INVALID,
                },
                {
                    .target = 3,
                    .exact = XKB_KEYCODE_INVALID,
                    .ascending = XKB_KEYCODE_INVALID,
                    .descending = XKB_KEYCODE_INVALID,
                },
                {
                    .target = 254,
                    .exact = 254,
                    .ascending = XKB_KEYCODE_INVALID,
                    .descending = XKB_KEYCODE_INVALID,
                },
                {
                    .target = 256,
                    .exact = XKB_KEYCODE_INVALID,
                    .ascending = XKB_KEYCODE_INVALID,
                    .descending = XKB_KEYCODE_INVALID,
                },
                {
                    .target = XKB_KEYCODE_MAX_CONTIGUOUS,
                    .exact = XKB_KEYCODE_INVALID,
                    .ascending = XKB_KEYCODE_INVALID,
                    .descending = XKB_KEYCODE_INVALID,
                },
                {
                    .target = XKB_KEYCODE_MAX_CONTIGUOUS + 1,
                    .exact = XKB_KEYCODE_INVALID,
                    .ascending = XKB_KEYCODE_INVALID,
                    .descending = XKB_KEYCODE_INVALID,
                },
                {
                    .target = 0x2000,
                    .exact = XKB_KEYCODE_INVALID,
                    .ascending = XKB_KEYCODE_INVALID,
                    .descending = XKB_KEYCODE_INVALID,
                },
                {
                    .target = 0x4000,
                    .exact = XKB_KEYCODE_INVALID,
                    .ascending = XKB_KEYCODE_INVALID,
                    .descending = XKB_KEYCODE_INVALID,
                },
                {
                    .target = XKB_KEYCODE_MAX,
                    .exact = XKB_KEYCODE_INVALID,
                    .ascending = XKB_KEYCODE_INVALID,
                    .descending = XKB_KEYCODE_INVALID,
                },
                {
                    .target = XKB_KEYCODE_INVALID,
                    .exact = XKB_KEYCODE_INVALID,
                    .ascending = XKB_KEYCODE_INVALID,
                    .descending = XKB_KEYCODE_INVALID,
                },
            },
        },
        {
            .keymap =
                "xkb_keymap {\n"
                "  xkb_keycodes {\n"
                "    <4> = 4;\n"
                "    <2> = 2;\n"
                "    <9> = 9;\n"
                "  };\n"
                "};",
            .keycodes = {
                {
                    .target = 0 /* min */,
                    .exact = XKB_KEYCODE_INVALID,
                    .ascending = 2,
                    .descending = 2,
                },
                {
                    .target = 2,
                    .exact = 2,
                    .ascending = 2,
                    .descending = 2,
                },
                {
                    .target = 3,
                    .exact = 3,
                    .ascending = 4,
                    .descending = 2,
                },
                {
                    .target = XKB_KEYCODE_MAX_CONTIGUOUS - 1,
                    .exact = XKB_KEYCODE_INVALID,
                    .ascending = 9,
                    .descending = 9,
                },
                {
                    .target = XKB_KEYCODE_MAX_CONTIGUOUS,
                    .exact = XKB_KEYCODE_INVALID,
                    .ascending = 9,
                    .descending = 9,
                },
                {
                    .target = XKB_KEYCODE_MAX_CONTIGUOUS + 1,
                    .exact = XKB_KEYCODE_INVALID,
                    .ascending = 9,
                    .descending = 9,
                },
                {
                    .target = 0x2000,
                    .exact = XKB_KEYCODE_INVALID,
                    .ascending = 9,
                    .descending = 9,
                },
                {
                    .target = 0x4000,
                    .exact = XKB_KEYCODE_INVALID,
                    .ascending = 9,
                    .descending = 9,
                },
                {
                    .target = XKB_KEYCODE_MAX,
                    .exact = XKB_KEYCODE_INVALID,
                    .ascending = 9,
                    .descending = 9,
                },
                {
                    .target = XKB_KEYCODE_INVALID,
                    .exact = XKB_KEYCODE_INVALID,
                    .ascending = XKB_KEYCODE_INVALID,
                    .descending = XKB_KEYCODE_INVALID,
                },
            },
        },
        {
            .keymap =
                "xkb_keymap {\n"
                "  xkb_keycodes {\n"
                "    <0x4000> = 0x4000;\n"
                "    <0x2000> = 0x2000;\n"
                "    <0x9000> = 0x9000;\n"
                "  };\n"
                "};",
            .keycodes = {
                {
                    .target = 0 /* min */,
                    .exact = XKB_KEYCODE_INVALID,
                    .ascending = 0x2000,
                    .descending = 0x2000,
                },
                {
                    .target = XKB_KEYCODE_MAX_CONTIGUOUS - 1,
                    .exact = XKB_KEYCODE_INVALID,
                    .ascending = 0x2000,
                    .descending = 0x2000,
                },
                {
                    .target = XKB_KEYCODE_MAX_CONTIGUOUS,
                    .exact = XKB_KEYCODE_INVALID,
                    .ascending = 0x2000,
                    .descending = 0x2000,
                },
                {
                    .target = XKB_KEYCODE_MAX_CONTIGUOUS + 1,
                    .exact = XKB_KEYCODE_INVALID,
                    .ascending = 0x2000,
                    .descending = 0x2000,
                },
                {
                    .target = 0x2000,
                    .exact = 0x2000,
                    .ascending = 0x2000,
                    .descending = 0x2000,
                },
                {
                    .target = 0x3000,
                    .exact = XKB_KEYCODE_INVALID,
                    .ascending = 0x4000,
                    .descending = 0x2000,
                },
                {
                    .target = 0x4000,
                    .exact = 0x4000,
                    .ascending = 0x4000,
                    .descending = 0x4000,
                },
                {
                    .target = 0x10000,
                    .exact = XKB_KEYCODE_INVALID,
                    .ascending = 0x9000,
                    .descending = 0x9000,
                },
                {
                    .target = XKB_KEYCODE_MAX,
                    .exact = XKB_KEYCODE_INVALID,
                    .ascending = 0x9000,
                    .descending = 0x9000,
                },
                {
                    .target = XKB_KEYCODE_INVALID,
                    .exact = XKB_KEYCODE_INVALID,
                    .ascending = XKB_KEYCODE_INVALID,
                    .descending = XKB_KEYCODE_INVALID,
                },
            },
        },
    };

    for (size_t t = 0; t < ARRAY_SIZE(tests); t++) {
        struct xkb_keymap *keymap = test_compile_string(
            context, XKB_KEYMAP_FORMAT_TEXT_V1, tests[t].keymap
        );
        assert(keymap);

        for (size_t k = 0; k < ARRAY_SIZE(tests[t].keycodes); k++) {
            const xkb_keycode_t target = tests[t].keycodes[k].target;
            fprintf(stderr,
                    "------\n*** %s: #%zu, key count: %"PRIu32", "
                    "target: #%zu (0x%"PRIx32") ***\n",
                    __func__, t, keymap->num_keys, k, target);
            const struct xkb_key *key;
            xkb_keycode_t expected;
            xkb_keycode_t got;
            key = XkbKey(keymap, target);
            got = key ? key->keycode : XKB_KEYCODE_INVALID;
            expected = tests[t].keycodes[k].exact;
            assert_eq("exact", expected, got, "0x%"PRIx32);
            key = xkb_keymap_get_next_defined_key(keymap, true, target);
            got = key ? key->keycode : XKB_KEYCODE_INVALID;
            expected = tests[t].keycodes[k].ascending;
            assert_eq("ascending", expected, got, "0x%"PRIx32);
            key = xkb_keymap_get_next_defined_key(keymap, false, target);
            got = key ? key->keycode : XKB_KEYCODE_INVALID;
            expected = tests[t].keycodes[k].descending;
            assert_eq("descending", expected, got, "0x%"PRIx32);
        }

        xkb_keymap_unref(keymap);
    }

    xkb_context_unref(context);
}

static void
test_garbage_key(void)
{
    struct xkb_context *context = test_get_context(CONTEXT_NO_FLAG);
    struct xkb_keymap *keymap;
    xkb_keycode_t kc;
    int nsyms;
    const xkb_keysym_t *syms;
    const xkb_layout_index_t first_layout = 0;
    xkb_level_index_t nlevels;

    assert(context);

    keymap = test_compile_rules(context, XKB_KEYMAP_FORMAT_TEXT_V1, NULL,
                                NULL, "garbage", NULL, NULL);
    assert(keymap);

    /* TLDE uses the 'us' sym on the first level and is thus [grave, exclam] */
    kc = xkb_keymap_key_by_name(keymap, "TLDE");
    assert(kc != XKB_KEYCODE_INVALID);
    nlevels = xkb_keymap_num_levels_for_key(keymap, kc, first_layout);
    assert(nlevels == 2);
    nsyms = xkb_keymap_key_get_syms_by_level(keymap, kc, first_layout, 0, &syms);
    assert(nsyms == 1);
    assert(*syms == XKB_KEY_grave); /* fallback from 'us' */
    nsyms = xkb_keymap_key_get_syms_by_level(keymap, kc, first_layout, 1, &syms);
    assert(nsyms == 1);
    assert(*syms == XKB_KEY_exclam);

    /* AE13 has no 'us' fallback and ends up as [NoSymbol, asciitilde] */
    kc = xkb_keymap_key_by_name(keymap, "AE13");
    assert(kc != XKB_KEYCODE_INVALID);
    nlevels = xkb_keymap_num_levels_for_key(keymap, kc, first_layout);
    assert(nlevels == 2);
    nsyms = xkb_keymap_key_get_syms_by_level(keymap, kc, first_layout, 0, &syms);
    assert(nsyms == 0);
    nsyms = xkb_keymap_key_get_syms_by_level(keymap, kc, first_layout, 1, &syms);
    assert(nsyms == 1);
    assert(*syms == XKB_KEY_asciitilde);

    xkb_keymap_unref(keymap);
    xkb_context_unref(context);
}

static void
test_keymap(void)
{
    struct xkb_context *context = test_get_context(CONTEXT_NO_FLAG);
    struct xkb_keymap *keymap;
    xkb_keycode_t kc;
    const char *keyname;
    xkb_mod_mask_t masks_out[4] = { 0, 0, 0, 0 };
    size_t mask_count;
    xkb_mod_mask_t shift_mask;
    xkb_mod_mask_t lock_mask;
    xkb_mod_mask_t mod2_mask;

    assert(context);

    /* Reject unsupported flags */
    static const struct xkb_rule_names names = {NULL, NULL, NULL, NULL, NULL};
    assert(!xkb_keymap_new_from_names(context, &names, -1));
    assert(!xkb_keymap_new_from_names(context, &names, 0xffff));
    assert(!xkb_keymap_new_from_names2(context, &names,
                                       XKB_KEYMAP_FORMAT_TEXT_V1, -1));
    assert(!xkb_keymap_new_from_names2(context, &names,
                                       XKB_KEYMAP_FORMAT_TEXT_V1, 0xffff));

    keymap = test_compile_rules(context, XKB_KEYMAP_FORMAT_TEXT_V1, "evdev",
                                "pc104", "us,ru", NULL, "grp:menu_toggle");
    assert(keymap);

    kc = xkb_keymap_key_by_name(keymap, "AE09");
    assert(kc != XKB_KEYCODE_INVALID);
    keyname = xkb_keymap_key_get_name(keymap, kc);
    assert(streq(keyname, "AE09"));

    kc = xkb_keymap_key_by_name(keymap, "COMP");
    assert(kc != XKB_KEYCODE_INVALID);
    keyname = xkb_keymap_key_get_name(keymap, kc);
    assert(streq(keyname, "COMP"));

    kc = xkb_keymap_key_by_name(keymap, "MENU");
    assert(kc != XKB_KEYCODE_INVALID);
    keyname = xkb_keymap_key_get_name(keymap, kc);
    assert(streq(keyname, "COMP"));

    kc = xkb_keymap_key_by_name(keymap, "AC01");
    assert(kc != XKB_KEYCODE_INVALID);

    // AC01 level 0 ('a') requires no modifiers on us-pc104
    mask_count = xkb_keymap_key_get_mods_for_level(keymap, kc, 0, 0, masks_out, 4);
    assert(mask_count == 1);
    assert(masks_out[0] == 0);

    shift_mask = UINT32_C(1) << xkb_keymap_mod_get_index(keymap, XKB_MOD_NAME_SHIFT);
    lock_mask = UINT32_C(1) << xkb_keymap_mod_get_index(keymap, XKB_MOD_NAME_CAPS);
    mod2_mask = UINT32_C(1) << xkb_keymap_mod_get_index(keymap, XKB_MOD_NAME_MOD2);

    // AC01 level 1 ('A') requires either Shift or Lock modifiers on us-pc104
    mask_count = xkb_keymap_key_get_mods_for_level(keymap, kc, 0, 1, masks_out, 4);
    assert(mask_count == 2);
    assert(masks_out[0] == shift_mask);
    assert(masks_out[1] == lock_mask);

    kc = xkb_keymap_key_by_name(keymap, "KP1");

    // KP1 level 0 ('End') requires no modifiers or Shift+Mod2 on us-pc104
    mask_count = xkb_keymap_key_get_mods_for_level(keymap, kc, 0, 0, masks_out, 4);
    assert(mask_count == 2);
    assert(masks_out[0] == 0);
    assert(masks_out[1] == (shift_mask | mod2_mask));

    // KP1 level 1 ('1') requires either Shift or Mod2 modifiers on us-pc104
    mask_count = xkb_keymap_key_get_mods_for_level(keymap, kc, 0, 1, masks_out, 4);
    assert(mask_count == 2);
    assert(masks_out[0] == shift_mask);
    assert(masks_out[1] == mod2_mask);

    // Return key is not affected by modifiers on us-pc104
    kc = xkb_keymap_key_by_name(keymap, "RTRN");
    mask_count = xkb_keymap_key_get_mods_for_level(keymap, kc, 0, 0, masks_out, 4);
    assert(mask_count == 1);
    assert(masks_out[0] == 0);

    xkb_keymap_unref(keymap);
    xkb_context_unref(context);
}

static void
test_no_extra_groups(void)
{
    struct xkb_keymap *keymap;
    xkb_keycode_t kc;
    const xkb_keysym_t *syms;
    struct xkb_context *context = test_get_context(CONTEXT_NO_FLAG);
    assert(context);

    /* RMLVO: Legacy rules may add more layouts than the input RMLVO */
    keymap = test_compile_rules(context, XKB_KEYMAP_FORMAT_TEXT_V1,
                                "multiple-groups", "old", "de", NULL, NULL);
    assert(keymap);
    kc = xkb_keymap_key_by_name(keymap, "AD01");
    assert(kc != XKB_KEYCODE_INVALID);
    /* 2 layouts, while only 1 was provided */
    assert(xkb_keymap_num_layouts_for_key(keymap, kc) == 2);
    assert(xkb_keymap_num_layouts(keymap) == 2);
    xkb_keymap_unref(keymap);

    /* RMLVO: “one group per key” in symbols sections */
    const char *layouts[] = {"us", "us,us", "us,us,us", "us,us,us,us"};
    for (xkb_layout_index_t k = 0; k < ARRAY_SIZE(layouts); k++) {
        /* `multiple-groups` option defines 4 groups for a key */
        keymap = test_compile_rules(context, XKB_KEYMAP_FORMAT_TEXT_V1,
                                    "multiple-groups", NULL, layouts[k], NULL,
                                    "multiple-groups");
        assert(keymap);
        kc = xkb_keymap_key_by_name(keymap, "RALT");
        assert(kc != XKB_KEYCODE_INVALID);
        /* Groups after the first one should be dropped */
        assert(xkb_keymap_num_layouts_for_key(keymap, kc) == 1);
        /* Here we expect RMLVO layouts count = keymap layouts count */
        assert(xkb_keymap_num_layouts(keymap) == k + 1);
        for (xkb_layout_index_t l = 0; l <= k; l++) {
            assert(xkb_keymap_key_get_syms_by_level(keymap, kc, l, 0, &syms) == 1);
            assert(syms[0] == XKB_KEY_a);
            syms = NULL;
        }
        xkb_keymap_unref(keymap);
    }

    /* RMLVO: Ensure the rule “one group per key” in symbols sections works
     * for the 2nd layout */
    keymap = test_compile_rules(context, XKB_KEYMAP_FORMAT_TEXT_V1, NULL,
                                NULL, "multiple-groups,multiple-groups", "1,2", NULL);
    assert(keymap);
    kc = xkb_keymap_key_by_name(keymap, "RALT");
    assert(kc != XKB_KEYCODE_INVALID);
    assert(xkb_keymap_num_layouts_for_key(keymap, kc) == 2);
    assert(xkb_keymap_num_layouts(keymap) == 2);
    for (xkb_layout_index_t l = 0; l < 2; l++) {
        assert(xkb_keymap_key_get_syms_by_level(keymap, kc, l, 0, &syms) == 1);
        assert(syms[0] == XKB_KEY_a);
        syms = NULL;
    }
    xkb_keymap_unref(keymap);

    /* Same configuration as previous, but without using RMLVO resolution:
     * We do accept more than one group per key in symbols sections, but only
     * when not using a modifier: the second layout (`:2`) will have its extra
     * groups dropped. */
    const char keymap_str[] =
        "xkb_keymap {"
        "  xkb_keycodes { include \"evdev+aliases(qwerty)\" };"
        "  xkb_types { include \"complete\" };"
        "  xkb_compat { include \"complete\" };"
        "  xkb_symbols { include \"pc+multiple-groups(1)+multiple-groups(2):2"
                                  "+inet(evdev)\" };"
        "};";
    keymap = test_compile_string(context, XKB_KEYMAP_FORMAT_TEXT_V1, keymap_str);
    kc = xkb_keymap_key_by_name(keymap, "RALT");
    assert(kc != XKB_KEYCODE_INVALID);
    assert(xkb_keymap_num_layouts_for_key(keymap, kc) == 4);
    assert(xkb_keymap_num_layouts(keymap) == 4);
    xkb_keysym_t ref_syms[] = { XKB_KEY_a, XKB_KEY_a, XKB_KEY_c, XKB_KEY_d };
    for (xkb_layout_index_t l = 0; l < 4; l++) {
        assert(xkb_keymap_key_get_syms_by_level(keymap, kc, l, 0, &syms) == 1);
        assert(syms[0] == ref_syms[l]);
        syms = NULL;
    }
    xkb_keymap_unref(keymap);

    xkb_context_unref(context);
}

#define Mod1Mask (UINT32_C(1) << 3)
#define Mod2Mask (UINT32_C(1) << 4)
#define Mod3Mask (UINT32_C(1) << 5)

static void
test_numeric_keysyms(void)
{
    struct xkb_context *context = test_get_context(CONTEXT_NO_FLAG);
    struct xkb_keymap *keymap;
    const struct xkb_key *key;
    xkb_keycode_t kc;
    int keysyms_count;
    const xkb_layout_index_t first_layout = 0;
    const xkb_keysym_t *keysyms;

    assert(context);

    keymap = test_compile_rules(context, XKB_KEYMAP_FORMAT_TEXT_V1, "evdev",
                                "pc104", "numeric_keysyms", NULL, NULL);
    assert(keymap);

    kc = xkb_keymap_key_by_name(keymap, "AD01");
    keysyms_count = xkb_keymap_key_get_syms_by_level(keymap, kc, first_layout, 0, &keysyms);
    assert(keysyms_count == 1);
    assert(keysyms[0] == 0x1ffffffd);
    key = XkbKey(keymap, kc);
    assert(key);
    assert(key->modmap == Mod1Mask);

    kc = xkb_keymap_key_by_name(keymap, "AD02");
    keysyms_count = xkb_keymap_key_get_syms_by_level(keymap, kc, first_layout, 0, &keysyms);
    assert(keysyms_count == 1);
    assert(keysyms[0] == 0x1ffffffe);
    key = XkbKey(keymap, kc);
    assert(key);
    assert(key->modmap == Mod2Mask);

    kc = xkb_keymap_key_by_name(keymap, "AD03");
    keysyms_count = xkb_keymap_key_get_syms_by_level(keymap, kc, first_layout, 0, &keysyms);
    assert(keysyms_count == 1);
    assert(keysyms[0] == 0x1fffffff);
    /* Invalid numeric keysym */
    keysyms_count = xkb_keymap_key_get_syms_by_level(keymap, kc, first_layout, 1, &keysyms);
    assert(keysyms_count == 0);
    key = XkbKey(keymap, kc);
    assert(key);
    assert(key->modmap == Mod3Mask);

    xkb_keymap_unref(keymap);
    xkb_context_unref(context);
}

static void
test_multiple_keysyms_per_level(void)
{
    struct xkb_context *context = test_get_context(CONTEXT_NO_FLAG);
    struct xkb_keymap *keymap;
    xkb_keycode_t kc;
    int keysyms_count;
    const xkb_layout_index_t first_layout = 0;
    const xkb_keysym_t *keysyms;

    assert(context);

    keymap = test_compile_rules(context, XKB_KEYMAP_FORMAT_TEXT_V1, "evdev",
                                "pc104", "awesome", NULL, NULL);
    assert(keymap);

    kc = xkb_keymap_key_by_name(keymap, "AD01");
    keysyms_count = xkb_keymap_key_get_syms_by_level(keymap, kc, first_layout, 0, &keysyms);
    assert(keysyms_count == 3);
    assert(keysyms[0] == 'q');
    assert(keysyms[1] == 'a');
    assert(keysyms[2] == 'b');

    kc = xkb_keymap_key_by_name(keymap, "AD03");
    keysyms_count = xkb_keymap_key_get_syms_by_level(keymap, kc, first_layout, 1, &keysyms);
    assert(keysyms_count == 2);
    assert(keysyms[0] == 'E');
    assert(keysyms[1] == 'F');

    // Invalid keysyms
    kc = xkb_keymap_key_by_name(keymap, "AD06");
    // Only the invalid keysym is dropped, remaining one overrides previous entry
    keysyms_count = xkb_keymap_key_get_syms_by_level(keymap, kc, first_layout, 0, &keysyms);
    assert(keysyms_count == 1);
    assert(keysyms[0] == XKB_KEY_ydiaeresis);
    // All the keysyms are invalid and dropped, previous entry not overriden
    keysyms_count = xkb_keymap_key_get_syms_by_level(keymap, kc, first_layout, 1, &keysyms);
    assert(keysyms_count == 1);
    assert(keysyms[0] == 'Y');

    xkb_keymap_unref(keymap);
    xkb_context_unref(context);
}

static void
test_multiple_actions_per_level(void)
{
    struct xkb_context *context = test_get_context(CONTEXT_NO_FLAG);
    struct xkb_keymap *keymap;
    struct xkb_state *state;
    xkb_keycode_t kc;
    int keysyms_count;
    const xkb_layout_index_t first_layout = 0;
    const xkb_keysym_t *keysyms;
    xkb_mod_index_t ctrl, level3;
    xkb_layout_index_t layout;
    xkb_mod_mask_t base_mods;

    assert(context);

    /* Test various ways to set multiple actions */
    keymap = test_compile_rules(context, XKB_KEYMAP_FORMAT_TEXT_V1, "evdev",
                                "pc104", "multiple_actions,cz", NULL, NULL);
    assert(keymap);

    kc = xkb_keymap_key_by_name(keymap, "LCTL");
    keysyms_count = xkb_keymap_key_get_syms_by_level(keymap, kc, first_layout, 0, &keysyms);
    assert(keysyms_count == 2);
    assert(keysyms[0] == XKB_KEY_Control_L);
    assert(keysyms[1] == XKB_KEY_ISO_Group_Shift);
    ctrl = xkb_keymap_mod_get_index(keymap, XKB_MOD_NAME_CTRL);
    level3 = xkb_keymap_mod_get_index(keymap, "Mod5");
    state = xkb_state_new(keymap);
    assert(state);
    layout = xkb_state_key_get_layout(state, KEY_LEFTCTRL + EVDEV_OFFSET);
    assert(layout == 0);
    xkb_state_update_key(state, KEY_LEFTCTRL + EVDEV_OFFSET, XKB_KEY_DOWN);
    base_mods = xkb_state_serialize_mods(state, XKB_STATE_MODS_DEPRESSED);
    assert(base_mods == (UINT32_C(1) << ctrl));
    layout = xkb_state_serialize_layout(state, XKB_STATE_LAYOUT_DEPRESSED);
    assert(layout == 1);
    layout = xkb_state_serialize_layout(state, XKB_STATE_LAYOUT_LATCHED);
    assert(layout == 0);
    layout = xkb_state_serialize_layout(state, XKB_STATE_LAYOUT_LOCKED);
    assert(layout == 0);
    layout = xkb_state_serialize_layout(state, XKB_STATE_LAYOUT_EFFECTIVE);
    assert(layout == 1);
    xkb_state_update_key(state, KEY_LEFTCTRL + EVDEV_OFFSET, XKB_KEY_UP);
    base_mods = xkb_state_serialize_mods(state, XKB_STATE_MODS_DEPRESSED);
    assert(base_mods == 0);
    layout = xkb_state_serialize_layout(state, XKB_STATE_LAYOUT_DEPRESSED);
    assert(layout == 0);
    layout = xkb_state_serialize_layout(state, XKB_STATE_LAYOUT_LATCHED);
    assert(layout == 0);
    layout = xkb_state_serialize_layout(state, XKB_STATE_LAYOUT_LOCKED);
    assert(layout == 0);
    layout = xkb_state_serialize_layout(state, XKB_STATE_LAYOUT_EFFECTIVE);
    assert(layout == 0);
    xkb_state_update_key(state, KEY_LVL3 + EVDEV_OFFSET, XKB_KEY_DOWN);
    base_mods = xkb_state_serialize_mods(state, XKB_STATE_MODS_DEPRESSED);
    assert(base_mods == (UINT32_C(1) << level3));
    layout = xkb_state_serialize_layout(state, XKB_STATE_LAYOUT_DEPRESSED);
    assert(layout == 1);
    layout = xkb_state_serialize_layout(state, XKB_STATE_LAYOUT_LATCHED);
    assert(layout == 0);
    layout = xkb_state_serialize_layout(state, XKB_STATE_LAYOUT_LOCKED);
    assert(layout == 0);
    layout = xkb_state_serialize_layout(state, XKB_STATE_LAYOUT_EFFECTIVE);
    assert(layout == 1);
    xkb_state_update_key(state, KEY_LVL3 + EVDEV_OFFSET, XKB_KEY_UP);
    base_mods = xkb_state_serialize_mods(state, XKB_STATE_MODS_DEPRESSED);
    assert(base_mods == 0);
    layout = xkb_state_serialize_layout(state, XKB_STATE_LAYOUT_DEPRESSED);
    assert(layout == 0);
    layout = xkb_state_serialize_layout(state, XKB_STATE_LAYOUT_LATCHED);
    assert(layout == 0);
    layout = xkb_state_serialize_layout(state, XKB_STATE_LAYOUT_LOCKED);
    assert(layout == 0);
    layout = xkb_state_serialize_layout(state, XKB_STATE_LAYOUT_EFFECTIVE);
    assert(layout == 0);
    xkb_state_unref(state);

    assert(test_key_seq(
        keymap,
        KEY_2,         BOTH, XKB_KEY_2,         NEXT,
        /* Control switch to the second group */
        KEY_LEFTCTRL,  DOWN, XKB_KEY_Control_L, XKB_KEY_ISO_Group_Shift, NEXT,
        KEY_2,         BOTH, XKB_KEY_ecaron,    NEXT,
        KEY_LEFTCTRL,  UP,   XKB_KEY_Control_L, XKB_KEY_ISO_Group_Shift, NEXT,
        KEY_2,         BOTH, XKB_KEY_2,         NEXT,
        KEY_RIGHTCTRL, DOWN, XKB_KEY_Control_R, NEXT,
        KEY_2,         BOTH, XKB_KEY_ecaron,    NEXT,
        KEY_RIGHTCTRL, UP,   XKB_KEY_Control_R, NEXT,
        KEY_2,         BOTH, XKB_KEY_2,         NEXT,
        /* Fake keys switch to the second group too */
        KEY_LVL3,      DOWN, XKB_KEY_ISO_Level3_Shift, XKB_KEY_ISO_Group_Shift, NEXT,
        KEY_2,         BOTH, XKB_KEY_at,        NEXT,
        KEY_LVL3,      UP,   XKB_KEY_ISO_Level3_Shift,
                             /* Only one keysym, group=2 + level3(ralt_switch):2 */
                             NEXT,
        KEY_2,         BOTH, XKB_KEY_2,         NEXT,
        KEY_LVL5,      DOWN, XKB_KEY_ISO_Level3_Shift, XKB_KEY_ISO_Group_Shift, NEXT,
        KEY_2,         BOTH, XKB_KEY_at,        NEXT,
        KEY_LVL5,      UP,   XKB_KEY_ISO_Level3_Shift, XKB_KEY_ISO_Group_Shift, NEXT,
        KEY_2,         BOTH, XKB_KEY_2,         NEXT,
        /* Alt have different keysyms & actions count */
        KEY_LEFTALT,   DOWN, XKB_KEY_Alt_L,     NEXT,
        KEY_2,         BOTH, XKB_KEY_ecaron,    NEXT,
        KEY_LEFTALT,   UP,   XKB_KEY_Alt_L,     NEXT,
        KEY_RIGHTALT,  DOWN, XKB_KEY_Alt_R, XKB_KEY_ISO_Group_Shift, NEXT,
        KEY_2,         BOTH, XKB_KEY_2,         NEXT,
        KEY_RIGHTALT,  UP,   XKB_KEY_Alt_R, XKB_KEY_ISO_Group_Shift, NEXT,
        /* Super have different keysyms & actions count */
        KEY_LEFTMETA,  DOWN, XKB_KEY_Super_L, XKB_KEY_ISO_Group_Shift, NEXT,
        KEY_2,         BOTH, XKB_KEY_ecaron,    NEXT,
        KEY_LEFTMETA,  UP,   XKB_KEY_Super_L, XKB_KEY_ISO_Group_Shift, NEXT,
        KEY_RIGHTMETA, DOWN, XKB_KEY_Super_R, XKB_KEY_ISO_Group_Shift, NEXT,
        KEY_2,         BOTH, XKB_KEY_ecaron,    NEXT,
        KEY_RIGHTMETA, UP,   XKB_KEY_Super_R, XKB_KEY_ISO_Group_Shift, NEXT,
        KEY_2,         BOTH, XKB_KEY_2,        NEXT,
        /* Incompatible actions categories */
        KEY_RO,        DOWN, XKB_KEY_Control_L, XKB_KEY_Shift_L, NEXT,
        KEY_2,         BOTH, XKB_KEY_2,        NEXT,
        KEY_RO,        UP,   XKB_KEY_Control_L, XKB_KEY_Shift_L, NEXT,
        KEY_YEN,       DOWN, XKB_KEY_Control_L, XKB_KEY_Shift_L, NEXT,
        KEY_2,         BOTH, XKB_KEY_2,        NEXT,
        KEY_YEN,       UP,   XKB_KEY_Control_L, XKB_KEY_Shift_L, NEXT,
        /* Test various overrides */
        KEY_Z,         DOWN, XKB_KEY_Control_L, XKB_KEY_ISO_Group_Shift, NEXT,
        KEY_2,         BOTH, XKB_KEY_ecaron,   NEXT,
        KEY_Z,         UP,   XKB_KEY_y,        NEXT,
        KEY_X,         BOTH, XKB_KEY_x,        NEXT,
        KEY_C,         DOWN, XKB_KEY_NoSymbol, NEXT,
        KEY_2,         BOTH, XKB_KEY_at,       NEXT,
        KEY_C,         UP,   XKB_KEY_ampersand, NEXT,
        KEY_V,         DOWN, XKB_KEY_NoSymbol, NEXT,
        KEY_2,         BOTH, XKB_KEY_2,        NEXT,
        KEY_V,         UP,   XKB_KEY_NoSymbol, NEXT,
        KEY_B,         DOWN, XKB_KEY_ISO_Level3_Shift, XKB_KEY_ISO_Group_Shift, NEXT,
        KEY_2,         BOTH, XKB_KEY_at,       NEXT,
        KEY_B,         UP,   XKB_KEY_braceleft,NEXT,
        KEY_N,         DOWN, XKB_KEY_Control_L, NEXT,
        KEY_2,         BOTH, XKB_KEY_2,        NEXT,
        KEY_N,         UP,   XKB_KEY_Control_L, NEXT,
        KEY_M,         DOWN, XKB_KEY_ISO_Level3_Shift, XKB_KEY_ISO_Group_Shift, NEXT,
        KEY_2,         BOTH, XKB_KEY_at,       NEXT,
        KEY_M,         UP,   XKB_KEY_asciicircum, NEXT,
        /* Modifier_Map */
        KEY_Q,         DOWN, XKB_KEY_a, XKB_KEY_b, NEXT,
        KEY_2,         BOTH, XKB_KEY_at,       NEXT,
        KEY_Q,         UP,   XKB_KEY_a, XKB_KEY_b, NEXT,
        KEY_2,         BOTH, XKB_KEY_2,        FINISH));

    xkb_keymap_unref(keymap);

    /* TODO: This example is intended to make keyboard shortcuts use the first
     *       layout. However, this requires to be able to configure group redirect
     *       at the *keymap* level, then use ISO_First_Group and SetGroup(group=-4).
     *       Change the symbols and this test once this is merged. */
    keymap = test_compile_rules(context, XKB_KEYMAP_FORMAT_TEXT_V1, "evdev",
                                "pc104", "awesome,cz", NULL, "grp:menu_toggle");
    assert(keymap);

    ctrl = xkb_keymap_mod_get_index(keymap, XKB_MOD_NAME_CTRL);

    kc = xkb_keymap_key_by_name(keymap, "LCTL");
    keysyms_count = xkb_keymap_key_get_syms_by_level(keymap, kc, first_layout, 0, &keysyms);
    assert(keysyms_count == 2);
    assert(keysyms[0] == XKB_KEY_Control_L);
    assert(keysyms[1] == XKB_KEY_ISO_Next_Group);

    state = xkb_state_new(keymap);
    assert(state);
    layout = xkb_state_key_get_layout(state, KEY_LEFTCTRL + EVDEV_OFFSET);
    assert(layout == 0);
    xkb_state_update_key(state, KEY_LEFTCTRL + EVDEV_OFFSET, XKB_KEY_DOWN);
    base_mods = xkb_state_serialize_mods(state, XKB_STATE_MODS_DEPRESSED);
    assert(base_mods == (UINT32_C(1) << ctrl));
    layout = xkb_state_key_get_layout(state, XKB_KEY_2 + EVDEV_OFFSET);
    assert(layout == 1);
    xkb_state_update_key(state, KEY_LEFTCTRL + EVDEV_OFFSET, XKB_KEY_UP);
    base_mods = xkb_state_serialize_mods(state, XKB_STATE_MODS_DEPRESSED);
    assert(base_mods == 0);
    layout = xkb_state_key_get_layout(state, XKB_KEY_2 + EVDEV_OFFSET);
    assert(layout == 0);
    xkb_state_update_key(state, KEY_COMPOSE + EVDEV_OFFSET, XKB_KEY_DOWN);
    xkb_state_update_key(state, KEY_COMPOSE + EVDEV_OFFSET, XKB_KEY_UP);
    layout = xkb_state_key_get_layout(state, XKB_KEY_2 + EVDEV_OFFSET);
    assert(layout == 1);
    xkb_state_update_key(state, KEY_LEFTCTRL + EVDEV_OFFSET, XKB_KEY_DOWN);
    base_mods = xkb_state_serialize_mods(state, XKB_STATE_MODS_DEPRESSED);
    assert(base_mods == (UINT32_C(1) << ctrl));
    layout = xkb_state_key_get_layout(state, XKB_KEY_2 + EVDEV_OFFSET);
    assert(layout == 0);
    xkb_state_update_key(state, KEY_LEFTCTRL + EVDEV_OFFSET, XKB_KEY_UP);
    base_mods = xkb_state_serialize_mods(state, XKB_STATE_MODS_DEPRESSED);
    assert(base_mods == 0);
    layout = xkb_state_key_get_layout(state, XKB_KEY_2 + EVDEV_OFFSET);
    assert(layout == 1);
    xkb_state_unref(state);

    assert(test_key_seq(keymap,
                        KEY_2,        BOTH, XKB_KEY_2,         NEXT,
                        KEY_LEFTCTRL, DOWN, XKB_KEY_Control_L, XKB_KEY_ISO_Next_Group, NEXT,
                        KEY_2,        BOTH, XKB_KEY_ecaron,    NEXT,
                        KEY_LEFTCTRL, UP,   XKB_KEY_Control_L, XKB_KEY_ISO_Next_Group, NEXT,
                        KEY_COMPOSE,  BOTH, XKB_KEY_ISO_Next_Group, NEXT,
                        KEY_2,        BOTH, XKB_KEY_ecaron,    NEXT,
                        KEY_LEFTCTRL, DOWN, XKB_KEY_Control_L, XKB_KEY_ISO_Next_Group, NEXT,
                        KEY_2,        BOTH, XKB_KEY_2,         NEXT,
                        KEY_LEFTCTRL, UP,   XKB_KEY_Control_L, XKB_KEY_ISO_Next_Group, NEXT,
                        KEY_2,        BOTH, XKB_KEY_ecaron,    FINISH));

    xkb_keymap_unref(keymap);
    xkb_context_unref(context);
}

static void
count_keys(struct xkb_keymap *keymap, xkb_keycode_t key, void *data)
{
    if (!xkb_keymap_key_get_name(keymap, key))
        return;
    darray_size_t * const count = data;
    (*count)++;
}

static void
test_keynames_atoms(void)
{
    static struct {
        const char *rules;
        xkb_keycode_t max_keycode;
        darray_size_t num_aliases;
        darray_size_t num_atoms;
        darray_size_t num_key_names;
    } tests[] = {
        {
            .rules = "base",
            .max_keycode = 255,
            .num_aliases = 63,
            .num_atoms = 484,
            .num_key_names = 325,
        },
        {
            .rules = "evdev",
            .max_keycode = 569,
            .num_aliases = 33,
            .num_atoms = 501,
            .num_key_names = 305,
        },
    };

    for (size_t t = 0; t < ARRAY_SIZE(tests); t++) {
        fprintf(stderr, "------\n*** %s: #%zu ***\n", __func__, t);

        struct xkb_context *context = test_get_context(CONTEXT_NO_FLAG);
        struct xkb_keymap *keymap = test_compile_rules(
            context, XKB_KEYMAP_FORMAT_TEXT_V1, tests[t].rules,
            "pc104", "us", NULL, NULL
        );
        assert(keymap);

        darray_size_t expected, got;

        expected = (darray_size_t) tests[t].max_keycode;
        got = xkb_keymap_max_keycode(keymap);
        assert_eq("keynames max keycode", expected, got, "%u");

        expected = tests[t].num_aliases;
        got = keymap->num_key_aliases;
        assert_eq("keynames num aliases", expected, got, "%u");

        expected = tests[t].num_atoms;
        got = xkb_atom_table_size(context);
        assert_eq("atoms", expected, got, "%u");

        /*
         * Find size of the temporary key name LUT used during compilation.
         * It corresponds to: max(key name/alias atom) + 1.
         */
        darray_size_t num_key_names = 0;
        for (xkb_atom_t a = 0; a < xkb_atom_table_size(context); a++) {
            const char *name = xkb_atom_text(context, a);
            if (name == NULL)
                continue;
            if (xkb_keymap_key_by_name(keymap, name) != XKB_KEYCODE_INVALID) {
                num_key_names = a + 1;
            }
        }

        expected = tests[t].num_key_names;
        got = num_key_names;
        assert_eq("keynames atoms", expected, got, "%u");

        /* Count valid key names */
        got = keymap->num_key_aliases;
        xkb_keymap_key_for_each(keymap, count_keys, &got);

        /*
         * Check that we do not waste too much memory with non-key name/alias
         * entries in the LUT.
         */
        const double valid_entries = (double) got / num_key_names;
        const double valid_entries_min = 0.92;
        const double valid_entries_max = 1.0;
        assert_printf(valid_entries >= valid_entries_min &&
                      valid_entries < valid_entries_max,
                      "No enough valid entries; expected: %f <= %f < %f\n",
                      valid_entries_min, valid_entries, valid_entries_max);

        xkb_keymap_unref(keymap);
        xkb_context_unref(context);
    }
}

static void
test_key_iterator(void)
{
    struct xkb_context *context = test_get_context(CONTEXT_NO_FLAG);
    assert(context);

    struct xkb_keymap *keymap = test_compile_string(
        context, XKB_KEYMAP_FORMAT_TEXT_V1, "xkb_keymap {};"
    );

    // NOLINTBEGIN(clang-analyzer-deadcode.DeadStores)
    // NOLINTBEGIN(readability-redundant-nested-if)
    // NOLINTBEGIN(readability-trivial-switch)
    //! [xkb_keymap_key_iterator_init_example]
    enum xkb_status status;
    struct xkb_keymap_key_iterator_config config = {
        .size = sizeof(config),
        .flags = XKB_KEYMAP_KEY_ITERATOR_NO_FLAGS,
    };
    struct xkb_keymap_key_iterator iter;
    status = xkb_keymap_key_iterator_init(&iter, keymap, &config);
    switch(status) {
    case XKB_SUCCESS:
        break;
    // handle errors
    // ...
    default:
        exit(EXIT_FAILURE);
    }
    xkb_keycode_t kc;
    while ((kc = xkb_keymap_key_iterator_next(&iter)) != XKB_KEYCODE_INVALID) {
        // ...
    }
    //! [xkb_keymap_key_iterator_init_example]
    // NOLINTEND(readability-trivial-switch)
    // NOLINTEND(readability-redundant-nested-if)
    // NOLINTEND(clang-analyzer-deadcode.DeadStores)

    /* Reject invalid flags */
    config.flags = UINT32_MAX;
    assert(xkb_keymap_key_iterator_init(&iter, keymap, &config) ==
           XKB_ERROR_UNSUPPORTED_KEY_ITERATOR_FLAGS);
    /* Reject invalid keycode */
    config.flags = 0;
    config.start = XKB_KEYCODE_INVALID;
    assert(xkb_keymap_key_iterator_init(&iter, keymap, &config) ==
           XKB_ERROR_INVALID_KEYCODE);

    xkb_keymap_unref(keymap);

    static_assert(XKB_KEYCODE_MAX_CONTIGUOUS == 0xfff, "Out-of-sync");
    static const xkb_keycode_t test0_all[] = {1, 2, 9};
    static const xkb_keycode_t test0_bound[] = {2, 9};
    static const xkb_keycode_t test1_all[] = {0x1000, 0x2000, 0x9000};
    static const xkb_keycode_t test1_bound[] = {0x2000, 0x9000};
    static const xkb_keycode_t test2_all[] = {9, 0x1000, 0x2000};
    static const xkb_keycode_t test2_bound[] = {9, 0x2000};

    enum { ITER_DEFAULT_START, ITER_EXPLICIT_START, _NUM_ITER_START_TYPES };
    enum { ITER_ASCENDING, ITER_DESCENDING, _NUM_ITER_DIRECTIONS };
    enum { ITER_ALL_KEYS, ITER_BOUND_KEYS, _NUM_ITER_KEY_BOUND_TYPES };

    static const struct {
        const char *keymap;
        struct test_key_iterator {
            struct test_key_iterator_direction {
                const xkb_keycode_t *keys;
                size_t keys_count;
            } directions[_NUM_ITER_DIRECTIONS][_NUM_ITER_KEY_BOUND_TYPES];
            xkb_keycode_t start;
        } data[_NUM_ITER_START_TYPES];
    } tests[] = {
        {
            .keymap = "xkb_keymap {};",
            .data = {
                [ITER_DEFAULT_START] = {
                    .start = 0,
                    .directions = {{{0}}},
                },
                [ITER_EXPLICIT_START] = {
                    .start = 2,
                    .directions = {{{0}}},
                },
            },
        },
        {
            .keymap =
                "xkb_keymap {\n"
                "  xkb_keycodes {\n"
                "    <2> = 2;\n"
                "    <1> = 1;\n"
                "    <9> = 9;\n"
                "  };\n"
                "  xkb_symbols {\n"
                "    key <2> {[2]};\n"
                "    key <9> {[9]};\n"
                "  };\n"
                "};",
            .data = {
                [ITER_DEFAULT_START] = {
                    .start = 0,
                    .directions = {
                        [ITER_ASCENDING] = {
                            [ITER_ALL_KEYS] = {
                                .keys = test0_all,
                                .keys_count = ARRAY_SIZE(test0_all),
                            },
                            [ITER_BOUND_KEYS] = {
                                .keys = test0_bound,
                                .keys_count = ARRAY_SIZE(test0_bound),
                            }
                        },
                        [ITER_DESCENDING] = {
                            [ITER_ALL_KEYS] = {
                                .keys = test0_all + ARRAY_SIZE(test0_all) - 1,
                                .keys_count = ARRAY_SIZE(test0_all),
                            },
                            [ITER_BOUND_KEYS] = {
                                .keys = test0_bound + ARRAY_SIZE(test0_bound) - 1,
                                .keys_count = ARRAY_SIZE(test0_bound),
                            }
                        },
                    },
                },
                [ITER_EXPLICIT_START] = {
                    .start = 2,
                    .directions = {
                        [ITER_ASCENDING] = {
                            [ITER_ALL_KEYS] = {
                                .keys = &test0_all[1],
                                .keys_count = 2,
                            },
                            [ITER_BOUND_KEYS] = {
                                .keys = test0_bound,
                                .keys_count = ARRAY_SIZE(test0_bound),
                            }
                        },
                        [ITER_DESCENDING] = {
                            [ITER_ALL_KEYS] = {
                                .keys = &test0_all[1],
                                .keys_count = 2,
                            },
                            [ITER_BOUND_KEYS] = {
                                .keys = test0_bound,
                                .keys_count = 1,
                            }
                        },
                    },
                }
            },
        },
        {
            .keymap =
                "xkb_keymap {\n"
                "  xkb_keycodes {\n"
                "    <0x2000> = 0x2000;\n"
                "    <0x1000> = 0x1000;\n"
                "    <0x9000> = 0x9000;\n"
                "  };\n"
                "  xkb_symbols {\n"
                "    key <0x2000> {[2]};\n"
                "    key <0x9000> {[9]};\n"
                "  };\n"
                "};",
            .data = {
                [ITER_DEFAULT_START] = {
                    .start = 0,
                    .directions = {
                        [ITER_ASCENDING] = {
                            [ITER_ALL_KEYS] = {
                                .keys = test1_all,
                                .keys_count = ARRAY_SIZE(test1_all),
                            },
                            [ITER_BOUND_KEYS] = {
                                .keys = test1_bound,
                                .keys_count = ARRAY_SIZE(test1_bound),
                            }
                        },
                        [ITER_DESCENDING] = {
                            [ITER_ALL_KEYS] = {
                                .keys = test1_all + ARRAY_SIZE(test1_all) - 1,
                                .keys_count = ARRAY_SIZE(test1_all),
                            },
                            [ITER_BOUND_KEYS] = {
                                .keys = test1_bound + ARRAY_SIZE(test1_bound) - 1,
                                .keys_count = ARRAY_SIZE(test1_bound),
                            }
                        },
                    },
                },
                [ITER_EXPLICIT_START] = {
                    .start = 0x4000,
                    .directions = {
                        [ITER_ASCENDING] = {
                            [ITER_ALL_KEYS] = {
                                .keys = &test1_all[2],
                                .keys_count = 1,
                            },
                            [ITER_BOUND_KEYS] = {
                                .keys = &test1_bound[1],
                                .keys_count = 1,
                            }
                        },
                        [ITER_DESCENDING] = {
                            [ITER_ALL_KEYS] = {
                                .keys = &test1_all[1],
                                .keys_count = 2,
                            },
                            [ITER_BOUND_KEYS] = {
                                .keys = test1_bound,
                                .keys_count = 1,
                            }
                        },
                    },
                }
            },
        },
        {
            .keymap =
                "xkb_keymap {\n"
                "  xkb_keycodes {\n"
                "    <0x2000> = 0x2000;\n"
                "    <0x1000> = 0x1000;\n"
                "    <9> = 9;\n"
                "  };\n"
                "  xkb_symbols {\n"
                "    key <0x2000> {[2]};\n"
                "    key <9> {[9]};\n"
                "  };\n"
                "};",
            .data = {
                [ITER_DEFAULT_START] = {
                    .start = 0,
                    .directions = {
                        [ITER_ASCENDING] = {
                            [ITER_ALL_KEYS] = {
                                .keys = test2_all,
                                .keys_count = ARRAY_SIZE(test2_all),
                            },
                            [ITER_BOUND_KEYS] = {
                                .keys = test2_bound,
                                .keys_count = ARRAY_SIZE(test2_bound),
                            }
                        },
                        [ITER_DESCENDING] = {
                            [ITER_ALL_KEYS] = {
                                .keys = test2_all + ARRAY_SIZE(test2_all) - 1,
                                .keys_count = ARRAY_SIZE(test2_all),
                            },
                            [ITER_BOUND_KEYS] = {
                                .keys = test2_bound + ARRAY_SIZE(test2_bound) - 1,
                                .keys_count = ARRAY_SIZE(test2_bound),
                            }
                        },
                    },
                },
                [ITER_EXPLICIT_START] = {
                    .start = 12,
                    .directions = {
                        [ITER_ASCENDING] = {
                            [ITER_ALL_KEYS] = {
                                .keys = &test2_all[1],
                                .keys_count = 2,
                            },
                            [ITER_BOUND_KEYS] = {
                                .keys = &test2_bound[1],
                                .keys_count = 1,
                            }
                        },
                        [ITER_DESCENDING] = {
                            [ITER_ALL_KEYS] = {
                                .keys = &test2_all[0],
                                .keys_count = 1,
                            },
                            [ITER_BOUND_KEYS] = {
                                .keys = &test2_bound[0],
                                .keys_count = 1,
                            }
                        },
                    },
                }
            },
        },
    };

    for (size_t t = 0; t < ARRAY_SIZE(tests); t++) {
        keymap = test_compile_string(
            context, XKB_KEYMAP_FORMAT_TEXT_V1, tests[t].keymap
        );
        assert(keymap);

        static const enum xkb_keymap_key_iterator_flags flags[] = {
            XKB_KEYMAP_KEY_ITERATOR_NO_FLAGS,
            XKB_KEYMAP_KEY_ITERATOR_DESCENDING_ORDER,
            XKB_KEYMAP_KEY_ITERATOR_INCLUDE_UNBOUND,
            XKB_KEYMAP_KEY_ITERATOR_DESCENDING_ORDER |
            XKB_KEYMAP_KEY_ITERATOR_INCLUDE_UNBOUND,
        };
        for (size_t f = 0; f < ARRAY_SIZE(flags); f++) {
            config.flags = flags[f];
            const bool ascending = !(
                flags[f] &
                XKB_KEYMAP_KEY_ITERATOR_DESCENDING_ORDER
            );
            const bool skip_unbound = !(
                flags[f] &
                XKB_KEYMAP_KEY_ITERATOR_INCLUDE_UNBOUND
            );

            enum { NEW, RESET, WITH_START };

            const struct test_key_iterator * start_config[] = {
                [NEW] = &tests[t].data[ITER_DEFAULT_START],
                [RESET] = &tests[t].data[ITER_DEFAULT_START],
                [WITH_START] = &tests[t].data[ITER_EXPLICIT_START],
            };

            for (int i = NEW; i <= WITH_START; i++) {
                config.flags = flags[f];
                config.start = start_config[i]->start;
                fprintf(stderr,
                        "------\n*** %s: #%zu, flags: #%zu (0x%x), "
                        "config: #%d, start: %"PRIu32"  ***\n",
                        __func__, t, f, config.flags, i, config.start);
                assert(xkb_keymap_key_iterator_init(&iter, keymap, &config) ==
                       XKB_SUCCESS);

                const struct test_key_iterator_direction *test =
                    &start_config[i]->directions[!ascending][skip_unbound];

                size_t count = 0;
                const xkb_keycode_t *current_expected = test->keys;
                xkb_keycode_t current = 0;
                xkb_keycode_t previous = (ascending)
                    ? 0
                    : XKB_KEYCODE_INVALID;

                while ((current = xkb_keymap_key_iterator_next(&iter)) !=
                        XKB_KEYCODE_INVALID)
                {
                    assert(count < test->keys_count);
                    assert_eq("Check keycode", *current_expected, current, "%"PRIu32);
                    assert((ascending && current > previous) ^
                           (!ascending && current < previous));

                    count++;
                    if (ascending)
                        current_expected++;
                    else
                        current_expected--;
                    previous = current;
                }

                assert_eq("Final count", test->keys_count, count, "%zu");
            }
        }

        xkb_keymap_unref(keymap);
    }

    xkb_context_unref(context);
}

/*
 * Github issue 934: commit b09aa7c6d8440e1690619239fe57e5f12374af0d introduced
 * a segfault while trying to optimize key aliases allocation.
 */
static void
test_issue_934(void)
{
    struct xkb_keymap *keymap;
    struct xkb_context *context = test_get_context(CONTEXT_NO_FLAG);
    assert(context);

    keymap = test_compile_rules(context, XKB_KEYMAP_FORMAT_TEXT_V1,
                                "base", "pc104", "us", NULL, NULL);
    assert(keymap);
    xkb_keymap_unref(keymap);

    /* Would segfaulted before */
    keymap = test_compile_rules(context, XKB_KEYMAP_FORMAT_TEXT_V1,
                                "evdev", "pc104", "us", NULL, NULL);
    assert(keymap);
    xkb_keymap_unref(keymap);

    xkb_context_unref(context);
}

static void
test_serialize_layouts_subset(bool update_output_files)
{
    struct xkb_context *context = test_get_context(CONTEXT_NO_FLAG);
    assert(context);

    /*
     * This keymap is used to test that vmods remains unchanged, independently
     * of the subset of layouts.
     */
    static const char keymap_str[] =
        "xkb_keymap {\n"
        "  xkb_keycodes { <LALT> = 64; <RALT> = 108; };\n"
        "  xkb_compat {\n"
        "    virtual_modifiers  Alt, LevelThree;\n"
        "    interpret.repeat= False;\n"
        "    setMods.clearLocks= True;\n"
        "    interpret Alt_L+Any {\n"
        "      virtualModifier= Alt;\n"
        "      action = SetMods(modifiers=modMapMods);\n"
        "    };\n"
        "    interpret ISO_Level3_Shift+Any {\n"
        "      useModMapMods= level1;\n"
        "      virtualModifier= LevelThree;\n"
        "      action= SetMods(modifiers=LevelThree);\n"
        "    };\n"
        "  };\n"
        "  xkb_symbols {\n"
        "    name[1] = \"1\";\n"
        "    name[2] = \"2\";\n"
        "    name[3] = \"3\";\n"
        "    name[4] = \"4\";\n"
        "    name[5] = \"5\";\n"
        "    name[6] = \"6\";\n"
        "    key <LALT> {\n"
        "      groupsRedirect = 1,\n"
        "      symbols[1] = [Alt_L],\n"
        "      symbols[3] = [ISO_Level3_Shift],\n"
        "      symbols[4] = [a],\n"
        "      symbols[5] = [Alt_L],\n"
        "      symbols[6] = [b]\n"
        "    };\n"
        "    key <RALT> {\n"
        "      groupsRedirect = 2,\n"
        "      symbols[1] = [ISO_Level3_Shift],\n"
        "      symbols[3] = [c],\n"
        "      symbols[4] = [ISO_Level3_Shift],\n"
        "      symbols[5] = [d],\n"
        "      symbols[6] = [e]\n"
        "    };\n"
        "    modifier_map Mod1 { <LALT> };\n"
        "    modifier_map Mod5 { ISO_Level3_Shift };\n"
        "  };\n"
        "};";

    struct xkb_keymap * const keymap = xkb_keymap_new_from_buffer(
        context, keymap_str, sizeof(keymap_str),
        XKB_KEYMAP_FORMAT_TEXT_V2, XKB_KEYMAP_COMPILE_NO_FLAGS
    );
    assert(keymap);

    static const struct {
        xkb_layout_mask_t layouts;
        const char* expected;
    } tests[] = {
        {
            .layouts = 0x3f,
            .expected = GOLDEN_TESTS_OUTPUTS "serialize-layouts-subset-all.xkb"
        },
        {
            .layouts = 0x1e,
            .expected = GOLDEN_TESTS_OUTPUTS "serialize-layouts-subset-2,3,4,5.xkb"
        },
        {
            .layouts = 0x1c,
            .expected = GOLDEN_TESTS_OUTPUTS "serialize-layouts-subset-3,4,5.xkb"
        },
        {
            .layouts = 0x20,
            .expected = GOLDEN_TESTS_OUTPUTS "serialize-layouts-subset-6.xkb"
        },
    };

    for (size_t t = 0; t < ARRAY_SIZE(tests); t++) {
        fprintf(stderr, "------\n*** %s: #%zu ***\n", __func__, t);
        const struct xkb_keymap_serialize_config config = {
            .size = sizeof(config),
            .format = XKB_KEYMAP_FORMAT_TEXT_V2,
            .flags = TEST_KEYMAP_SERIALIZE_FLAGS |
                     XKB_KEYMAP_SERIALIZE_EXPLICIT_VMODS,
            .layouts = tests[t].layouts,
        };
        struct xkb_keymap_serialize_result result = { .size = sizeof(result) };
        const enum xkb_status ret =
            xkb_keymap_serialize(keymap, &config, &result);
        assert(ret ^ !!result.serialized);
        assert(ret ^ !!tests[t].expected);
        assert(!!result.serialized == !!tests[t].expected);
        assert_eq("layout mask", tests[t].layouts, result.layouts, "%"PRIx32);

        char* const path = test_get_path(tests[t].expected);
        assert(path);
        if (tests[t].expected) {
            assert(result.length == strlen(result.serialized) + 1);
            if (update_output_files) {
                fprintf(stderr, "Writing golden test output to: %s\n", path);
                FILE *file = fopen(path, "wb");
                assert(file);
                fwrite(result.serialized, sizeof(*result.serialized),
                       result.length - 1, file);
                fclose(file);
            } else {
                fprintf(stderr, "Reading golden test output: %s\n", path);
                char* const expected = test_read_file(tests[t].expected);
                assert(expected);
                if (!streq(expected, result.serialized)) {
                    fprintf(stderr,
                            "Failure: dumped map differs from expected.\n"
                            "Path to expected file: %s\n"
                            "Length: expected %zu, got: %zu\n"
                            "Dumped map:\n%s\n",
                            path, strlen(expected),
                            result.length, result.serialized);
                    assert(false);
                }
                free(expected);
            }
        }
        free(path);
        free(result.serialized);
    }

    xkb_keymap_unref(keymap);
    xkb_context_unref(context);
}

int
main(int argc, char *argv[])
{
    test_init();

    bool update_output_files = false;
    int arg_index = 0;
    while (++arg_index < argc) {
        if (streq(argv[arg_index], "update")) {
            /* Update files with *obtained* results */
            update_output_files = true;
        }
    }

    test_supported_formats();
    test_max_refcnt();
    test_xkb_key();
    test_garbage_key();
    test_keymap();
    test_no_extra_groups();
    test_numeric_keysyms();
    test_multiple_keysyms_per_level();
    test_multiple_actions_per_level();
    test_keynames_atoms();
    test_key_iterator();
    test_issue_934();
    test_serialize_layouts_subset(update_output_files);

    return EXIT_SUCCESS;
}
