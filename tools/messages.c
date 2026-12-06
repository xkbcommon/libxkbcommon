/*
 * NOTE: This file has been generated automatically by “update-message-registry.py”.
 *       Do not edit manually!
 *
 */

/*
 * Copyright © 2023 Pierre Le Marre <dev@wismill.eu>
 * SPDX-License-Identifier: MIT
 */

#include "config.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "messages-codes.h"
#include "messages.h"
#include "utils.h"

static const struct xkb_message_entry xkb_messages[] = {
    {XKB_ERROR_SATURATED_REFERENCE_COUNTER, "Saturated reference counter"},
    {XKB_WARNING_DEPRECATED_SECTION, "Deprecated section"},
    {XKB_ERROR_MALFORMED_NUMBER_LITERAL, "Malformed number literal"},
    {XKB_WARNING_CONFLICTING_KEY_TYPE_PRESERVE_ENTRIES, "Conflicting key type preserve entries"},
    {XKB_ERROR_INTEGER_OVERFLOW, "Integer overflow"},
    {XKB_ERROR_UNSUPPORTED_MODIFIER_MASK_, "Unsupported modifier mask"},
    {XKB_ERROR_EXPECTED_ARRAY_ENTRY, "Expected array entry"},
    {XKB_ERROR_INVALID_NUMERIC_KEYSYM, "Invalid numeric keysym"},
    {XKB_ERROR_UNSUPPORTED_STATE_MODE_, "Unsupported state mode"},
    {XKB_WARNING_ILLEGAL_KEYCODE_ALIAS, "Illegal keycode alias"},
    {XKB_WARNING_UNRECOGNIZED_KEYSYM, "Unrecognized keysym"},
    {XKB_ERROR_EVENT_TYPE_MISMATCH_, "Event type mismatch"},
    {XKB_ERROR_UNDECLARED_VIRTUAL_MODIFIER, "Undeclared virtual modifier"},
    {XKB_ERROR_INSUFFICIENT_BUFFER_SIZE, "Insufficient buffer size"},
    {XKB_ERROR_UNSUPPORTED_KEY_ITERATOR_FLAGS_, "Unsupported key iterator flags"},
    {XKB_ERROR_WRONG_STATEMENT_TYPE, "Wrong statement type"},
    {XKB_ERROR_INVALID_PATH, "Invalid path"},
    {XKB_WARNING_UNSUPPORTED_GEOMETRY_SECTION, "Unsupported geometry section"},
    {XKB_WARNING_CANNOT_INFER_KEY_TYPE, "Cannot infer key type"},
    {XKB_WARNING_INVALID_ESCAPE_SEQUENCE, "Invalid escape sequence"},
    {XKB_WARNING_ILLEGAL_KEY_TYPE_PRESERVE_RESULT, "Illegal key type preserve result"},
    {XKB_ERROR_INVALID_INCLUDE_STATEMENT, "Invalid include statement"},
    {XKB_ERROR_INVALID_MODMAP_ENTRY, "Invalid modmap entry"},
    {XKB_ERROR_UNSUPPORTED_LAYOUT_OUT_OF_RANGE_MODE_, "Unsupported layout out of range mode"},
    {XKB_ERROR_UNKNOWN_STATEMENT, "Unknown statement"},
    {XKB_ERROR_UNSUPPORTED_LAYOUT_INDEX_, "Unsupported layout index"},
    {XKB_WARNING_CONFLICTING_KEY_TYPE_LEVEL_NAMES, "Conflicting key type level names"},
    {XKB_ERROR_INVALID_SET_DEFAULT_STATEMENT, "Invalid set default statement"},
    {XKB_WARNING_CONFLICTING_KEY_TYPE_MAP_ENTRY, "Conflicting key type map entry"},
    {XKB_ERROR_UNSUPPORTED_KEYMAP_FORMAT_, "Unsupported keymap format"},
    {XKB_ERROR_UNRECOGNIZED_RMLVO_VALUE, "Unrecognized rmlvo value"},
    {XKB_WARNING_UNDEFINED_KEY_TYPE, "Undefined key type"},
    {XKB_WARNING_DEPRECATED_KEYSYM, "Deprecated keysym"},
    {XKB_WARNING_DEPRECATED_KEYSYM_NAME, "Deprecated keysym name"},
    {XKB_WARNING_NON_BASE_GROUP_NAME, "Non base group name"},
    {XKB_ERROR_UNSUPPORTED_SHIFT_LEVEL, "Unsupported shift level"},
    {XKB_ERROR_INCLUDED_FILE_NOT_FOUND, "Included file not found"},
    {XKB_ERROR_UNKNOWN_OPERATOR, "Unknown operator"},
    {XKB_ERROR_OVERLAPPING_OVERLAY, "Overlapping overlay"},
    {XKB_WARNING_UNSUPPORTED_LEGACY_ACTION, "Unsupported legacy action"},
    {XKB_ERROR_LAYOUT_COUNT_LIMIT_EXCEEDED_, "Layout count limit exceeded"},
    {XKB_ERROR_UNSUPPORTED_A11Y_FLAGS_, "Unsupported a11y flags"},
    {XKB_WARNING_DUPLICATE_ENTRY, "Duplicate entry"},
    {XKB_ERROR_RECURSIVE_INCLUDE, "Recursive include"},
    {XKB_ERROR_UNEXPECTED_STATE_MODE_, "Unexpected state mode"},
    {XKB_WARNING_CONFLICTING_KEY_TYPE_DEFINITIONS, "Conflicting key type definitions"},
    {XKB_ERROR_OUT_OF_KEYMAP_RANGE_LAYOUT_, "Out of keymap range layout"},
    {XKB_ERROR_GLOBAL_DEFAULTS_WRONG_SCOPE, "Global defaults wrong scope"},
    {XKB_WARNING_MISSING_DEFAULT_SECTION, "Missing default section"},
    {XKB_ERROR_ABI_INVALID_STRUCT_SIZE_, "Abi invalid struct size"},
    {XKB_ERROR_INVALID_MODIFIER_MAP_MASK, "Invalid modifier map mask"},
    {XKB_WARNING_CONFLICTING_KEY_SYMBOL, "Conflicting key symbol"},
    {XKB_ERROR_INVALID_OPERATION, "Invalid operation"},
    {XKB_WARNING_NUMERIC_KEYSYM, "Numeric keysym"},
    {XKB_WARNING_EXTRA_SYMBOLS_IGNORED, "Extra symbols ignored"},
    {XKB_WARNING_CONFLICTING_KEY_NAME, "Conflicting key name"},
    {XKB_ERROR_INVALID_KEYCODE_, "Invalid keycode"},
    {XKB_ERROR_INVALID_FILE_ENCODING, "Invalid file encoding"},
    {XKB_ERROR_ALLOCATION_FAILURE_, "Allocation failure"},
    {XKB_ERROR_INVALID_ACTION_FIELD, "Invalid action field"},
    {XKB_ERROR_WRONG_FIELD_TYPE, "Wrong field type"},
    {XKB_ERROR_UNSUPPORTED_OVERLAY_INDEX, "Unsupported overlay index"},
    {XKB_ERROR_CANNOT_RESOLVE_RMLVO, "Cannot resolve rmlvo"},
    {XKB_WARNING_INVALID_UNICODE_ESCAPE_SEQUENCE, "Invalid unicode escape sequence"},
    {XKB_ERROR_UNSUPPORTED_EVENTS_FLAGS_, "Unsupported events flags"},
    {XKB_ERROR_INVALID_REAL_MODIFIER, "Invalid real modifier"},
    {XKB_ERROR_NO_VALID_DEFAULT_INCLUDE_PATH, "No valid default include path"},
    {XKB_ERROR_UNKNOWN_DEFAULT_FIELD, "Unknown default field"},
    {XKB_WARNING_UNKNOWN_CHAR_ESCAPE_SEQUENCE, "Unknown char escape sequence"},
    {XKB_ERROR_INVALID_INCLUDED_FILE, "Invalid included file"},
    {XKB_ERROR_INVALID_COMPOSE_LOCALE, "Invalid compose locale"},
    {XKB_ERROR_INVALID_COMPOSE_SYNTAX, "Invalid compose syntax"},
    {XKB_ERROR_INCOMPATIBLE_ACTIONS_AND_KEYSYMS_COUNT, "Incompatible actions and keysyms count"},
    {XKB_WARNING_MULTIPLE_GROUPS_AT_ONCE, "Multiple groups at once"},
    {XKB_WARNING_UNSUPPORTED_SYMBOLS_FIELD, "Unsupported symbols field"},
    {XKB_ERROR_INCOMPATIBLE_KEYMAP_TEXT_FORMAT, "Incompatible keymap text format"},
    {XKB_ERROR_UNSUPPORTED_MACHINE_FLAGS_, "Unsupported machine flags"},
    {XKB_ERROR_RULES_INVALID_LAYOUT_INDEX_PERCENT_EXPANSION, "Rules invalid layout index percent expansion"},
    {XKB_ERROR_INVALID_XKB_SYNTAX, "Invalid xkb syntax"},
    {XKB_WARNING_UNDEFINED_KEYCODE, "Undefined keycode"},
    {XKB_ERROR_INVALID_EXPRESSION_TYPE, "Invalid expression type"},
    {XKB_ERROR_INVALID_VALUE, "Invalid value"},
    {XKB_WARNING_CONFLICTING_MODMAP, "Conflicting modmap"},
    {XKB_ERROR_UNKNOWN_FIELD, "Unknown field"},
    {XKB_ERROR_KEYMAP_COMPILATION_FAILED, "Keymap compilation failed"},
    {XKB_ERROR_UNSUPPORTED_KEYMAP_SERIALIZATION_FLAGS_, "Unsupported keymap serialization flags"},
    {XKB_ERROR_UNKNOWN_ACTION_TYPE, "Unknown action type"},
    {XKB_ERROR_UNBALANCED_KEY_EVENT_STREAM, "Unbalanced key event stream"},
    {XKB_ERROR_ABI_FORWARD_COMPAT_, "Abi forward compat"},
    {XKB_WARNING_CONFLICTING_KEY_ACTION, "Conflicting key action"},
    {XKB_WARNING_CONFLICTING_KEY_TYPE_MERGING_GROUPS, "Conflicting key type merging groups"},
    {XKB_ERROR_UNSUPPORTED_MACHINE_BUILDER_FLAGS_, "Unsupported machine builder flags"},
    {XKB_ERROR_CONFLICTING_KEY_SYMBOLS_ENTRY, "Conflicting key symbols entry"},
    {XKB_WARNING_MISSING_SYMBOLS_GROUP_NAME_INDEX, "Missing symbols group name index"},
    {XKB_ERROR_ABI_BACKWARD_COMPAT_, "Abi backward compat"},
    {XKB_ERROR_UNKNOWN_SECTION_FLAG, "Unknown section flag"},
    {XKB_WARNING_CONFLICTING_KEY_FIELDS, "Conflicting key fields"},
    {XKB_ERROR_INVALID_IDENTIFIER, "Invalid identifier"},
    {XKB_WARNING_UNRESOLVED_KEYMAP_SYMBOL, "Unresolved keymap symbol"},
    {XKB_ERROR_INVALID_RULES_SYNTAX, "Invalid rules syntax"},
    {XKB_WARNING_UNDECLARED_MODIFIERS_IN_KEY_TYPE, "Undeclared modifiers in key type"}
};

size_t
xkb_message_get_all(const struct xkb_message_entry **messages)
{
    *messages = xkb_messages;
    return ARRAY_SIZE(xkb_messages);
}

const struct xkb_message_entry*
xkb_message_get(enum xkb_message_code code)
{
    if (code < _XKB_LOG_MESSAGE_MIN_CODE || code > _XKB_LOG_MESSAGE_MAX_CODE)
        return NULL;

    for (size_t idx = 0; idx < ARRAY_SIZE(xkb_messages); idx++) {
        if (xkb_messages[idx].code == code)
            return &xkb_messages[idx];
    }

    /* no matching message code found */
    return NULL;
}
