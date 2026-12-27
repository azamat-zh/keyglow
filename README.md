# Keyglow

Configure your laptop's keyboard backlight brightness, RGB color, and live lighting modes on Linux, built natively for Omarchy.

![Keyglow screenshot](screenshot.png)

## Features

- **5 lighting modes** driven by a lightweight background daemon (`keyglow daemon`):
  - **Static** — solid color and brightness (0% background CPU)
  - **Breathe** — smooth pulsing glow with adjustable speed
  - **Flow** — continuous RGB rainbow gradient flow
  - **Fireplace** — warm, organic flickering ember light
  - **Typing (Laptop keys only)** — stays off while you use an external keyboard, fades on immediately when you type on the built-in laptop keyboard (`i8042` IRQ 1 / evdev), and smoothly fades off after a configurable idle timeout
- Live keyboard preview, brightness slider, and instant On/Off toggle
- Interactive HSV color pad, hue strip, curated swatches, `#RRGGBB` hex input, and individual R/G/B sliders
- **Match Theme** mode that follows your active Omarchy theme accent live
- Saved presets persisted to `~/.config/keyglow/config.json`
- Native Omarchy top-bar widget plugin (`hattie.keyglow`) with a quick-control popup card
- Headless CLI (`keyglow daemon`, `keyglow apply`, `keyglow set`, `keyglow status`)

## Keyboard Shortcuts

| Key | Action |
| --- | --- |
| `Space` | Toggle keyboard backlight On / Off |
| `←` / `→` or `-` / `+` | Decrease / increase brightness by 10% |
| `M` | Cycle lighting mode |
| `T` | Match Omarchy theme accent |
| `1`–`6` | Apply saved preset |
| `S` | Save current settings as a preset |
| `R` | Refresh hardware state |
| `?` | Show or hide the shortcuts overlay |
| `Q` | Quit |

## CLI

```bash
keyglow daemon                                  # Run background lighting daemon
keyglow set --mode fireplace --brightness 80    # Warm flickering fireplace
keyglow set --mode gradient --speed 60          # Rainbow gradient flow
keyglow set --mode typing --timeout 8           # Laptop keyboard typing only
keyglow set --brightness 80 --color "#89B4FA"   # Static color and brightness
keyglow set --toggle                            # Toggle backlight On / Off
keyglow status --json                           # Inspect hardware state as JSON
```

## Build & Test

```bash
./bin/build
./bin/test
cmake --install build --prefix ~/.local
```
