#pragma once

#include <iostream>
#include <stdexcept>
#include <string>
#include <vector>

namespace yvpl {

struct SourceLoc {
    std::string file;
    int line = 1;
    int col = 1;

    std::string str() const {
        return (file.empty() ? "<input>" : file) + ":" + std::to_string(line) + ":" + std::to_string(col);
    }
};

struct Diagnostic {
    enum class Severity { Error, Warning, Note };
    Severity severity = Severity::Error;
    SourceLoc loc;
    std::string message;
};

class CompileError : public std::runtime_error {
public:
    SourceLoc loc;
    CompileError(const SourceLoc& l, const std::string& msg)
        : std::runtime_error(l.str() + ": error: " + msg), loc(l) {}
};

class DiagnosticEngine {
public:
    void error(const SourceLoc& loc, const std::string& msg) {
        diags_.push_back({Diagnostic::Severity::Error, loc, msg});
        ++errorCount_;
    }

    void warning(const SourceLoc& loc, const std::string& msg) {
        diags_.push_back({Diagnostic::Severity::Warning, loc, msg});
    }

    void note(const SourceLoc& loc, const std::string& msg) {
        diags_.push_back({Diagnostic::Severity::Note, loc, msg});
    }

    bool hasErrors() const { return errorCount_ > 0; }
    int errorCount() const { return errorCount_; }
    const std::vector<Diagnostic>& all() const { return diags_; }

    void printAll(std::ostream& os = std::cerr) const {
        for (const auto& d : diags_) {
            const char* sev = "error";
            if (d.severity == Diagnostic::Severity::Warning) sev = "warning";
            else if (d.severity == Diagnostic::Severity::Note) sev = "note";
            os << d.loc.str() << ": " << sev << ": " << d.message << "\n";
        }
    }

private:
    std::vector<Diagnostic> diags_;
    int errorCount_ = 0;
};

} // namespace yvpl
