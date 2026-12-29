/*
 * For HPND-sell-variant:
 * Copyright 1992 by Oki Technosystems Laboratory, Inc.
 * Copyright 1992 by Fuji Xerox Co., Ltd.
 *
 * For MIT:
 * Copyright © 2013 Ran Benita <ran234@gmail.com>
 *
 * SPDX-License-Identifier: HPND-sell-variant AND MIT
 *
 * Author: Yasuhiro Kawai        Oki Technosystems Laboratory
 * Author: Kazunori Nishihara    Fuji Xerox
 */

#include "config.h"

#include <errno.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>

#include "xkbcommon/xkbcommon-keysyms.h"
#include "darray.h"
#include "messages-codes.h"
#include "utils.h"
#include "constants.h"
#include "table.h"
#include "scanner-utils.h"
#include "paths.h"
#include "utf8.h"
#include "parser.h"
#include "keysym.h"

/*
 * Grammar adapted from libX11/modules/im/ximcp/imLcPrs.c.
 * See also the XCompose(5) manpage.
 *
 * FILE          ::= { [PRODUCTION] [COMMENT] "\n" | INCLUDE }
 * INCLUDE       ::= "include" '"' INCLUDE_STRING '"'
 * PRODUCTION    ::= LHS ":" RHS [ COMMENT ]
 * COMMENT       ::= "#" {<any character except null or newline>}
 * LHS           ::= EVENT { EVENT }
 * EVENT         ::= [MODIFIER_LIST] "<" keysym ">"
 * MODIFIER_LIST ::= (["!"] {MODIFIER} ) | "None"
 * MODIFIER      ::= ["~"] MODIFIER_NAME
 * MODIFIER_NAME ::= ("Ctrl"|"Lock"|"Caps"|"Shift"|"Alt"|"Meta")
 * RHS           ::= ( STRING | keysym | STRING keysym )
 * STRING        ::= '"' { CHAR } '"'
 * CHAR          ::= GRAPHIC_CHAR | ESCAPED_CHAR
 * GRAPHIC_CHAR  ::= locale (codeset) dependent code
 * ESCAPED_CHAR  ::= ('\\' | '\"' | OCTAL | HEX )
 * OCTAL         ::= '\' OCTAL_CHAR [OCTAL_CHAR [OCTAL_CHAR]]
 * OCTAL_CHAR    ::= (0|1|2|3|4|5|6|7)
 * HEX           ::= '\' (x|X) HEX_CHAR [HEX_CHAR]]
 * HEX_CHAR      ::= (0|1|2|3|4|5|6|7|8|9|A|B|C|D|E|F|a|b|c|d|e|f)
 *
 * INCLUDE_STRING is a filesystem path, with the following %-expansions:
 *     %% - '%'.
 *     %H - The user's home directory (the $HOME environment variable).
 *     %L - The name of the locale specific Compose file (e.g.,
 *          "/usr/share/X11/locale/<localename>/Compose").
 *     %S - The name of the system directory for Compose files (e.g.,
 *          "/usr/share/X11/locale").
 */

enum rules_token {
    TOK_END_OF_FILE = 0,
    TOK_END_OF_LINE,
    TOK_INCLUDE,
    TOK_INCLUDE_STRING,
    TOK_LHS_KEYSYM,
    TOK_COLON,
    TOK_BANG,
    TOK_TILDE,
    TOK_STRING,
    TOK_IDENT,
    TOK_ERROR
};

/* Values returned with some tokens, like yylval. */
union lvalue {
    struct {
        /* Still \0-terminated. */
        const char *str;
        size_t len;
    } string;
};

