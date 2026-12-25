# Resolved Wayland keyboard maps

The native compositor previously sent a small XKB source string with several
xkeyboard-config include directives. Each Wayland client compiled those
includes again through BasicOS's Linux ABI, even though the chosen layout was
already known at build time. The build now resolves exactly the same source
using libxkbcommon, checks all keycodes/layouts/levels and serialized semantics
in a context without include directories, and deduplicates identical lines
across the 24 supported layouts. The compositor reconstructs only the active
layout in a page-aligned, zeroed buffer and transfers its sealed, read-only
keymap fd with the normal wl_keyboard.keymap event.

`make verify-native` runs the real C reconstruction helper and parses all 24
outputs without XKB include directories. The guest test
`tests/wayland-keymap-guest.c` checks the actual protocol fd, maps its entire
range, computes a digest, and parses it with the installed Debian libxkbcommon.

Cloud QEMU TCG, same guest filesystem and real Debian client, US layout,
three independent fresh VM runs (milliseconds for XKB parse only):

| baseline include source | resolved keymap |
| ---: | ---: |
| 12471 | 11994 |
| 12598 | 11623 |
| 14738 | 11147 |

The median decreased from 12598 ms to 11623 ms (7.7%); all six clients exited
zero. The resolved wire map was 64756 bytes, FNV-1a-64
`98b0078f1bb52a53` in every run. This is a keyboard setup improvement, not a
claim about complete LXQt boot speed or the Chrome first-frame problem.
