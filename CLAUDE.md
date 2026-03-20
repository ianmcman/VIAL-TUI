# CLAUDE.md

This file provides guidance to Claude Code (claude.ai/code) when working with code in this repository.

## Build

```sh
gcc -o kb-macro kb-macro.c -lhidapi-hidraw -lncurses
```

Dependencies: `hidapi` (hidraw backend) and `ncurses`. On Arch/CachyOS: `pacman -S hidapi ncurses`.

There is no Makefile — build directly with the command above. The compiled binary `kb-macro` is gitignored.

## Architecture

The entire application is a single file: `kb-macro.c`. There is also `kb-macro.py.bak`, the original Python/Textual prototype that was rewritten in C; it is kept for reference but is not built or used.

### Layers

**HID/Protocol layer** — communicates with the keyboard over USB HID using the VIA protocol (usage page `0xFF60`, usage `0x61`). Key functions: `via_open`, `via_cmd`. Macro read/write uses `CMD_MACRO_GET/SET` (0x0E/0x0F). Keymap read/write uses `CMD_KMAP_GET` (0x12) and `CMD_KC_SET` (0x05). Encoder (rotary knob) read/write uses VIAL extension commands (`VIAL_PREFIX=0xFE`, `VIAL_GET/SET_ENCODER`). Writing macros requires a VIAL unlock handshake (user must hold top-left + 4th-top keys for 5 s).

**Macro codec** — encodes/decodes QMK's dynamic-macro wire format. Each macro is a sequence of bytes separated by `0x00`. Actions use a `SS_PREFIX` (0x01) byte followed by TAP/DOWN/UP/DELAY sub-commands, or raw ASCII text bytes. Key functions: `decode_macro`, `encode_macro`, `macro_from_text`, `macro_to_text`.

**Keycode tables** — `KC8_TBL` maps 8-bit keycodes used in macros; `KC16_EXTRA` extends to 16-bit keycodes for the keymap (layer tap, modifier combos, media keys, mouse keys). `kc16_name` / `parse_kc16` handle display and parsing of the extended set including `MO(n)`, `TG(n)`, `LCTL+LSFT(KC_T)` syntax.

**Data structures** — `MacroState` (array of `Macro`, each holding up to 256 `Action`s), `KeymapState` (4 layers × 4 rows × 5 cols of uint16 keycodes, plus encoder CW/CCW per layer), `UIState` (active tab, cursor positions, status message).

**TUI layer** — ncurses with two tabs (`TAB_MACROS`, `TAB_KEYMAP`). The macro tab shows a sidebar list of macros and a detail pane rendered with color-coded action types (tap/down/up/delay/text). The keymap tab has two views: an ASCII keyboard layout (`kmap_view=0`) and a raw grid (`kmap_view=1`). Key bindings are shown in the F-key bar at the bottom. Editing opens the `$EDITOR` (default `nano`) with the macro serialized in a human-readable text format.

### Macro text format (used in editor)

```
TAP KC_A
DOWN KC_LSFT
UP KC_LSFT
TEXT hello world
DELAY 50
```

### Hardware constants

- VID `0xd010`, PID `0x1601` — DOIO KB16-01
- Matrix: 4 rows × 5 cols (column 4 of rows 0–2 = encoder click keys E1/E2/E3)
- 3 rotary encoders with CW/CCW keycodes per layer via VIAL