static enum rules_token
lex(struct scanner *s, union lvalue *val)
{
skip_more_whitespace_and_comments:
    /* Skip spaces. */
    while (is_space(scanner_peek(s)))
        if (scanner_next(s) == '\n')
            return TOK_END_OF_LINE;

    /* Skip comments. */
    if (scanner_chr(s, '#')) {
        scanner_skip_to_eol(s);
        goto skip_more_whitespace_and_comments;
    }

    /* See if we're done. */
    if (scanner_eof(s)) return TOK_END_OF_FILE;

    /* New token. */
    s->token_pos = s->pos;
    s->buf_pos = 0;

    /* LHS Keysym. */
    if (scanner_chr(s, '<')) {
        while (scanner_peek(s) != '>' && !scanner_eol(s) && !scanner_eof(s))
            scanner_buf_append(s, scanner_next(s));
        if (!scanner_chr(s, '>')) {
            scanner_err(s, XKB_ERROR_INVALID_COMPOSE_SYNTAX,
                        "unterminated keysym literal");
            return TOK_ERROR;
        }
        if (!scanner_buf_append(s, '\0')) {
            scanner_err(s, XKB_ERROR_INVALID_COMPOSE_SYNTAX,
                        "keysym literal is too long");
            return TOK_ERROR;
        }
        val->string.str = s->buf;
        val->string.len = s->buf_pos;
        return TOK_LHS_KEYSYM;
    }

    /* Colon. */
    if (scanner_chr(s, ':'))
        return TOK_COLON;
    if (scanner_chr(s, '!'))
        return TOK_BANG;
    if (scanner_chr(s, '~'))
        return TOK_TILDE;

    /* String literal. */
    if (scanner_chr(s, '\"')) {
        while (!scanner_eof(s) && !scanner_eol(s) && scanner_peek(s) != '\"') {
            if (scanner_chr(s, '\\')) {
                uint8_t o;
                size_t start_pos = s->pos;
                if (scanner_chr(s, '\\')) {
                    scanner_buf_append(s, '\\');
                }
                else if (scanner_chr(s, '"')) {
                    scanner_buf_append(s, '"');
                }
                else if (scanner_chr(s, 'x') || scanner_chr(s, 'X')) {
                    if (scanner_hex(s, &o) && is_valid_char((uint32_t) o)) {
                        scanner_buf_append(s, (char) o);
                    } else {
                        scanner_warn(s, XKB_WARNING_INVALID_ESCAPE_SEQUENCE,
                                     "illegal hexadecimal escape sequence "
                                     "\"%.*s\" in string literal",
                                     (int) (s->pos - start_pos + 1),
                                     &s->s[start_pos - 1]);
                    }
                }
                else if (scanner_oct(s, &o) && is_valid_char((uint32_t) o)) {
                    scanner_buf_append(s, (char) o);
                }
                else if (s->pos > start_pos) {
                    scanner_warn(s, XKB_WARNING_INVALID_ESCAPE_SEQUENCE,
                                 "illegal octal escape sequence \"%.*s\" "
                                 "in string literal",
                                 (int) (s->pos - start_pos + 1),
                                 &s->s[start_pos - 1]);
                    /* Ignore. */
                }
                else {
                    scanner_warn(s, XKB_WARNING_UNKNOWN_CHAR_ESCAPE_SEQUENCE,
                                 "unknown escape sequence \"\\%c\" "
                                 "in string literal",
                                 scanner_peek(s));
                    /* Ignore. */
                }
            } else {
                scanner_buf_append(s, scanner_next(s));
            }
        }
        if (!scanner_chr(s, '\"')) {
            scanner_err(s, XKB_ERROR_INVALID_COMPOSE_SYNTAX,
                        "unterminated string literal");
            return TOK_ERROR;
        }
        if (!scanner_buf_append(s, '\0')) {
            scanner_err(s, XKB_ERROR_INVALID_COMPOSE_SYNTAX,
                        "string literal is too long");
            return TOK_ERROR;
        }
        if (!is_valid_utf8(s->buf, s->buf_pos - 1)) {
            scanner_err(s, XKB_ERROR_INVALID_FILE_ENCODING,
                        "string literal is not a valid UTF-8 string");
            return TOK_ERROR;
        }
        val->string.str = s->buf;
        val->string.len = s->buf_pos;
        return TOK_STRING;
    }

    /* Identifier or include. */
    if (is_alpha(scanner_peek(s)) || scanner_peek(s) == '_') {
        s->buf_pos = 0;
        while (is_alnum(scanner_peek(s)) || scanner_peek(s) == '_')
            scanner_buf_append(s, scanner_next(s));
        if (!scanner_buf_append(s, '\0')) {
            scanner_err(s, XKB_ERROR_INVALID_COMPOSE_SYNTAX,
                        "identifier is too long");
            return TOK_ERROR;
        }

        if (streq(s->buf, "include"))
            return TOK_INCLUDE;

        val->string.str = s->buf;
        val->string.len = s->buf_pos;
        return TOK_IDENT;
    }

    scanner_err(s, XKB_ERROR_INVALID_COMPOSE_SYNTAX,
                "unrecognized token");
    /* Discard rest of line. */
    scanner_skip_to_eol(s);
    return TOK_ERROR;
}

