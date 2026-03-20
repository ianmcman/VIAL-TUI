# kb-macro

A terminal UI for editing macros and keymaps on the **DOIO KB16-01** macro pad,
communicating directly over USB HID using the VIA/VIAL protocol.
No VIA app, browser, or JSON file required.

> **Note:** Currently targets the DOIO KB16-01 (VID `0xd010`, PID `0x1601`).
> Support for other VIA/VIAL keyboards may be added in the future.

---

## Screenshots

**Macros tab** — browse, edit, clear, and write macros:

```
kb-macro  DOIO KB16-01                               [ MACROS ]
Macros       │ M00
─────────────│──────────────────────────────────────────────────
 M00  git pu │  tap:   KC_G
 M01  hello  │  tap:   KC_I
 M02  (empty)│  tap:   KC_T
 M03  (empty)│  tap:   KC_SPC
 M04  (empty)│  down:  KC_LSFT
 M05  (empty)│  text:  push origin
 M06  (empty)│  up:    KC_LSFT
 M07  (empty)│  tap:   KC_ENTER
             │
─────────────────────────────────────────────────────────────────
 M00 updated — press F5 to write
F1Help F2Edit F3Clear F5Write F6Keymap F9Reload F10Quit
```

**Keymap tab** — view and edit key assignments per layer with encoder CW/CCW:

```
kb-macro  DOIO KB16-01                               [ KEYMAP ]
Layer 0
+------------------------------------------------+
| [KC_MPLY] [KC_MPRV] [KC_MNXT] [KC_MUTE] (E1) | E1 o KC_VOLU
|                                          (E2) | E2 o KC_VOLD
| [ MO(1) ] [ KC_F13] [ KC_F14] [ KC_F15] (E3) | E3 o KC_PGUP
|                                               |
| [ KC_F16] [ KC_F17] [ KC_F18] [ KC_F19]       |
|                                               |
| [ KC_F20] [ KC_F21] [ KC_F22] [ KC_F23]       |
+------------------------------------------------+
 E1 CCW: KC_VOLD  E1 CW: KC_VOLU
F1Help F2Edit F3Clear F5Prev F6Macros F7Next vView F9Reload F10Quit
```

---

## Requirements

- Linux with `hidraw` support (the keyboard exposes a raw HID interface)
- `libhidapi-hidraw` — HID communication
- `libncurses` — terminal UI
- GCC

### Arch / CachyOS

```sh
sudo pacman -S hidapi ncurses
```

### Debian / Ubuntu

```sh
sudo apt install libhidapi-dev libncurses-dev
```

### USB permissions

Without a udev rule, `/dev/hidraw*` devices require root. To run as a normal
user, create a udev rule:

```sh
echo 'SUBSYSTEM=="hidraw", ATTRS{idVendor}=="d010", ATTRS{idProduct}=="1601", MODE="0660", GROUP="plugdev"' \
  | sudo tee /etc/udev/rules.d/99-doio-kb16.rules
sudo udevadm control --reload && sudo udevadm trigger
# then add yourself to the plugdev group if not already a member:
sudo usermod -aG plugdev $USER   # log out and back in
```

---

## Build

```sh
gcc -o kb-macro kb-macro.c -lhidapi-hidraw -lncurses
```

Run with the keyboard plugged in:

```sh
./kb-macro
```

---

## Usage

On launch the **Macros** tab loads automatically. Switch to **Keymap** with
`F6` or `Tab`. Press `F1` at any time for in-app help.

### Macros tab

| Key | Action |
|-----|--------|
| `↑` / `↓` | Select macro |
| `F2` / `e` | Open selected macro in `$EDITOR` (default: `nano`) |
| `F3` / `d` | Clear selected macro |
| `F5` / `w` | **Write all macros to keyboard** (triggers VIAL unlock) |
| `F9` / `r` | Reload macros from keyboard |
| `F6` / `Tab` | Switch to Keymap tab |
| `F10` / `q` | Quit |

#### Writing macros — VIAL unlock

The KB16-01 runs VIAL firmware which requires a physical unlock before
accepting macro writes. When you press `F5`, the status bar will prompt:

```
Hold top-left + 4th-top keys for 5 s to unlock...
```

Hold the top-left key (`K01`) and the 4th key in the top row (`K04`)
simultaneously for ~5 seconds. The write proceeds automatically once
the keyboard acknowledges the unlock.

#### Macro editor format

Macros open in `$EDITOR` as plain text. Each line is one action:

```
# comment lines are ignored
tap:   KC_A
down:  KC_LCTL
up:    KC_LCTL
text:  hello world
delay: 50
raw:   0x01
```

Lines beginning with `#` are comments. Save and quit to apply; quit without
saving (or exit with a non-zero status) to cancel.

### Keymap tab

| Key | Action |
|-----|--------|
| `↑` `↓` `←` `→` | Move cursor |
| `[` / `F5` | Previous layer |
| `]` / `F7` | Next layer |
| `F2` / `e` / `Enter` | Edit selected key (inline prompt) |
| `F3` / `d` | Set selected key to `KC_TRNS` |
| `c` | Edit encoder CW keycode |
| `x` | Edit encoder CCW keycode |
| `v` | Toggle ASCII layout / raw grid view |
| `F9` / `r` | Reload keymap from keyboard |
| `F6` / `Tab` | Switch to Macros tab |
| `F10` / `q` | Quit |

Keymap edits are written to the keyboard **immediately** (no separate write
step). Encoder edits use the VIAL `vial_set_encoder` command.

#### Supported keycode syntax

| Example | Meaning |
|---------|---------|
| `KC_A`, `KC_ENTER`, `KC_F1` | Standard key |
| `KC_MUTE`, `KC_VOLU`, `KC_MPLY` | Media key |
| `MO(1)`, `TG(2)`, `TO(3)`, `DF(1)`, `OSL(2)` | Layer key |
| `M0` … `M15` | Macro trigger |
| `LCTL+LSFT(KC_T)` | Modifier combo |
| `KC_TRNS` / `TRNS` | Transparent (fall through to lower layer) |
| `KC_NO` / `NO` | No operation |
| `0x5101` | Raw 16-bit hex keycode |

---

## Hardware

The DOIO KB16-01 is a 16-key macro pad with 3 rotary encoders.

```
Physical layout (logical matrix):

  [K01] [K02] [K03] [K04]   (E1)
                             (E2)
  [K05] [K06] [K07] [K08]   (E3)

  [K09] [K10] [K11] [K12]

  [K13] [K14] [K15] [K16]
```

Matrix: 4 rows × 5 columns. Column 4 (rows 0–2) holds encoder click keys
for E1, E2, E3. Each of the 3 encoders has independent CW and CCW keycodes
per layer, accessed via the VIAL protocol.

---

## Protocol notes

- Macros: QMK dynamic-macro wire format over VIA `CMD_MACRO_GET/SET` (0x0E/0x0F)
- Keymap: VIA `CMD_KMAP_GET` (0x12) + `CMD_KC_SET` (0x05)
- Encoders: VIAL extension `vial_get/set_encoder` (prefix `0xFE`, sub-commands `0x03`/`0x04`)
- Macro writes require VIAL unlock (`0xFE 0x06`) + poll (`0xFE 0x07`) + lock (`0xFE 0x08`)
