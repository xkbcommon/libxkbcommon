/*
 * Copyright © 2026 Pierre Le Marre <dev@wismill.eu>
 * SPDX-License-Identifier: MIT
 */
#pragma once

#include "config.h"

#include "xkbcommon/xkbcommon.h"
#include "utils.h"

XKB_EXPORT_PRIVATE unsigned int
xkb_state_get_refcnt(struct xkb_state *state);

XKB_EXPORT_PRIVATE void
xkb_state_set_refcnt(struct xkb_state *state, unsigned int refcnt);

/* Only for testing */
XKB_EXPORT_PRIVATE size_t
xkb_filter_saturate_all(struct xkb_state *state);