static enum rules_token
lex_include_string(struct scanner *s, struct xkb_compose_table *table,
                   union lvalue *val_out)
{
    while (is_space(scanner_peek(s)))
        if (scanner_next(s) == '\n')
            return TOK_END_OF_LINE;

    s->token_pos = s->pos;
    s->buf_pos = 0;

    if (!scanner_chr(s, '\"')) {
        scanner_err(s, XKB_ERROR_INVALID_COMPOSE_SYNTAX,
                    "include statement must be followed by a path");
        return TOK_ERROR;
    }

    while (!scanner_eof(s) && !scanner_eol(s) && scanner_peek(s) != '\"') {
        if (scanner_chr(s, '%')) {
            if (scanner_chr(s, '%')) {
                scanner_buf_append(s, '%');
            }
            else if (scanner_chr(s, 'H')) {
                const char *home = xkb_context_getenv(table->ctx, "HOME");
                if (!home) {
                    scanner_err(s, XKB_LOG_MESSAGE_NO_ID,
                                "%%H was used in an include statement, "
                                "but the HOME environment variable is not set");
                    return TOK_ERROR;
                }
                if (!scanner_buf_appends(s, home)) {
                    scanner_err(s, XKB_LOG_MESSAGE_NO_ID,
                                "include path after expanding %%H is too long");
                    return TOK_ERROR;
                }
            }
            else if (scanner_chr(s, 'L')) {
                char *path = get_locale_compose_file_path(table->ctx, table->locale);
                if (!path) {
                    scanner_err(s, XKB_ERROR_INVALID_COMPOSE_LOCALE,
                                "failed to expand %%L to the locale Compose file");
                    return TOK_ERROR;
                }
                if (!scanner_buf_appends(s, path)) {
                    free(path);
                    scanner_err(s, XKB_LOG_MESSAGE_NO_ID,
                                "include path after expanding %%L is too long");
                    return TOK_ERROR;
                }
                free(path);
            }
            else if (scanner_chr(s, 'S')) {
                const char *xlocaledir = get_xlocaledir_path(table->ctx);
                if (!scanner_buf_appends(s, xlocaledir)) {
                    scanner_err(s, XKB_LOG_MESSAGE_NO_ID,
                                "include path after expanding %%S is too long");
                    return TOK_ERROR;
                }
            }
            else {
                scanner_err(s, XKB_ERROR_INVALID_COMPOSE_SYNTAX,
                            "unknown %% format (%c) in include statement", scanner_peek(s));
                return TOK_ERROR;
            }
        } else {
            scanner_buf_append(s, scanner_next(s));
        }
    }
    if (!scanner_chr(s, '\"')) {
        scanner_err(s, XKB_ERROR_INVALID_COMPOSE_SYNTAX,
                    "unterminated include statement");
        return TOK_ERROR;
    }
    if (!scanner_buf_append(s, '\0')) {
        scanner_err(s, XKB_LOG_MESSAGE_NO_ID,
                    "include path is too long");
        return TOK_ERROR;
    }
    val_out->string.str = s->buf;
    val_out->string.len = s->buf_pos;
    return TOK_INCLUDE_STRING;
}

struct production {
    xkb_keysym_t lhs[COMPOSE_MAX_LHS_LEN];
    unsigned int len;
    xkb_keysym_t keysym;
    char string[XKB_COMPOSE_MAX_STRING_SIZE];
    /* At least one of these is true. */
    bool has_keysym;
    bool has_string;

    /* The matching is as follows: (active_mods & modmask) == mods. */
    xkb_mod_mask_t modmask;
    xkb_mod_mask_t mods;
};

/*
 * Index of the nodes created while parsing, keyed by the offset of the
 * parent (prefix) node and the keysym.  It allows finding the node for a
 * sequence element in constant time, instead of walking the lokid/hikid
 * chain, whose length depends on the order of the input and can make
 * parsing quadratic (e.g. sequences sorted by keysym).
 *
 * While parsing, the nodes of each level are simply chained through
 * hikid (lokid is unused).  Once parsing is finished, each level is
 * sorted and relinked as a balanced binary search tree, which is the
 * shape expected by the compose state and the table iterator.
 */
struct compose_index_entry {
    uint32_t parent;
    xkb_keysym_t keysym;
    uint32_t offset;
    bool used;
    bool deleted;
};

struct compose_index {
    struct compose_index_entry *entries;
    size_t capacity;
    size_t count;
    size_t deleted;
};

