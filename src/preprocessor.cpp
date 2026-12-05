#include "preprocessor.hpp"
#include <cctype>
#include <filesystem>
#include <fstream>
#include <sstream>

namespace fs = std::filesystem;

namespace yvpl {

Preprocessor::Preprocessor(std::vector<std::string> includePaths, DiagnosticEngine& diag)
    : includePaths_(std::move(includePaths)), diag_(diag) {}

std::string Preprocessor::resolveInclude(const std::string& target, bool isAngleBracket, const std::string& currentDir) const {
    // Quoted includes search relative to the including file first
    if (!isAngleBracket && !currentDir.empty()) {
        fs::path local = fs::path(currentDir) / target;
        if (fs::exists(local)) return fs::weakly_canonical(local).string();
    }
    // Search configured include paths (including stdlib/)
    for (const auto& dir : includePaths_) {
        fs::path candidate = fs::path(dir) / target;
        if (fs::exists(candidate)) return fs::weakly_canonical(candidate).string();
    }
    // Fallback for angle-bracket in currentDir
    if (isAngleBracket && !currentDir.empty()) {
        fs::path local = fs::path(currentDir) / target;
        if (fs::exists(local)) return fs::weakly_canonical(local).string();
    }
    return "";
}

std::string Preprocessor::processFile(const std::string& filePath) {
    includedCanonical_.clear();
    return processInternal(filePath, 0);
}

std::string Preprocessor::processInternal(const std::string& filePath, int depth) {
    if (depth > 64) {
        diag_.error(SourceLoc{filePath, 1, 1}, "maximum #include nesting depth exceeded");
        return "";
    }

    std::string canonical = fs::weakly_canonical(filePath).string();
    if (includedCanonical_.count(canonical)) {
        return ""; // Automatic include-once guard
    }
    includedCanonical_.insert(canonical);

    std::ifstream in(filePath);
    if (!in) {
        diag_.error(SourceLoc{filePath, 1, 1}, "cannot open file '" + filePath + "'");
        return "";
    }

    std::string currentDir = fs::path(filePath).parent_path().string();
    std::ostringstream out;
    std::string line;
    int lineNo = 0;

    while (std::getline(in, line)) {
        ++lineNo;
        size_t i = 0;
        while (i < line.size() && (line[i] == ' ' || line[i] == '\t')) ++i;

        if (i < line.size() && line[i] == '#') {
            size_t j = i + 1;
            while (j < line.size() && (line[j] == ' ' || line[j] == '\t')) ++j;
            if (line.compare(j, 7, "include") == 0) {
                size_t k = j + 7;
                while (k < line.size() && (line[k] == ' ' || line[k] == '\t')) ++k;
                if (k < line.size() && (line[k] == '"' || line[k] == '<')) {
                    bool isAngle = (line[k] == '<');
                    char closeCh = isAngle ? '>' : '"';
                    size_t end = line.find(closeCh, k + 1);
                    if (end == std::string::npos) {
                        diag_.error(SourceLoc{filePath, lineNo, static_cast<int>(k + 1)},
                                    "unterminated #include directive");
                        continue;
                    }
                    std::string target = line.substr(k + 1, end - (k + 1));
                    std::string resolved = resolveInclude(target, isAngle, currentDir);
                    if (resolved.empty()) {
                        diag_.error(SourceLoc{filePath, lineNo, static_cast<int>(k + 1)},
                                    "cannot find included file '" + target + "'");
                        continue;
                    }
                    out << "// --- begin include: " << target << " ---\n";
                    out << processInternal(resolved, depth + 1);
                    out << "\n// --- end include: " << target << " ---\n";
                    continue;
                }
            }
        }
        out << line << "\n";
    }

    return out.str();
}

} // namespace yvpl
