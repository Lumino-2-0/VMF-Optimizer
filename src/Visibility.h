#include <vector>
#include "VMFParser.h"

namespace Visibility {
    // Detects hidden faces in a set of brushes.
    // verbose: print every hidden face. threads: 0 = automatic (all cores).
    void DetectHiddenFaces(std::vector<Brush>& brushes, bool verbose = false, unsigned threads = 0);
}