static uint32_t
compose_index_hash(uint32_t parent, xkb_keysym_t keysym)
{
    uint32_t hash = parent * 2654435761u ^ (uint32_t) keysym * 2246822519u;
    hash ^= hash >> 15;
    hash *= 3266489917u;
    hash ^= hash >> 13;
    return hash;
}

static void
compose_index_grow(struct compose_index *index)
{
    const size_t new_capacity = index->capacity ? index->capacity * 2 : 1024;
    struct compose_index_entry *entries =
        calloc(new_capacity, sizeof(*entries));
    if (!entries)
        abort();
    for (size_t i = 0; i < index->capacity; i++) {
        const struct compose_index_entry *entry = &index->entries[i];
        if (!entry->used || entry->deleted)
            continue;
        size_t pos = compose_index_hash(entry->parent, entry->keysym) &
                     (new_capacity - 1);
        while (entries[pos].used)
            pos = (pos + 1) & (new_capacity - 1);
        entries[pos] = *entry;
    }
    free(index->entries);
    index->entries = entries;
    index->capacity = new_capacity;
    index->deleted = 0;
}

static uint32_t
compose_index_lookup(const struct compose_index *index, uint32_t parent,
                     xkb_keysym_t keysym)
{
    if (!index->capacity)
        return 0;
    size_t pos = compose_index_hash(parent, keysym) & (index->capacity - 1);
    while (index->entries[pos].used) {
        const struct compose_index_entry *entry = &index->entries[pos];
        if (!entry->deleted && entry->parent == parent &&
            entry->keysym == keysym)
            return entry->offset;
        pos = (pos + 1) & (index->capacity - 1);
    }
    return 0;
}

static void
compose_index_insert(struct compose_index *index, uint32_t parent,
                     xkb_keysym_t keysym, uint32_t offset)
{
    if ((index->count + index->deleted + 1) * 10 >= index->capacity * 7)
        compose_index_grow(index);
    size_t pos = compose_index_hash(parent, keysym) & (index->capacity - 1);
    size_t first_deleted = SIZE_MAX;
    while (index->entries[pos].used) {
        struct compose_index_entry *entry = &index->entries[pos];
        if (entry->deleted && first_deleted == SIZE_MAX)
            first_deleted = pos;
        pos = (pos + 1) & (index->capacity - 1);
    }
    if (first_deleted != SIZE_MAX) {
        pos = first_deleted;
        index->deleted--;
    }
    index->entries[pos] = (struct compose_index_entry) {
        .parent = parent,
        .keysym = keysym,
        .offset = offset,
        .used = true,
        .deleted = false,
    };
    index->count++;
}

static void
compose_index_remove(struct compose_index *index, uint32_t parent,
                     xkb_keysym_t keysym)
{
    if (!index->capacity)
        return;
    size_t pos = compose_index_hash(parent, keysym) & (index->capacity - 1);
    while (index->entries[pos].used) {
        struct compose_index_entry *entry = &index->entries[pos];
        if (!entry->deleted && entry->parent == parent &&
            entry->keysym == keysym) {
            entry->deleted = true;
            index->count--;
            index->deleted++;
            return;
        }
        pos = (pos + 1) & (index->capacity - 1);
    }
}

/* Remove a discarded subtree from the index.  Each node is discarded at
 * most once, so the total cost over the whole parse is linear. */
static void
compose_index_discard(struct compose_index *index,
                      struct xkb_compose_table *table,
                      uint32_t parent, uint32_t offset)
{
    struct pending {
        uint32_t parent;
        uint32_t offset;
    };
    darray(struct pending) stack = darray_new();
    darray_append(stack, ((struct pending) { parent, offset }));
    while (!darray_empty(stack)) {
        const struct pending current =
            darray_item(stack, darray_size(stack) - 1);
        darray_remove_last(stack);
        for (uint32_t curr = current.offset; curr != 0;) {
            const struct compose_node *node =
                &darray_item(table->nodes, curr);
            const uint32_t next = node->hikid;
            compose_index_remove(index, current.parent, node->keysym);
            if (!node->is_leaf && node->internal.eqkid != 0)
                darray_append(stack,
                              ((struct pending) { curr,
                                                  node->internal.eqkid }));
            curr = next;
        }
    }
    darray_free(stack);
}

struct compose_level_entry {
    xkb_keysym_t keysym;
    uint32_t offset;
};

