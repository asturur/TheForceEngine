# Dark Forces on MiSTer with Pinedra

This branch ports The Force Engine to the DE10-Nano. It includes the Classic Fixed and Float software renderers and a Pinedra 3D renderer using the desktop portal traversal with fixed-function OpenGL. The GPU path is selected by default. Some lighting, transparencies and sky rendering can differ from the original.

Build from the repository root with Zig 0.16.0 and the extracted Pinedra Collection runtime development bundle (0.5.83). Set `PINEDRA_SDK` to the absolute path of its `runtime` folder, or to the standalone Pinedra SDK.

```sh
export ZIG="$(command -v zig)"
cmake -S . -B build-arm -DCMAKE_TOOLCHAIN_FILE="$PWD/port/armhf.cmake" \
    -DCMAKE_BUILD_TYPE=Release -DPINEDRA_SDK="$PINEDRA_SDK" -DTFE_GPU_3D=ON -DENABLE_SYSMIDI=OFF
cmake --build build-arm --target tfe -j4
```

The executable is `build-arm/darkforces-mister`. Collection supplies the shared libraries and copies the engine resources alongside it. Use the original PC game's DARK.GOB, SOUNDS.GOB, SPRITES.GOB, TEXTURES.GOB and LFD directory. Set `TFE_GAME_DATA` to their parent and `TFE_DATA_HOME` to a separate writable folder for settings and saves.

Press Start to pause, Select to open options, and F10 to switch renderers. In menus, move the right stick to point and press R3 to click. The Graphics panel includes seven resolutions, integer HUD scaling, a crosshair, MSAA, texture filtering, mipmaps and bloom. VSync is enabled by default.

Under **Graphics → Lasers**, **Normal** (default) uses the original red and green bolt models. **Cool** draws a white core with a coloured halo and tapered tail. It works independently of bloom and dynamic lighting. The game saves the selection on normal exit.

In **Graphics**, **Weapon filtering** and **HUD filtering** each offer **Nearest** (default) or **Bilinear**. HUD filtering includes the numbers drawn into the panels. Message text stays sharp, and the panels retain their integer scale. Under **Crosshair**, choose **Thickness → Thin** for finer lines at the same size, or **Normal** for the original artwork.

Run the audio checks with `bash port/test-opl3.sh`. The Pinedra code follows the engine licence. See port/imgui and port/licenses for third-party notices.
