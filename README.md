# Keyglow

A small Linux app and background daemon I built to control the RGB keyboard backlight on my laptop, since the manufacturer doesn't provide Linux drivers or control software.

![Keyglow](screenshot.png)

## What it does

Talks directly to `/sys/class/leds/` to control backlight brightness, RGB color, and a few lighting effects on my Omarchy desktop:

- **Lighting modes** (run by `keyglow daemon`):
  - **Static** — solid color and brightness (idles at 0% CPU)
  - **Breathe** — pulsing glow with adjustable speed
  - **Flow** — smooth RGB rainbow cycle
  - **Fireplace** — warm flickering ember effect
  - **Typing** — stays off when using an external keyboard, fades on when typing on the built-in laptop keyboard (`i8042` IRQ 1 / evdev), and fades back off after an idle timeout
- Brightness slider, On/Off toggle with smooth fades, color picker, hex/RGB inputs, and saved presets (`~/.config/keyglow/config.json`)
- **Match Theme** option that follows my active Omarchy theme accent
- Top-bar popup widget (`hattie.keyglow`) for quick toggles and mode switching
- CLI (`keyglow daemon`, `keyglow apply`, `keyglow set`, `keyglow status`)

## Shortcuts

| Key | Action |
| --- | --- |
| `Space` | Toggle backlight On / Off |
| `←` / `→` or `-` / `+` | Adjust brightness by 10% |
| `M` | Cycle lighting mode |
| `T` | Match Omarchy theme accent |
| `1`–`6` | Apply saved preset |
| `S` | Save current settings as a preset |
| `R` | Refresh hardware state |
| `?` | Toggle shortcuts overlay |
| `Q` | Quit |

## CLI

```bash
keyglow daemon                                  # Run background lighting daemon
keyglow set --mode fireplace --brightness 80    # Flickering fireplace effect
keyglow set --mode gradient --speed 60          # Rainbow flow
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