static int
compose_level_entry_cmp(const void *a, const void *b)
{
    const struct compose_level_entry *ea = a;
    const struct compose_level_entry *eb = b;
    if (ea->keysym < eb->keysym)
        return -1;
    if (ea->keysym > eb->keysym)
        return 1;
    return 0;
}

static uint32_t
compose_rebalance_level(struct xkb_compose_table *table,
                        const struct compose_level_entry *entries,
                        size_t lo, size_t hi)
{
    if (lo >= hi)
        return 0;
    const size_t mid = lo + (hi - lo) / 2;
    const uint32_t offset = entries[mid].offset;
    struct compose_node *node = &darray_item(table->nodes, offset);
    node->lokid = compose_rebalance_level(table, entries, lo, mid);
    node = &darray_item(table->nodes, offset);
    node->hikid = compose_rebalance_level(table, entries, mid + 1, hi);
    return offset;
}

/* Sort each level of the tree and relink it as a balanced binary search
 * tree.  Returns the new root offset of the level. */
static uint32_t
compose_rebalance(struct xkb_compose_table *table, uint32_t offset)
{
    if (offset == 0)
        return 0;
    darray(struct compose_level_entry) entries = darray_new();
    for (uint32_t curr = offset; curr != 0;) {
        const struct compose_node *node = &darray_item(table->nodes, curr);
        darray_append(entries,
                      ((struct compose_level_entry) { node->keysym, curr }));
        curr = node->hikid;
    }
    qsort(darray_items(entries), darray_size(entries),
          sizeof(struct compose_level_entry), compose_level_entry_cmp);
    /* Rebalance the eqkid levels first; they are independent subtrees. */
    for (size_t i = 0; i < darray_size(entries); i++) {
        struct compose_node *node =
            &darray_item(table->nodes, darray_item(entries, i).offset);
        if (!node->is_leaf && node->internal.eqkid != 0)
            node->internal.eqkid =
                compose_rebalance(table, node->internal.eqkid);
    }
    const uint32_t root = compose_rebalance_level(
        table, darray_items(entries), 0, darray_size(entries));
    darray_free(entries);
    return root;
}

static void
add_production(struct xkb_compose_table *table, struct scanner *s,
               struct compose_index *index,
               const struct production *production)
{
    uint32_t parent = 0;

    /* Warn before potentially going over the limit, discard silently after. */
    if (darray_size(table->nodes) + production->len + COMPOSE_MAX_LHS_LEN >
        MAX_COMPOSE_NODES)
        scanner_warn(s, XKB_LOG_MESSAGE_NO_ID,
                     "too many sequences for one Compose file; "
                     "will ignore further lines");
    if (darray_size(table->nodes) + production->len >= MAX_COMPOSE_NODES)
        return;

    for (unsigned int lhs_pos = 0; lhs_pos < production->len; lhs_pos++) {
        const xkb_keysym_t keysym = production->lhs[lhs_pos];
        const bool last = lhs_pos + 1 == production->len;
        uint32_t curr = compose_index_lookup(index, parent, keysym);

        if (curr == 0) {
            struct compose_node new = {
                .keysym = keysym,
                .lokid = 0,
                .hikid = 0,
                .internal = {
                    .eqkid = 0,
                    .is_leaf = false,
                },
            };
            curr = darray_size(table->nodes);
            darray_append(table->nodes, new);
            /* Chain the new node at the head of its level; the level is
             * sorted and balanced once parsing is finished. */
            struct compose_node *node = &darray_item(table->nodes, curr);
            if (parent == 0) {
                node->hikid = table->root;
                table->root = curr;
            } else {
                struct compose_node *parent_node =
                    &darray_item(table->nodes, parent);
                node->hikid = parent_node->internal.eqkid;
                parent_node->internal.eqkid = curr;
            }
            compose_index_insert(index, parent, keysym, curr);
        }

        struct compose_node *node = &darray_item(table->nodes, curr);

        if (!last) {
            if (node->is_leaf) {
                scanner_warn(s, XKB_LOG_MESSAGE_NO_ID,
                             "a sequence already exists which is a prefix of "
                             "this sequence; overriding");
                node->internal.eqkid = 0;
                node->internal.is_leaf = false;
            }
            parent = curr;
            continue;
        }

        if (node->is_leaf) {
            bool same_string =
                (node->leaf.utf8 == 0 && !production->has_string) ||
                (
                    node->leaf.utf8 != 0 && production->has_string &&
                    streq(&darray_item(table->utf8, node->leaf.utf8),
                          production->string)
                );
            bool same_keysym =
                (node->leaf.keysym == XKB_KEY_NoSymbol && !production->has_keysym) ||
                (
                    node->leaf.keysym != XKB_KEY_NoSymbol && production->has_keysym &&
                    node->leaf.keysym == production->keysym
                );
            if (same_string && same_keysym) {
                scanner_warn(s, XKB_LOG_MESSAGE_NO_ID,
                             "this compose sequence is a duplicate of another; "
                             "skipping line");
                return;
            } else {
                scanner_warn(s, XKB_LOG_MESSAGE_NO_ID,
                             "this compose sequence already exists; overriding");
            }
        } else if (node->internal.eqkid != 0) {
            scanner_warn(s, XKB_LOG_MESSAGE_NO_ID,
                         "this compose sequence is a prefix of another; "
                         "overriding");
            compose_index_discard(index, table, curr,
                                  node->internal.eqkid);
            node = &darray_item(table->nodes, curr);
            node->internal.eqkid = 0;
        }

        /* NOTE: If there was a previous entry, its string may *not* be
         * reused in the UTF8 table and the corresponding memory is then
         * wasted! */
        if (production->has_string) {
            const size_t len = strlen(production->string);
            if (node->is_leaf && node->leaf.utf8 &&
                len <= strlen(&darray_item(table->utf8, node->leaf.utf8))) {
                /* There is a previous entry with an overwritable string */
                memcpy(&darray_item(table->utf8, node->leaf.utf8),
                       production->string, len + 1);
            } else {
                /* Cannot reuse string: allocate new one */
                node->leaf.utf8 = darray_size(table->utf8);
                darray_append_items(table->utf8, production->string,
                                    (darray_size_t)strlen(production->string) + 1);
                node = &darray_item(table->nodes, curr);
            }
        } else {
            /* Ensure we reset possible previous entry */
            node->leaf.utf8 = 0;
        }

        if (production->has_keysym) {
            node->leaf.keysym = production->keysym;
        } else {
            /* Ensure we reset possible previous entry */
            node->leaf.keysym = XKB_KEY_NoSymbol;
        }

        node->is_leaf = true;
        return;
    }
}

