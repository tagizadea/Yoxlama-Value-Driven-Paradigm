#pragma once

#include "diagnostics.hpp"
#include <string>
#include <unordered_set>
#include <vector>

namespace yvpl {

class Preprocessor {
public:
    Preprocessor(std::vector<std::string> includePaths, DiagnosticEngine& diag);

    // Expands #include "..." and #include <...> recursively with include-once guards.
    std::string processFile(const std::string& filePath);

private:
    std::string resolveInclude(const std::string& target, bool isAngleBracket, const std::string& currentDir) const;
    std::string processInternal(const std::string& filePath, int depth);

    std::vector<std::string> includePaths_;
    DiagnosticEngine& diag_;
    std::unordered_set<std::string> includedCanonical_;
};

} // namespace yvpl
