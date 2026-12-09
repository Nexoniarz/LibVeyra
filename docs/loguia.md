# Using LibVeyra from Loguia (or any C host)

Loguia is C and ships as one generated header; LibVeyra is C++20. They meet at `veyra_c.h`
(`engine/css/include/veyra/veyra_c.h`), a plain C interface over the engine:

1. Describe your widget tree with a `veyra_dom`: parent / siblings / first child, a tag (the widget
   kind: `button`, `panel`...), an id, the class list and `VEYRA_*` state bits (hover, active, focus,
   checked, disabled). Elements are your own pointers.
2. `veyra_new`, `veyra_add_stylesheet` (a `.css` file's text), `veyra_set_viewport`, `veyra_restyle(root)`.
3. Read what you draw from: `veyra_get_color(el, "background-color", &rgba)`, `veyra_get_number(el,
   "padding-top", &px)`, `veyra_get_text` / `veyra_is_keyword` for the rest.
4. For transitions and animations call `veyra_set_time(ms)` before each restyle and keep redrawing while
   `veyra_animating()` is 1.

`engine/css/tests/c_api_test.c` is a complete worked example (compiled as C99 with `-pedantic`).

What stays on Loguia's side: turning computed values into its own `lg_style` fields, the draw list, text
shaping and the window. What it gives up: `style/css.c`'s own parser and cascade (everything `css_api.h`
promises is `lg__css_apply` / `lg__css_enter`, which become a restyle plus reads as above). Link
`libveyra_css.a` with the C++ runtime; Loguia's single header can stay single by putting the adapter behind
a `LOGUIA_VEYRA` switch.