/* Should match resolve_modifier(). */
#define ALL_MODS_MASK ((1u << 0) | (1u << 1) | (1u << 2) | (1u << 3))

static xkb_mod_index_t
resolve_modifier(const char *name)
{
    static const struct {
        const char *name;
        xkb_mod_index_t mod;
    } mods[] = {
        { "Shift", 0 },
        { "Ctrl", 2 },
        { "Alt", 3 },
        { "Meta", 3 },
        { "Lock", 1 },
        { "Caps", 1 },
    };

    for (unsigned int i = 0; i < ARRAY_SIZE(mods); i++)
        if (streq(name, mods[i].name))
            return mods[i].mod;

    return XKB_MOD_INVALID;
}

/* Parse a string literal ("...") and return the corresponding unescaped string,
 * or NULL if it fails.
 * This is aimed only for testing (un)escaping characters. */
char *
parse_string_literal(struct xkb_context *ctx, const char *string)
{
    struct scanner s;
    union lvalue val;
    scanner_init(&s, ctx, string, strlen(string), "(unnamed)", NULL);
    if (lex(&s, &val) == TOK_STRING) {
        return strdup(val.string.str);
    } else {
        fprintf(stderr, "ERROR: %s\n", s.s);
        return NULL;
    }
}

static bool
parse(struct xkb_compose_table *table, struct scanner *s,
      struct compose_index *index, unsigned int include_depth);

static bool
do_include(struct xkb_compose_table *table, struct scanner *s,
           struct compose_index *index, const char *path,
           unsigned int include_depth)
{
    FILE *file;
    bool ok;
    char *string;
    size_t size;
    struct scanner new_s;

    if (include_depth >= COMPOSE_MAX_INCLUDE_DEPTH) {
        scanner_err(s, XKB_LOG_MESSAGE_NO_ID,
                    "maximum include depth (%u) exceeded; maybe there is an include loop?",
                    COMPOSE_MAX_INCLUDE_DEPTH);
        return false;
    }

    file = fopen(path, "rb");
    if (!file) {
        scanner_err(s, XKB_LOG_MESSAGE_NO_ID,
                    "failed to open included Compose file \"%s\": %s",
                    path, strerror(errno));
        return false;
    }

    ok = map_file(file, &string, &size);
    if (!ok) {
        scanner_err(s, XKB_LOG_MESSAGE_NO_ID,
                    "failed to read included Compose file \"%s\": %s",
                    path, strerror(errno));
        goto err_file;
    }

    scanner_init(&new_s, table->ctx, string, size, path, s->priv);

    ok = parse(table, &new_s, index, include_depth + 1);
    if (!ok)
        goto err_unmap;

err_unmap:
    unmap_file(string, size);
err_file:
    fclose(file);
    return ok;
}

