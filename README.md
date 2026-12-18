# VMF Optimizer

A Windows desktop and command-line tool that applies `tools/toolsnodraw` to eligible brush faces covered by other solid brushes in Source Engine VMF maps.

> **Back up your original map and inspect the output in Hammer before compiling or publishing it.** This is a geometric optimization, not a BSP compiler or a guarantee of in-game visibility. A face that was already changed to nodraw cannot be restored by this tool.

## Getting started

1. Download and extract a Windows x64 release, or build the project as described below.
2. Open `VMFOptimizer.exe` and select your original `.vmf` file.
3. Check the suggested output path and choose **Optimize map**. Existing outputs require confirmation; the original cannot be selected as the output.
4. Open the output in Hammer, inspect it and compile/test the map. Keep your original and backups.

The application processes the map locally. No map data is uploaded.

## How it works and limitations

The optimizer checks convex brushes in `worldspawn` and `func_detail` and applies nodraw to faces it determines are fully covered by eligible solids. It retains partially covered faces, including narrow visible strips. The check is conservative and may leave some covered faces unchanged.

Brushes with displacements, malformed geometry, non-static entities, tool textures considered transparent, or materials whose names suggest translucency are excluded. Material transparency is inferred from names, not from VMT files; unusual assets and complex geometry require manual review. There is no playable-area, PVS, lighting or visibility simulation. The output is a VMF, not a compiled BSP.

## Command line

```bat
VMFOptimizer.exe "C:\maps\level.vmf"
VMFOptimizer.exe "C:\maps\level.vmf" "C:\maps\level_opt.vmf" -threads 8
```

The default output is `<name>_optimized.vmf` beside the input. Existing output files are not replaced unless `--force` is provided. Input and output must not refer to the same file, including through a hard link. Paths with Unicode characters are supported.

Options: `-threads N` (1-256; default: automatic), `-debug` (log hidden faces), `--force` (replace an existing output), `--help`. Errors return a nonzero exit code. The writer stages output in the destination directory and replaces it only after writing succeeds; keep backups regardless.

## Building and testing

Requires Windows, Visual Studio with the Desktop development with C++ workload, the Windows SDK, and a C++17-capable MSVC toolset. Open `VMFOptimizer.sln` and build `Release|x64`. The project currently selects the Visual Studio 2026 toolset (`v145`); with Visual Studio 2022, retarget to `v143` or pass `/p:PlatformToolset=v143` to MSBuild. Release output is written to `Builds` by default.

From an x64 Visual Studio Developer Command Prompt at the repository root:

```bat
cl /nologo /EHsc /std:c++17 /TP tests\VisibilityTests.inc src\Geometry.cpp src\Visibility.cpp /Fe:VisibilityTests.exe
VisibilityTests.exe
powershell -NoProfile -File tests\SmokeTests.ps1 -Executable Builds\VMFOptimizer.exe
```

## License

[MIT](LICENSE) - Copyright (c) 2025 Lumastor.
