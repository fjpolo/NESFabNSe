# NESFabNSE

An all-in-one offline NES development studio and emulator for the Nintendo Switch, built with `libnx` and `QuickNES`.

## Features (Tabbed Interface)

Switch between tabs using **`L` / `R`** or by tapping the top tab bar:

1. **Files**
   - Browse `sdmc:/nesfab/`
   - Create new `.fab` files and folders using the Nintendo Switch software keyboard
   - Delete files and open `.fab` source files or `.nes` ROMs directly
2. **Code+Kbd**
   - Line-by-line `.fab` code editor with Switch software keyboard (`A` or tap line to edit, `X` to insert a line, `Y` to save)
3. **CHR Tiles**
   - 8×8 2bpp NES tile & sprite editor (64-tile CHR bank, 4-color palette)
   - Touchscreen pixel painting + D-Pad cursor
   - Exports `sdmc:/nesfab/tiles.chr` (`Y`)
4. **MapFab**
   - 32×30 NES nametable/tilemap level editor using your CHR tiles
   - Exports `sdmc:/nesfab/level_map.fab` (`Y`)
5. **Examples**
   - Includes 35+ bundled NESFab example projects and the NESFab `lib/` in `romfs:/`
   - Press `A` to copy any example project into `sdmc:/nesfab/`
6. **NES Emu**
   - Built-in **QuickNES** emulator (`48 kHz` audio + `768×720` centered 3× integer scaling)
   - Scans `sdmc:/roms/nes` and `sdmc:/nesfab` (or press `Y` to scan the entire SD card)
   - Press `ZL + ZR` during gameplay to return to the menu

## Controls Summary

| Tab | Controls |
| --- | --- |
| **Global** | `L` / `R` or Tap Tab Bar: Switch tab · `+`: Exit app |
| **Files** | `A`: Open · `B`: Parent dir · `X`: New `.fab` · `Y`: New folder · `-`: Delete |
| **Code+Kbd** | `A` / Tap: Edit line · `X`: Insert line · `Y`: Save |
| **CHR Tiles** | Touch / `A`: Paint · `B`: Erase · `X`: Cycle color · `ZL`/`ZR`: Select tile · `Y`: Export |
| **MapFab** | Touch / `A`: Place tile · `B`: Erase · `ZL`/`ZR`: Select tile · `Y`: Export |
| **Examples** | `A`: Copy example to `sdmc:/nesfab/` |
| **NES Emu** | `A`/Tap: Launch ROM · `Y`: Scan full SD · `ZL + ZR` (in-game): Back to menu |

## Building

Requires `devkitA64` + `libnx` (or Docker `devkitpro/devkita64`):

```bash
docker run --rm -v "$(pwd):/ws" -w /ws devkitpro/devkita64 make -j4
```

This produces `NESFabNSE.nro` (with `romfs/` embedded).

## Credits

- **QuickNES** (`libretro/QuickNES_Core`) for the NES emulation core
- **NESFab** (`pubby/nesfab`) for the bundled examples and standard library
- **stb_truetype** for font rendering

