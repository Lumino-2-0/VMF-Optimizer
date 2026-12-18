#pragma once
#include "Geometry.h"
#include <filesystem>
#include <vector>

class Writer {
public:
    // inputPath: original VMF file
    // outputPath: target VMF file
    // brushes: parsed brushes with face.hidden flags set
    static void ApplyNodraw(const std::filesystem::path& inputPath,
        const std::filesystem::path& outputPath,
        const std::vector<Brush>& brushes);
};
