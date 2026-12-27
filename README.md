# Keyglow

Configure your laptop's keyboard backlight brightness and RGB color on Linux, built natively for Omarchy.

![Keyglow screenshot](screenshot.png)

## Features

- Live keyboard preview, brightness slider, and instant On/Off toggle
- Interactive HSV color pad, hue strip, curated swatches, Hex input, and RGB sliders
- **Match Theme** mode that follows your active Omarchy theme accent live
- Saved presets (both color and brightness) persisted to `~/.config/keyglow/config.json`
- Single-zone RGB, multi-zone RGB, and monochrome keyboard backlight support via `/sys/class/leds/*kbd_backlight*`
- Headless CLI (`keyglow apply`, `keyglow set`, `keyglow status`) for scripts and restoring your lighting at login

## Keyboard Shortcuts

| Key | Action |
| --- | --- |
| `Space` | Toggle keyboard backlight On / Off |
| `←` / `→` or `-` / `+` | Decrease or increase brightness by 10% |
| `T` | Match Omarchy theme accent |
| `1`–`6` | Apply saved preset |
| `S` | Save current settings as a preset |
| `R` | Refresh hardware state |
| `?` | Show or hide the shortcuts overlay |
| `Q` | Quit |

## CLI

```bash
keyglow apply                                   # Restore saved color and brightness
keyglow set --brightness 80 --color "#89B4FA"   # Update and save
keyglow set --off                               # Turn off backlight
keyglow status --json                           # Inspect hardware state as JSON
```

## Build & Test

```bash
./bin/build
./bin/test
cmake --install build --prefix ~/.local
```
