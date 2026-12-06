/*
 * Copyright © 2020 Red Hat, Inc.
 * SPDX-License-Identifier: MIT
 */

#pragma once

#include "config.h"

#include <stdarg.h>
#include <stdint.h>

#include "xkbcommon/xkbregistry.h"
#include "utils.h"
#include "util-list.h"

struct rxkb_object;

/**
 * All our objects are refcounted and are linked to iterate through them.
 * Abstract those bits away into a shared parent class so we can generate
 * most of the functions through macros.
 *
 * Object tree:
 * - `rxkb_context`
 *   - `rxkb_model`
 *   - `rxkb_layout`
 *     - `rxkb_iso639_code`
 *     - `rxkb_iso3166_code`
 *   - `rxkb_option_group`
 *     - `rxkb_option`
 *
 * #parent is `NULL` only for `rxkb_context`.
 *
 * # Ownership model
 *
 * - Containment: a child is owned by its parent’s list and is freed by the
 *   parent’s destructor. A child is never freed directly because its #refcount
 *   drops.
 * - #refcount counts *outstanding references*: one per external reference
 *   on the object (taken via a `*_ref()` call), plus one internal pin per
 *   child of the object that has an external reference of its own:
 *   - `rxkb_context` starts at 1: its creator holds an external reference;
 *   - every other object starts at 0: no external reference, and no child
 *     holds a pin.
 * - An object with #refcount > 0 holds exactly one reference on its
 *   parent. It takes that internal pin on the first external reference
 *   (0 → 1 transition) and releases it when the last reference is dropped
 *   (1 → 0 transition).
 *   Therefore, if any object in the tree has an external reference, all its
 *   ancestors have #refcount > 0 and are alive, up to the context.
 * - Only the context is ever destroyed by its #refcount reaching 0, which
 *   means no object in the tree has an external reference. At that point every
 *   child has #refcount == 0 and the context frees the whole tree.
 * - Adding a hierarchy level only requires setting `parent` at creation;
 *   ref/unref are generic and need no per-type knowledge of the parent.
 *
 * @warning Do not take internal references on objects: the 0 ↔ 1 transitions
 * are what keep the pins balanced.
 */
struct rxkb_object {
    struct rxkb_object *parent;
    uint32_t refcount;
    struct list link;
};

static_assert(HAS_TYPE(((struct rxkb_object*)0)->refcount, uint32_t),
              "refcnt must be uint32_t so that REFCOUNT_MAX is UINT32_MAX");
#define OBJECT_REFCOUNT_MAX UINT32_MAX

/**
 * A custom function to handle logging messages.
 * @memberof rxkb_context
 *
 * @param[in,out] context
 *   The context in which the logging message was emitted.
 * @param[in] level
 *   The logging level of the message.
 * @param[in] format
 *   The format string, as in `vprintf(3)`.
 * @param[in] args
 *   The variable argument list for @a format, as in `vprintf(3)`.
 *
 * You may use `rxkb_context::rxkb_context_set_user_data()` on the context, and
 * then call `rxkb_context::rxkb_context_get_user_data()` from within this
 * function to provide it with additional private context.
 *
 * @sa `rxkb_context::rxkb_context_set_log_fn()`
 * @sa `rxkb_context::rxkb_context_set_user_data()`
 * @sa `rxkb_context::rxkb_context_get_user_data()`
 *
 * @since 1.14.0
 */
typedef void (*rxkb_context_log_fn_t)(struct rxkb_context *context,
                                      enum rxkb_log_level level,
                                      const char *format,
                                      va_list args);
