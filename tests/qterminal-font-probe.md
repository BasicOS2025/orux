# Fixed-pitch terminal font default

QTerminal 2.1.0 reads `fontFamily` and `fontSize` through Qt's ordinary
QSettings paths (`qterminal.org/qterminal.ini`). The BasicOS session uses
`XDG_CONFIG_DIRS=/etc/xdg`, a separate user `XDG_CONFIG_HOME`, and
`QT_QPA_FONTDIR=/usr/share/fonts`. The real native Wayland Qt basic font
database previously had only sans faces exposed at that flat directory,
despite other fonts being nested under `truetype`. The terminal reported a
variable-width font, which causes wrong column alignment.

The image theme now exposes the actual signed Debian Liberation Mono
(or DejaVu Sans Mono) regular and bold files in the flat directory, adds
a monospace alias if none exists, and seeds the **system-wide default**
QTerminal font only if it does not already exist. It does not overwrite
a user's personal settings. It keeps the proper original Chrome icon,
other panels, and default application fonts unchanged.

## Real guest measurement

Compile `tests/qterminal-font-probe.cpp` against the matching signed
Debian Qt6 base development headers (6.8.2) and the actual guest Qt6
Widgets, Gui and Core shared objects. Stage the probe as
`/apps/qterminal-font-probe.elf` on separate throwaway BasicOS images;
use the old and new font stage respectively, plus the identical guest
libraries and Qt6 Wayland plugins. Boot the **same V148 native kernel**
in recovery mode. The probe uses the real Qt6 QApplication, QSettings,
QFontInfo and QFontMetrics over the native Wayland socket, and mirrors
QTerminal's font and legacy font setting selection.

```
run /apps/qterminal-font-probe.elf
run /apps/qterminal-font-probe.elf fixed
```

Actual QEMU 10.0.13 x86-64, 1536 MiB, one virtual CPU, December 25:

| Stage | Requested | Resolved | Fixed pitch | 10 i / W / digits widths |
|---|---|---|---:|---|
| Original | Monospace | DejaVu Sans | 0 | 40 / 160 / 100 |
| Updated | Liberation Mono | Liberation Mono | 1 | 90 / 90 / 90 |

Both actual probes exited zero and released all ten allocated socket
queues. The fixed test asserts the actual selected family and identical,
nonzero advances. The minimal probe image omitted optional keyboard and
locale data in both cases; full LXQt staging retains these separately.
A second theme staging pass preserved the fontconfig and QSettings
defaults byte-for-byte (one monospace alias). The additional two copied
Debian font files occupy about 628 kB. This tests real Qt font selection,
not a claim that the complete QTerminal graphical window was retested
with the new default.
