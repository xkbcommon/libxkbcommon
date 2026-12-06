Fixed a use-after-free when the reference counter of an object *wraps around:*
a release could free an object that was still referenced.
The counters of `xkb_context`, `xkb_keymap`, `xkb_rmlvo_builder`, `xkb_state`,
`xkb_compose_table`, `xkb_compose_state` and of all `rxkb_*` objects are now
*saturating*: once one reaches its maximum, `*_ref()` and `*_unref()` leave it
unchanged, so the object is never freed (a bounded leak) and the error
[XKB-006](@ref XKB-006) is logged once.

Note that it is very unlikely, because it requires billions of references to
a single object.
