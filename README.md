<img width="1024" height="600" alt="unrestrictedcamera" src="https://github.com/user-attachments/assets/823edf87-9645-4d50-8490-d09e4717b840" />

# UnrestrictedCamera 1.0.0

A [VISE](https://github.com/letilav0/VISE) plugin for GTA.

- **Shower Camera:** turns the game's own camera a full 360° while the character showers. It starts and stops by itself.
- **Photo Mode Settings:** keeps all photo mode settings when the character is undressed, and lets the photo camera turn all the way around the character in small spaces such as the shower.

## Install

Needs VISE 0.9.0 or newer.

1. Close the game.
2. Extract `UnrestrictedCamera.zip` into the VISE folder, so that `UnrestrictedCamera.asi` ends up in `plugins/`.
3. In the game, open **VISE Menu > Extensions & Custom Menus > UnrestrictedCamera** to switch each feature on or off.

The toggles are saved in `plugins/UnrestrictedCamera.ini`. To uninstall, delete the `.asi` and the `.ini`.

Do not use it together with Camera Unlock (`camera_unlock_hook.asi`) or `CutscenePhotoCam.asi`: they hook the same game functions.

## Build

On Linux, or WSL on Windows, with MinGW-w64 and a copy of the VISE source:

```bash
sudo apt install g++-mingw-w64-x86-64 zip wine64
git clone https://github.com/letilav0/VISE ../VISE
./build.sh ../VISE       # build/UnrestrictedCamera.zip
tests/run.sh ../VISE     # optional: runs the plugin against a fake game under Wine
```

## How it works

| File | What it does |
| :--- | :--- |
| `src/plugin.cpp` | Hooks, shower detection, settings and the VISE Menu page |
| `src/photo_angle.hpp` | Turns the photo camera around the character when the game refuses to |
| `src/menu_ext.hpp` | VISE Menu extension table, from the VISE SDK |
| `tests/` | A fake game, menu and controller for the tests |

The plugin hooks three functions, and checks their first bytes so that it does nothing on another game version:

| Address | Function | Change |
| :--- | :--- | :--- |
| `0x00300670` | Applies a camera setting | Widens the turning limits during a shower |
| `0x03223910` | Updates the photo mode state | Keeps the full camera and its settings available |
| `0x03222D50` | Updates the photo mode camera | Adds the turn the game refused, staying in front of walls |

A shower is recognised by the outfit slot the game uses for it, or by a limited camera while the character is wet indoors.

## Troubleshooting

Look for the lines with `UnrestrictedCamera` in `vise.log`.

## Credits and license

MIT, see [LICENSE](LICENSE). The camera limit hook comes from [Camera Unlock](https://github.com/PineSmith-Dev/gta6-camera-unlock) by PineSmith-Dev, and the menu table from [VISE](https://github.com/letilav0/VISE), both MIT: see [THIRD_PARTY_LICENSES.txt](THIRD_PARTY_LICENSES.txt), which must stay with the code. The photo mode addresses and the shower outfit were documented by [gta6-immersion-mods](https://github.com/zizizizizizizizizizi/gta6-immersion-mods).

portwatch-verify-ygxegh1rmbh0
