#include "codegen.hpp"
#include "diagnostics.hpp"
#include "lexer.hpp"
#include "parser.hpp"
#include "preprocessor.hpp"
#include "sema.hpp"

#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <sstream>
#include <string>

namespace fs = std::filesystem;

static void printUsage(const char* prog) {
    std::cerr << "YVPLC — Value-Driven Paradigm Compiler (C backend)\n"
              << "Usage: " << prog << " <input.yvpl> [options]\n"
              << "Options:\n"
              << "  -o <file>         Output executable path (default: a.out)\n"
              << "  --emit-c <file>   Save generated C source to <file>\n"
              << "  --c-only          Only emit C source, do not invoke gcc-16\n"
              << "  --cc <compiler>   C compiler to invoke (default: gcc-16)\n"
              << "  --runtime <dir>   Path to YVPL runtime directory\n"
              << "  -I <dir>          Add include search directory\n"
              << "  --std <dir>       Path to YVPL standard library directory\n"
              << "  --run             Execute the compiled binary after building\n"
              << "  -h, --help        Show this help message\n";
}

int main(int argc, char** argv) {
    if (argc < 2) {
        printUsage(argv[0]);
        return 1;
    }

    std::string inputPath;
    std::string outputPath = "a.out";
    std::string emitCPath;
    std::string cc = "gcc-16";
    std::string runtimeDir;
    std::string stdDir;
    std::vector<std::string> includePaths;
    bool cOnly = false;
    bool runAfter = false;

    for (int i = 1; i < argc; ++i) {
        std::string arg = argv[i];
        if (arg == "-h" || arg == "--help") {
            printUsage(argv[0]);
            return 0;
        } else if (arg == "-o" && i + 1 < argc) {
            outputPath = argv[++i];
        } else if (arg == "--emit-c" && i + 1 < argc) {
            emitCPath = argv[++i];
        } else if (arg == "--cc" && i + 1 < argc) {
            cc = argv[++i];
        } else if (arg == "--runtime" && i + 1 < argc) {
            runtimeDir = argv[++i];
        } else if (arg == "-I" && i + 1 < argc) {
            includePaths.push_back(argv[++i]);
        } else if (arg == "--std" && i + 1 < argc) {
            stdDir = argv[++i];
        } else if (arg == "--c-only") {
            cOnly = true;
        } else if (arg == "--run") {
            runAfter = true;
        } else if (!arg.empty() && arg[0] == '-') {
            std::cerr << "yvplc: unknown option '" << arg << "'\n";
            return 1;
        } else {
            inputPath = arg;
        }
    }

    if (inputPath.empty()) {
        std::cerr << "yvplc: no input file specified\n";
        return 1;
    }

    // Locate runtime directory automatically if not specified
    if (runtimeDir.empty()) {
        if (fs::exists("runtime/yvpl_runtime.c")) {
            runtimeDir = "runtime";
        } else {
            fs::path exeDir = fs::weakly_canonical(argv[0]).parent_path();
            if (fs::exists(exeDir / "../runtime/yvpl_runtime.c")) {
                runtimeDir = (exeDir / "../runtime").string();
            } else {
                runtimeDir = "runtime";
            }
        }
    }

    // Locate stdlib directory automatically if not specified
    if (stdDir.empty()) {
        if (fs::exists("stdlib")) {
            stdDir = "stdlib";
        } else {
            fs::path exeDir = fs::weakly_canonical(argv[0]).parent_path();
            if (fs::exists(exeDir / "../stdlib")) {
                stdDir = (exeDir / "../stdlib").string();
            }
        }
    }
    if (!stdDir.empty()) {
        includePaths.push_back(stdDir);
    }

    yvpl::DiagnosticEngine diag;

    // 0. Preprocess #include directives
    yvpl::Preprocessor pp(includePaths, diag);
    std::string source = pp.processFile(inputPath);
    if (diag.hasErrors()) {
        diag.printAll();
        return 1;
    }

    // 1. Lex
    yvpl::Lexer lexer(source, inputPath, diag);
    auto tokens = lexer.tokenize();
    if (diag.hasErrors()) {
        diag.printAll();
        return 1;
    }

    // 2. Parse
    yvpl::Parser parser(std::move(tokens), diag);
    auto program = parser.parseProgram();
    if (diag.hasErrors()) {
        diag.printAll();
        return 1;
    }

    // 3. Semantic Analysis & Implicit Staging
    yvpl::Sema sema(diag);
    if (!sema.analyze(program) || diag.hasErrors()) {
        diag.printAll();
        return 1;
    }

    // 4. C Code Generation
    yvpl::CCodeGen codegen(sema.info());
    std::string cSource = codegen.generate(program);

    bool tempC = emitCPath.empty();
    if (tempC) {
        emitCPath = outputPath + ".yvpl.c";
    }

    {
        std::ofstream cOut(emitCPath);
        if (!cOut) {
            std::cerr << "yvplc: cannot write C output file '" << emitCPath << "'\n";
            return 1;
        }
        cOut << cSource;
    }

    if (cOnly) {
        return 0;
    }

    // 5. Compile generated C + Tiny Runtime with gcc-16
    std::string rtSrc = (fs::path(runtimeDir) / "yvpl_runtime.c").string();
    std::string cmd = cc + " -std=c11 -O2 -I\"" + runtimeDir + "\" \"" + emitCPath + "\" \"" + rtSrc + "\" -lm -o \"" + outputPath + "\"";
    int rc = std::system(cmd.c_str());
    if (tempC) {
        std::error_code ec;
        fs::remove(emitCPath, ec);
    }
    if (rc != 0) {
        std::cerr << "yvplc: C backend compilation failed (exit code " << rc << ")\n";
        return 1;
    }

    if (runAfter) {
        std::string runCmd = outputPath;
        if (runCmd.find('/') == std::string::npos) runCmd = "./" + runCmd;
        return std::system(runCmd.c_str()) >> 8;
    }

    return 0;
}
