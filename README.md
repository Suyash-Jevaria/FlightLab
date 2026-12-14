<img src="docs/flight-icon.png" width="80" alt="Flight Lab rocket">

# Flight Lab 1.3.0

**Created by [Suyash Jevaria](https://github.com/Suyash-Jevaria)** · Windows x64 · GPL-3.0-only

Flight Lab smooths motion in Kerbal Space Program and other compatible borderless games. It estimates how objects move between two captured frames and draws intermediate images using Direct3D 11. The original frames retain their native resolution.

[Download Flight Lab for Windows](https://github.com/Suyash-Jevaria/FlightLab/releases/tag/v1.3.0) · [Build from source](#build-from-source) · [License](LICENSE)

## Start a flight

1. Extract the Windows ZIP into its own folder. Launch **FlightLab.exe** outside your game directory.
2. Use an SDR borderless window that fills the selected monitor at its native resolution. Start with **100% motion resolution** and **2× maximum**.
3. Focus Kerbal Space Program. Flight Lab automatically recognizes the foreground Unity window titled *Kerbal Space Program*. For manual selection, focus the target window and press **Ctrl + Alt + F** once.
4. Check **Generated** on the HUD during movement. Press **Ctrl + Alt + L** to compare with real frames only, or **Ctrl + Alt + Q** to stop the worker.

The app arms on launch. Stop the worker before changing display or resolution settings, then restart it from the panel. Selecting another window pauses capture. To bind a different game, stop and restart the worker first.

## What changes in 1.3.0

During camera pans, the renderer samples 72 points across the image to estimate a common direction. Local motion can override that estimate. A bounded detail filter reduces softness from fractional sampling where the two images agree. For isolated movement, the renderer keeps the earlier treatment of plumes and moving parts.

| 1.2.2 | 1.3.0 | Reference midpoint |
| --- | --- | --- |
| ![Earlier interpolation](results/detail-before.png) | ![Current interpolation](results/detail-after.png) | ![Known reference](results/detail-ground-truth.png) |

These are synthetic test images. In the [detail test](detail_checks.cpp), mean absolute green-channel error fell from 18.46 to 9.32 on textured regions and from 25.78 to 2.31 on diagonal edges, on a 0–255 scale. These numbers describe this test set only. See [earlier results](results/detail-122.txt) and [current results](results/detail-130.txt).

## Controls

| Ctrl + Alt plus | Action |
| --- | --- |
| F | Select a window, pause or resume |
| H | Toggle the HUD |
| M | Cycle the maximum multiplier from 2× through 4× |
| L | Toggle interpolation while keeping capture active |
| V | Highlight estimated motion on generated frames |
| Q | Stop capture and release the hotkeys |

## Hardware and tradeoffs

Use a current Windows 10 or 11 x64 system with Windows Graphics Capture, capture exclusion support and Direct3D 11 feature level 11.0. The GPU connected to the selected display runs interpolation. In a dual-GPU setup, Windows can assign rendering to another GPU. Flight Lab does not change GPU assignments or game settings.

- **2×** targets one intermediate image per pair. Budget roughly half a source frame of buffering at 2×, plus compute and presentation time. Higher multipliers can increase latency.
- **75% or 80%** reduces motion estimation work. Fine lines and repeating patterns can be harder to track.
- **Captured** counts accepted capture frames. **Generated** counts submitted intermediate frames. **Submitted** and **DXGI shown** have different meanings. A successful submission does not guarantee a visible refresh.
- Still frames, scene cuts, stalls and missed deadlines can reduce the output rate. High load can limit the multiplier to 2×. The renderer cannot see game depth or engine motion vectors, so fast turns, transparent effects and thin edges can still show artifacts.
- Interpolation changes visual smoothness. It does not accelerate physics or advance the mission clock.

If capture stays idle, check window size, monitor selection and conflicting hotkeys. If the display hangs or the driver resets, close Flight Lab and check stability with it disabled. Compatibility with individual games and graphics mods varies.

## Build from source

Run **build.bat** in an x64 Native Tools Command Prompt for Visual Studio 2022 with the Windows SDK and C++ tools installed. Alternatively use PowerShell with LLVM-MinGW x64 UCRT.

```powershell
./build-llvm.ps1 -Toolchain C:\Tools\llvm-mingw-20250613-ucrt-x86_64
./build/assistant_tests.exe
./build/detail_checks.exe
./build/motion_checks.exe
```

Run the tests from the repository root. The image checks use the Direct3D software renderer and synthetic scenes. No game is required. The executable embeds the shader. An adjacent motion.hlsl overrides the embedded copy, so keep it matched to the build.

## License

Copyright © 2026 Suyash Jevaria. Distributed under [GPL-3.0-only](LICENSE). The [toolchain notice](docs/LLVM-LICENSE.txt) accompanies the Windows build.