// NOLINTBEGIN(readability-trivial-switch)
static bool
parse(struct xkb_compose_table *table, struct scanner *s,
      struct compose_index *index, unsigned int include_depth)
{
    enum rules_token tok;
    union lvalue val;
    xkb_keysym_t keysym;
    struct production production;
    enum { MAX_ERRORS = 10 };
    int num_errors = 0;

    /* Basic detection of wrong character encoding.
       The first character relevant to the grammar must be ASCII:
       whitespace, include, modifier list, keysym, comment */
    if (!scanner_check_supported_char_encoding(s)) {
        scanner_err(s, XKB_ERROR_INVALID_FILE_ENCODING,
                    "This could be a file encoding issue. "
                    "Supported file encodings are ASCII and UTF-8.");
        goto fail;
    }

initial:
    production.len = 0;
    production.has_keysym = false;
    production.has_string = false;
    production.mods = 0;
    production.modmask = 0;

    /* fallthrough */

initial_eol:
    switch (tok = lex(s, &val)) {
    case TOK_END_OF_LINE:
        goto initial_eol;
    case TOK_END_OF_FILE:
        goto finished;
    case TOK_INCLUDE:
        goto include;
    default:
        goto lhs_tok;
    }

include:
    switch (tok = lex_include_string(s, table, &val)) {
    case TOK_INCLUDE_STRING:
        goto include_eol;
    default:
        goto unexpected;
    }

include_eol:
    switch (tok = lex(s, &val)) {
    case TOK_END_OF_LINE:
        if (!do_include(table, s, index, val.string.str, include_depth))
            goto fail;
        goto initial;
    default:
        goto unexpected;
    }

lhs:
    tok = lex(s, &val);
lhs_tok:
    switch (tok) {
    case TOK_COLON:
        if (production.len <= 0) {
            scanner_warn(s, XKB_LOG_MESSAGE_NO_ID,
                         "expected at least one keysym on left-hand side; "
                         "skipping line");
            goto skip;
        }
        goto rhs;
    case TOK_IDENT:
        if (streq(val.string.str, "None")) {
            production.mods = 0;
            production.modmask = ALL_MODS_MASK;
            goto lhs_keysym;
        }
        goto lhs_mod_list_tok;
    case TOK_TILDE:
        goto lhs_mod_list_tok;
    case TOK_BANG:
        production.modmask = ALL_MODS_MASK;
        goto lhs_mod_list;
    default:
        goto lhs_keysym_tok;
    }

lhs_keysym:
    tok = lex(s, &val);
lhs_keysym_tok:
    switch (tok) {
    case TOK_LHS_KEYSYM:
        keysym = xkb_keysym_from_name(val.string.str, XKB_KEYSYM_NO_FLAGS);
        if (keysym == XKB_KEY_NoSymbol) {
            scanner_err(s, XKB_LOG_MESSAGE_NO_ID,
                        "unrecognized keysym \"%s\" on left-hand side",
                        val.string.str);
            goto error;
        }
        check_deprecated_keysyms(scanner_warn, s, s->ctx,
                                 keysym, val.string.str, val.string.str, "%s", "");
        if (production.len + 1 > COMPOSE_MAX_LHS_LEN) {
            scanner_warn(s, XKB_ERROR_INVALID_COMPOSE_SYNTAX,
                         "too many keysyms (%u) on left-hand side; skipping line",
                         COMPOSE_MAX_LHS_LEN + 1);
            goto skip;
        }
        production.lhs[production.len++] = keysym;
        production.mods = 0;
        production.modmask = 0;
        goto lhs;
    default:
        goto unexpected;
    }

lhs_mod_list:
    tok = lex(s, &val);
lhs_mod_list_tok: {
        bool tilde = false;
        xkb_mod_index_t mod;

        if (tok != TOK_TILDE && tok != TOK_IDENT)
            goto lhs_keysym_tok;

        if (tok == TOK_TILDE) {
            tilde = true;
            tok = lex(s, &val);
        }

        if (tok != TOK_IDENT)
            goto unexpected;

        mod = resolve_modifier(val.string.str);
        if (mod == XKB_MOD_INVALID) {
            scanner_err(s, XKB_ERROR_INVALID_COMPOSE_SYNTAX,
                        "unrecognized modifier \"%s\"",
                        val.string.str);
            goto error;
        }

        production.modmask |= UINT32_C(1) << mod;
        if (tilde)
            production.mods &= ~(UINT32_C(1) << mod);
        else
            production.mods |= UINT32_C(1) << mod;

        goto lhs_mod_list;
    }

rhs:
    switch (tok = lex(s, &val)) {
    case TOK_STRING:
        if (production.has_string) {
            scanner_warn(s, XKB_LOG_MESSAGE_NO_ID,
                         "right-hand side can have at most one string; "
                         "skipping line");
            goto skip;
        }
        if (val.string.len <= 0) {
            scanner_warn(s, XKB_LOG_MESSAGE_NO_ID,
                         "right-hand side string must not be empty; "
                         "skipping line");
            goto skip;
        }
        if (val.string.len > sizeof(production.string)) {
            scanner_warn(s, XKB_LOG_MESSAGE_NO_ID,
                         "right-hand side string is too long: "
                         "expected max: %zu, got: %zu; skipping line",
                         sizeof(production.string) - 1,
                         val.string.len - 1);
            goto skip;
        }
        memcpy(production.string, val.string.str, val.string.len);
        production.has_string = true;
        goto rhs;
    case TOK_IDENT:
        keysym = xkb_keysym_from_name(val.string.str, XKB_KEYSYM_NO_FLAGS);
        if (keysym == XKB_KEY_NoSymbol) {
            scanner_err(s, XKB_LOG_MESSAGE_NO_ID,
                        "unrecognized keysym \"%s\" on right-hand side",
                        val.string.str);
            goto error;
        }
        check_deprecated_keysyms(scanner_warn, s, s->ctx,
                                 keysym, val.string.str, val.string.str, "%s", "");
        if (production.has_keysym) {
            scanner_warn(s, XKB_ERROR_INVALID_COMPOSE_SYNTAX,
                         "right-hand side can have at most one keysym; "
                         "skipping line");
            goto skip;
        }
        production.keysym = keysym;
        production.has_keysym = true;
        /* fallthrough */
    case TOK_END_OF_LINE:
        if (!production.has_string && !production.has_keysym) {
            scanner_warn(s, XKB_ERROR_INVALID_COMPOSE_SYNTAX,
                         "right-hand side must have at least one of string "
                         "or keysym; skipping line");
            goto skip;
        }
        add_production(table, s, index, &production);
        goto initial;
    default:
        goto unexpected;
    }

unexpected:
    if (tok != TOK_ERROR)
        scanner_err(s, XKB_ERROR_INVALID_COMPOSE_SYNTAX,
                    "unexpected token");
error:
    num_errors++;
    if (num_errors <= MAX_ERRORS)
        goto skip;

