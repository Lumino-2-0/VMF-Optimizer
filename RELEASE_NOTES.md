# VMF Optimizer v0.2.0-beta

VMF Optimizer is a Windows tool that applies `tools/toolsnodraw` to eligible brush faces covered by solid brushes in Source Engine VMF maps.

## What's new

- Refreshed desktop interface with an optimization status, results summary, and quick access to the output folder.
- Safer output: the source map cannot be overwritten, existing output files require confirmation, and output is staged before replacement.
- Unicode file path support in the interface and command line.
- Improved handling of partially covered faces, including narrow visible strips around brush details and door frames.
- Automated Windows builds and regression tests for visibility and file safety.

## Getting started

1. Download and extract `VMFOptimizer-windows-x64.zip`.
2. Launch `VMFOptimizer.exe` and select your original VMF.
3. Choose an output path and start the optimization.
4. Open the output in Hammer, inspect it, and compile and test your map.

## Important limitations

- **Keep a backup of the original VMF.** The optimizer cannot recover textures that were already replaced with nodraw.
- Always inspect and test the result in Hammer and in-game before publishing your map. This is a geometric optimization, not a visibility or lighting simulation.
- Displacements, non-static entities, malformed brushes, and materials identified as transparent are excluded from optimization. Material transparency is inferred from names, not VMT files.
- The coverage check is conservative, so some hidden faces may remain unchanged.