    scanner_err(s, XKB_LOG_MESSAGE_NO_ID,
                "too many errors");
    goto fail;

fail:
    scanner_err(s, XKB_LOG_MESSAGE_NO_ID,
                "failed to parse file");
    return false;

skip:
    while (tok != TOK_END_OF_LINE && tok != TOK_END_OF_FILE)
        tok = lex(s, &val);
    goto initial;

finished:
    return true;
}
// NOLINTEND(readability-trivial-switch)

bool
parse_string(struct xkb_compose_table *table, const char *string, size_t len,
             const char *file_name)
{
    struct scanner s;
    struct compose_index index = { 0 };
    scanner_init(&s, table->ctx, string, len, file_name, NULL);
    const bool ok = parse(table, &s, &index, 0);
    free(index.entries);
    if (!ok)
        return false;
    table->root = compose_rebalance(table, table->root);
    /* Maybe the allocator can use the excess space. */
    darray_shrink(table->nodes);
    darray_shrink(table->utf8);
    return true;
}

bool
parse_file(struct xkb_compose_table *table, FILE *file, const char *file_name)
{
    bool ok;
    char *string;
    size_t size;

    ok = map_file(file, &string, &size);
    if (!ok) {
        log_err(table->ctx, XKB_LOG_MESSAGE_NO_ID,
                "Couldn't read Compose file %s: %s\n",
                file_name, strerror(errno));
        return false;
    }

    ok = parse_string(table, string, size, file_name);
    unmap_file(string, size);
    return ok;
}
