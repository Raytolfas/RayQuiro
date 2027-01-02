#include <chrono>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <optional>
#include <regex>
#include <sstream>
#include <string>
#include <vector>
#include <algorithm>
#include <iomanip>

#include "Compiler.h"
#include "Interpreter.h"
#include "BytecodeCompiler.h"
#include "BytecodePackage.h"
#include "CliServices.h"
#include "DAPServer.h"
#include "LSPServer.h"
#include "Formatter.h"
#include "VM.h"
#include "CEmitter.h"
#include "LLVMEmitter.h"
#include "FFIGenerator.h"
#include "LLVMToolchain.h"
#include "TCCToolchain.h"
#include "TypeChecker.h"
#include "Repl.h"
#include "Log.h"
#include "Version.h"

#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#endif

namespace {
const char* kRayQuiroVersion = RQIO_VERSION;

std::string rebuildCommandLine(int argc, char* argv[]) {
    std::string cmd;
    for (int i = 1; i < argc; ++i) {
        std::string arg = argv[i];
        if (arg.find(' ') != std::string::npos || arg.empty()) {
            cmd += "\"" + arg + "\"";
        } else {
            cmd += arg;
        }
        if (i + 1 < argc) {
            cmd += " ";
        }
    }
    return cmd;
}

std::filesystem::path getExecutablePath(const char* argv0) {
#ifdef _WIN32
    std::wstring buffer(MAX_PATH, L'\0');
    DWORD length = GetModuleFileNameW(nullptr, buffer.data(), static_cast<DWORD>(buffer.size()));
    while (length >= buffer.size()) {
        buffer.resize(buffer.size() * 2);
        length = GetModuleFileNameW(nullptr, buffer.data(), static_cast<DWORD>(buffer.size()));
    }
    if (length > 0) {
        buffer.resize(length);
        return std::filesystem::path(buffer);
    }
#elif defined(__linux__)
    std::error_code ec;
    auto p = std::filesystem::canonical("/proc/self/exe", ec);
    if (!ec && !p.empty()) {
        return p;
    }
#endif
    if (argv0 != nullptr && argv0[0] != '\0') {
        std::error_code ec;
        auto p = std::filesystem::canonical(argv0, ec);
        if (!ec && !p.empty()) {
            return p;
        }
        return std::filesystem::absolute(argv0);
    }
    return std::filesystem::current_path() / "rqio.exe";
}

enum class CliMode {
    Run,
    Debug,
    Lsp,
    Pack,
    Bundle,
    Build,
    Format,
    Init,
    FrameworkInstall,
    PackageInit,
    PackageAdd,
    PackageInstall,
    PackageRemove,
    PackageList,
    SelfUpdate,
    Help,
    Version,
    Repl,
    Test,
    Check,
    CCompile,
    FfiGen,
    ModuleManage
};

struct CliOptions {
    CliMode mode = CliMode::Run;
    std::filesystem::path inputPath;
    std::filesystem::path outExePath;
    std::filesystem::path outBundlePath;
    std::filesystem::path initPath;
    std::string frameworkSpec;
    bool approvedRegistryOnly = false;
    bool checkOnly = false;
    bool localInstall = false;
    bool globalOnly = false;
    bool preferVm = false;
    bool legacyMode = false;
    bool watchMode = false;
    bool releaseMode = false;
    bool debugBuild  = false;
    bool noLLVM      = false;
    bool useTCC      = false;
    bool useLLVM     = false;
    bool emitLLVM    = false;
    bool testNative  = false;
    bool testJson    = false;
    bool formatCheck = false;
    std::string testFilter;
    std::string moduleAction;
    std::string moduleName;
    std::string targetTriple;
    int  dapPort = 4711;
    std::vector<std::string> scriptArgs;
    std::string packageSpec;
    std::string packageName;
};

struct ProjectConfig {
    bool found = false;
    std::filesystem::path projectRoot;
    std::filesystem::path entryPath;
    std::string buildDir = "build";
};

void printHelp() {
    std::cout << "\033[1;36mRayQuiro\033[0m " << kRayQuiroVersion << "\n\n";
    std::cout << "\033[1mUsage:\033[0m\n";
    std::cout << "  rqio run <script.rq>      Execute script with Bytecode VM\n";
    std::cout << "  rqio build <script.rq>    Compile into standalone native binary\n";
    std::cout << "  rqio pack <script.rq>     Compile script into .rqb bytecode package\n";
    std::cout << "  rqio bundle <script.rq>   Bundle script with runtime\n";
    std::cout << "  rqio check <script.rq>    Validate syntax and types\n";
    std::cout << "  rqio fmt [--check] <file> Format source file\n";
    std::cout << "  rqio test [path]          Run test suites\n";
    std::cout << "  rqio repl                 Launch interactive REPL\n";
    std::cout << "  rqio                      Run current project or launch REPL\n\n";
    std::cout << "\033[1mProject & Modules:\033[0m\n";
    std::cout << "  rqio init [path]          Initialize project with rqio.json\n";
    std::cout << "  rqio add <pkg>            Add package dependency\n";
    std::cout << "  rqio install              Install dependencies from rqio.json\n";
    std::cout << "  rqio remove <pkg>         Remove installed package\n";
    std::cout << "  rqio list                 Show installed packages\n";
    std::cout << "  rqio module install <m>   Install native module\n";
    std::cout << "  rqio module list          List installed native modules\n";
    std::cout << "  rqio module remove <m>    Remove native module\n\n";
    std::cout << "\033[1mOptions:\033[0m\n";
    std::cout << "  -o <path>                 Output path\n";
    std::cout << "  --release                 Optimize build with -O3\n";
    std::cout << "  --debug                   Emit debug symbols\n";
    std::cout << "  --emit-llvm               Generate LLVM IR\n";
    std::cout << "  --target <arch>           Target architecture triple\n";
    std::cout << "  --tcc                     Compile with TinyCC\n";
    std::cout << "  --llvm                    Compile with LLVM Clang\n";
    std::cout << "  --native                  Run tests in native mode\n";
    std::cout << "  --filter <substr>         Filter test files by name\n";
    std::cout << "  --json                    Print test results as JSON\n";
    std::cout << "  --check                   Verify formatting without writing\n";
    std::cout << "  --watch                   Hot reload on file changes\n\n";
    std::cout << "\033[1mTooling:\033[0m\n";
    std::cout << "  rqio lsp                  Start Language Server Protocol\n";
    std::cout << "  rqio debug <script.rq>    Start DAP debug adapter\n";
    std::cout << "  rqio ffi-gen <header.h>   Generate C FFI bindings\n";
    std::cout << "  rqio cc <files.c>         Run TinyCC C compiler\n";
    std::cout << "  rqio self-update [check]  Update rqio binary\n";
    std::cout << "  rqio version              Print compiler version\n";
    std::cout << "  rqio help                 Show this help menu\n\n";
    std::cout << "\033[1mNamespaces:\033[0m\n";
    std::cout << "  systems                   arena, buffer, struct, ffi, wasm\n";
    std::cout << "  stdlib                    fs, path, env, process, json, url, net, http, datetime, regex, crypto\n";
    std::cout << "  modules                   web, app, ui, engine\n";
}

std::optional<std::filesystem::path> resolveScriptPath(const std::string& rawValue) {
    std::filesystem::path rawPath = rawValue;

    if (std::filesystem::exists(rawPath) && std::filesystem::is_regular_file(rawPath)) {
        return std::filesystem::absolute(rawPath);
    }

    if (!rawPath.has_extension()) {
        for (const char* extension : {".rq", ".rqio"}) {
            const std::filesystem::path withExtension = rawPath.string() + extension;
            if (std::filesystem::exists(withExtension) && std::filesystem::is_regular_file(withExtension)) {
                return std::filesystem::absolute(withExtension);
            }
        }
        for (const char* extension : {".rqb"}) {
            const std::filesystem::path withExtension = rawPath.string() + extension;
            if (std::filesystem::exists(withExtension) && std::filesystem::is_regular_file(withExtension)) {
                return std::filesystem::absolute(withExtension);
            }
        }
    }

    if (std::filesystem::exists(rawPath) && std::filesystem::is_directory(rawPath)) {
        for (const char* entryName : {"main.rq", "main.rqio"}) {
            const std::filesystem::path mainFile = rawPath / entryName;
            if (std::filesystem::exists(mainFile) && std::filesystem::is_regular_file(mainFile)) {
                return std::filesystem::absolute(mainFile);
            }
        }
    }

    return std::nullopt;
}

std::optional<std::filesystem::path> resolveSiblingBundlePath(const std::filesystem::path& exePath) {
    if (exePath.empty()) {
        return std::nullopt;
    }

    const std::filesystem::path candidate = exePath.parent_path() / (exePath.stem().string() + ".rqb");
    if (std::filesystem::exists(candidate) && std::filesystem::is_regular_file(candidate)) {
        return std::filesystem::absolute(candidate);
    }

    return std::nullopt;
}

std::string readTextFile(const std::filesystem::path& path) {
    std::ifstream input(path, std::ios::binary);
    if (!input) {
        return "";
    }
    std::ostringstream buffer;
    buffer << input.rdbuf();
    return buffer.str();
}

std::optional<std::string> findJsonStringValue(const std::string& json, const std::string& key) {
    const std::regex pattern("\"" + key + "\"\\s*:\\s*\"([^\"]*)\"");
    std::smatch match;
    if (std::regex_search(json, match, pattern) && match.size() >= 2) {
        return match[1].str();
    }
    return std::nullopt;
}

std::string jsonEscape(const std::string& value) {
    std::string escaped;
    for (char ch : value) {
        if (ch == '\\') escaped += "\\\\";
        else if (ch == '"') escaped += "\\\"";
        else escaped += ch;
    }
    return escaped;
}

void writeTextFile(const std::filesystem::path& path, const std::string& content) {
    const auto parent = path.parent_path();
    if (!parent.empty()) {
        std::filesystem::create_directories(parent);
    }

    std::ofstream output(path, std::ios::binary | std::ios::trunc);
    if (!output) {
        throw std::runtime_error("Cannot write file: " + path.string());
    }
    output << content;
}

void copyBinaryFile(const std::filesystem::path& from, const std::filesystem::path& to) {
    const auto parent = to.parent_path();
    if (!parent.empty()) {
        std::filesystem::create_directories(parent);
    }
    std::filesystem::copy_file(from, to, std::filesystem::copy_options::overwrite_existing);
}

void createStarterProject(const std::filesystem::path& requestedRoot) {
    const std::filesystem::path projectRoot = requestedRoot.empty()
        ? std::filesystem::current_path()
        : std::filesystem::absolute(requestedRoot);
    const std::string projectName = projectRoot.filename().empty()
        ? std::string("rayquiro-app")
        : projectRoot.filename().string();

    const std::filesystem::path projectFile = projectRoot / "rqio.json";
    const std::filesystem::path mainFile = projectRoot / "main.rq";
    const std::filesystem::path gitignoreFile = projectRoot / ".gitignore";

    if (std::filesystem::exists(projectFile)) {
        throw std::runtime_error("The target directory already contains rqio.json.");
    }

    std::filesystem::create_directories(projectRoot);
    std::filesystem::create_directories(projectRoot / ".rqio");

    writeTextFile(
        projectFile,
        "{\n"
        "  \"name\": \"" + jsonEscape(projectName) + "\",\n"
        "  \"version\": \"0.1.0\",\n"
        "  \"entry\": \"main.rq\"\n"
        "}\n");

    if (!std::filesystem::exists(mainFile)) {
        writeTextFile(
            mainFile,
            "fn main() {\n"
            "    println(\"Welcome to RayQuiro 1.5!\");\n"
            "    println(\"Project: " + projectName + "\");\n"
            "}\n\n"
            "main();\n");
    }

    if (!std::filesystem::exists(gitignoreFile)) {
        writeTextFile(
            gitignoreFile,
            ".rqio/\n"
            ".rq_modules/\n"
            "build/\n"
            "*.exe\n"
            "*.o\n"
            "*.dll\n"
            "*.so\n"
            "*.dylib\n");
    }

    Log::status("Created", "RayQuiro project at " + projectRoot.string());
    Log::info("Run with: rqio run main.rq (or simply 'rqio')");
}

ProjectConfig loadProjectConfig(const std::filesystem::path& startPath) {
    std::filesystem::path cursor = std::filesystem::absolute(startPath);
    if (!std::filesystem::is_directory(cursor)) {
        cursor = cursor.parent_path();
    }

    while (!cursor.empty()) {
        const std::filesystem::path rqioConfig = cursor / "rqio.json";
        const std::filesystem::path legacyConfig = cursor / "rqproject.json";
        std::filesystem::path configPath;
        if (std::filesystem::exists(rqioConfig) && std::filesystem::is_regular_file(rqioConfig)) {
            configPath = rqioConfig;
        } else if (std::filesystem::exists(legacyConfig) && std::filesystem::is_regular_file(legacyConfig)) {
            configPath = legacyConfig;
        }

        if (!configPath.empty()) {
            ProjectConfig config;
            config.found = true;
            config.projectRoot = cursor;
            const std::string json = readTextFile(configPath);
            config.buildDir = findJsonStringValue(json, "build_dir").value_or("build");
            const std::string entry = findJsonStringValue(json, "entry").value_or("main.rq");
            config.entryPath = std::filesystem::absolute(cursor / entry);
            return config;
        }

        if (cursor == cursor.root_path() || cursor.parent_path() == cursor) {
            break;
        }
        cursor = cursor.parent_path();
    }

    ProjectConfig fallback;
    fallback.projectRoot = std::filesystem::is_directory(startPath)
        ? std::filesystem::absolute(startPath)
        : std::filesystem::absolute(startPath).parent_path();
    fallback.entryPath = fallback.projectRoot / "main.rq";
    return fallback;
}

CliOptions parseArguments(int argc, char* argv[]) {
    if (argc < 2) {
        return CliOptions{};
    }

    CliOptions options;
    int index = 1;
    const std::string first = argv[index];

    if (first == "help" || first == "--help" || first == "-h") {
        options.mode = CliMode::Help;
        return options;
    }
    if (first == "version" || first == "--version" || first == "-v") {
        options.mode = CliMode::Version;
        return options;
    }
    if (first == "repl") {
        options.mode = CliMode::Repl;
        return options;
    }
    if (first == "init") {
        options.mode = CliMode::Init;
        if (argc >= 3) {
            options.initPath = argv[2];
            if (argc > 3) throw std::runtime_error("Usage: rqio init [project-folder]");
        } else {
            options.initPath = "";
        }
        return options;
    }
    if (first == "test") {
        options.mode = CliMode::Test;
        ++index;
        while (index < argc) {
            std::string arg = argv[index];
            if (arg == "--build" || arg == "--native") {
                options.testNative = true;
            } else if (arg == "--tcc") {
                options.useTCC = true;
            } else if (arg == "--llvm") {
                options.useLLVM = true;
            } else if (arg == "--json") {
                options.testJson = true;
            } else if (arg == "--filter" && index + 1 < argc) {
                options.testFilter = argv[++index];
            } else if (arg.rfind("--filter=", 0) == 0) {
                options.testFilter = arg.substr(9);
            } else if (!arg.empty() && arg[0] != '-') {
                options.inputPath = arg;
            }
            ++index;
        }
        return options;
    }
    if (first == "module" || first == "mod") {
        options.mode = CliMode::ModuleManage;
        ++index;
        if (index < argc) {
            options.moduleAction = argv[index++];
        } else {
            options.moduleAction = "list";
        }
        for (; index < argc; ++index) {
            std::string arg = argv[index];
            if (arg == "--local") {
                options.localInstall = true;
            } else if (options.moduleName.empty() && !arg.empty() && arg[0] != '-') {
                options.moduleName = arg;
            }
        }
        return options;
    }
    if (first == "check") {
        options.mode = CliMode::Check;
        ++index;
        if (index < argc) {
            options.inputPath = argv[index];
        }
        return options;
    }
    if (first == "ffi-gen" || first == "gen-ffi") {
        options.mode = CliMode::FfiGen;
        ++index;
        while (index < argc) {
            std::string arg = argv[index];
            if ((arg == "-o" || arg == "--out") && index + 1 < argc) {
                options.outExePath = argv[++index];
            } else if (!arg.empty() && arg[0] != '-') {
                options.inputPath = arg;
            }
            ++index;
        }
        return options;
    }
    if (first == "cc") {
        options.mode = CliMode::CCompile;
        for (int i = 2; i < argc; ++i) {
            options.scriptArgs.push_back(argv[i]);
        }
        return options;
    }
    if (first == "self-update") {
        options.mode = CliMode::SelfUpdate;
        ++index;
        if (index < argc && std::string(argv[index]) == "check") {
            options.checkOnly = true;
        }
        return options;
    }
    if (first == "install") {
        ++index;

        std::string spec;
        for (; index < argc; ++index) {
            const std::string arg = argv[index];
            if (arg == "--local") { options.localInstall = true; continue; }
            if (spec.empty()) { spec = arg; continue; }
            throw std::runtime_error("Too many arguments for 'install'.");
        }
        if (spec.empty()) {

            options.mode = CliMode::PackageInstall;
        } else {

            options.mode = CliMode::FrameworkInstall;
            options.approvedRegistryOnly = true;
            options.frameworkSpec = spec;
        }
        return options;
    }
    if (first == "framework") {
        options.mode = CliMode::FrameworkInstall;
        index += 1;
        if (index >= argc || std::string(argv[index]) != "install") {
            throw std::runtime_error("Supported framework command: rqio framework install <owner/repo|name>");
        }
        ++index;
        for (; index < argc; ++index) {
            const std::string arg = argv[index];
            if (arg == "--local") {
                options.localInstall = true;
                continue;
            }
            if (options.frameworkSpec.empty()) {
                options.frameworkSpec = arg;
                continue;
            }
            throw std::runtime_error("Too many arguments for 'framework install'.");
        }
        if (options.frameworkSpec.empty()) {
            throw std::runtime_error("Expected a framework name or repo after 'framework install'.");
        }
        return options;
    }
    if (first == "add") {
        options.mode = CliMode::PackageAdd;
        for (int i = 2; i < argc; ++i) {
            const std::string a = argv[i];
            if (a == "--local") { options.localInstall = true; continue; }
            if (options.packageSpec.empty()) { options.packageSpec = a; continue; }
        }
        if (options.packageSpec.empty())
            throw std::runtime_error("Usage: rqio add <name|user/repo[@branch]> [--local]");
        return options;
    }
    if (first == "remove" || first == "rm") {
        options.mode = CliMode::PackageRemove;
        for (int i = 2; i < argc; ++i) {
            const std::string a = argv[i];
            if (a == "--local") { options.localInstall = true; continue; }
            if (options.packageName.empty()) { options.packageName = a; continue; }
        }
        if (options.packageName.empty())
            throw std::runtime_error("Usage: rqio remove <package-name> [--local]");
        return options;
    }
    if (first == "list" || first == "ls") {
        options.mode = CliMode::PackageList;
        for (int i = 2; i < argc; ++i) {
            const std::string a = argv[i];
            if (a == "--global") { options.globalOnly = true; continue; }
            if (a == "--local") { options.localInstall = true; continue; }
        }
        return options;
    }
    if (first == "run") {
        options.mode = CliMode::Run;
        ++index;
    } else if (first == "debug" || first == "dap") {
        options.mode = CliMode::Debug;
        ++index;
    } else if (first == "bundle" || first == "build-vm") {
        options.mode = CliMode::Bundle;
        ++index;
    } else if (first == "build") {
        options.mode = CliMode::Build;
        ++index;
    } else if (first == "pack") {
        options.mode = CliMode::Pack;
        ++index;
    } else if (first == "fmt" || first == "format") {
        options.mode = CliMode::Format;
        ++index;
    } else if (first == "lsp") {
        options.mode = CliMode::Lsp;
        return options;
    }

    for (int i = index; i < argc; ++i) {
        const std::string arg = argv[i];

        if (arg == "--") {
            for (int j = i + 1; j < argc; ++j) {
                options.scriptArgs.push_back(argv[j]);
            }
            break;
        }

        if (arg == "--check" && options.mode == CliMode::Format) {
            options.formatCheck = true;
            continue;
        }

        if (arg == "-o" && i + 1 < argc) {
            const std::filesystem::path outPath = argv[++i];
            if (options.mode == CliMode::Pack || options.mode == CliMode::Bundle) {
                options.outBundlePath = outPath;
            } else {
                options.outExePath = outPath;
            }
            continue;
        }
        if (arg == "--vm") {
            options.preferVm = true;
            continue;
        }
        if (arg == "--legacy") {
            Log::warn("--legacy interpreter is deprecated in RayQuiro 1.5; running on Bytecode VM.");
            continue;
        }
        if (arg == "--watch" || arg == "-w") {
            options.watchMode = true;
            continue;
        }
        if (arg == "--port" && i + 1 < argc) {
            options.dapPort = std::stoi(argv[++i]);
            continue;
        }
        if (arg == "--release") {
            options.releaseMode = true;
            continue;
        }
        if (arg == "--debug") {
            options.debugBuild = true;
            continue;
        }
        if (arg == "--no-llvm") {
            options.noLLVM = true;
            continue;
        }
        if (arg == "--tcc") {
            options.useTCC = true;
            continue;
        }
        if (arg == "--llvm") {
            options.useLLVM = true;
            continue;
        }
        if (arg == "--emit-llvm") {
            options.emitLLVM = true;
            options.useLLVM = true;
            continue;
        }
        if (arg == "--target" && i + 1 < argc) {
            std::string t = argv[++i];
            if (t == "linux-x64" || t == "linux64") options.targetTriple = "x86_64-unknown-linux-gnu";
            else if (t == "linux-arm64" || t == "linux-aarch64") options.targetTriple = "aarch64-unknown-linux-gnu";
            else if (t == "windows-x64" || t == "win-x64" || t == "win64") options.targetTriple = "x86_64-pc-windows-gnu";
            else if (t == "macos-arm64" || t == "darwin-arm64") options.targetTriple = "arm64-apple-darwin";
            else if (t == "macos-x64" || t == "darwin-x64") options.targetTriple = "x86_64-apple-darwin";
            else options.targetTriple = t;
            continue;
        }
        if (arg.rfind("--target=", 0) == 0) {
            std::string t = arg.substr(9);
            if (t == "linux-x64" || t == "linux64") options.targetTriple = "x86_64-unknown-linux-gnu";
            else if (t == "linux-arm64" || t == "linux-aarch64") options.targetTriple = "aarch64-unknown-linux-gnu";
            else if (t == "windows-x64" || t == "win-x64" || t == "win64") options.targetTriple = "x86_64-pc-windows-gnu";
            else if (t == "macos-arm64" || t == "darwin-arm64") options.targetTriple = "arm64-apple-darwin";
            else if (t == "macos-x64" || t == "darwin-x64") options.targetTriple = "x86_64-apple-darwin";
            else options.targetTriple = t;
            continue;
        }

        if (!options.inputPath.empty() && arg.rfind("--", 0) != 0 && arg.rfind("-", 0) != 0) {
            options.scriptArgs.push_back(arg);
            continue;
        }

        const auto resolved = resolveScriptPath(arg);
        if (!resolved.has_value()) {
            if (!options.inputPath.empty()) {
                options.scriptArgs.push_back(arg);
                continue;
            }
            throw std::runtime_error("Cannot find script: " + arg);
        }
        options.inputPath = resolved.value();
    }

    return options;
}

BuildOptions makeBuildOptions(
    const CliOptions& cliOptions,
    const std::filesystem::path& repoRoot,
    const ProjectConfig& projectConfig
) {
    auto makeTransientCppPath = [&](const std::filesystem::path& inputPath) {
        const auto timestamp = std::chrono::high_resolution_clock::now().time_since_epoch().count();
#ifdef _WIN32
        const auto processId = static_cast<unsigned long long>(GetCurrentProcessId());
#else
        const auto processId = static_cast<unsigned long long>(std::hash<std::thread::id>{}(std::this_thread::get_id()));
#endif
        const std::filesystem::path tempDir = std::filesystem::temp_directory_path() / "rayquiro";
        std::filesystem::create_directories(tempDir);
        return tempDir / (inputPath.stem().string() + "-" + std::to_string(processId) + "-" + std::to_string(timestamp) + ".generated.cpp");
    };

    auto resolveRuntimeIncludePath = [&](const std::filesystem::path& exeRoot) {
        const std::vector<std::filesystem::path> candidates = {
            exeRoot / "include" / "rayquiro",
            exeRoot.parent_path() / "include" / "rayquiro",
            std::filesystem::current_path() / "include" / "rayquiro",
            std::filesystem::current_path().parent_path() / "include" / "rayquiro",
            exeRoot / "rayquiro",
            exeRoot.parent_path() / "rayquiro"
        };

        for (const auto& candidate : candidates) {
            if (std::filesystem::exists(candidate / "rte_api.h") &&
                std::filesystem::exists(candidate / "RuntimeEmitter.h")) {
                return std::filesystem::absolute(candidate);
            }
        }

        return std::filesystem::absolute(exeRoot / "include" / "rayquiro");
    };

    BuildOptions options;
    options.inputPath = cliOptions.inputPath;
    const std::filesystem::path buildDir = projectConfig.projectRoot / projectConfig.buildDir;
    std::filesystem::create_directories(buildDir);
    options.outputCppPath = makeTransientCppPath(cliOptions.inputPath);
    options.outputExePath = cliOptions.outExePath.empty()
        ? buildDir / (cliOptions.inputPath.stem().string() + ".exe")
        : std::filesystem::absolute(cliOptions.outExePath);
    if (!options.outputCppPath.parent_path().empty()) {
        std::filesystem::create_directories(options.outputCppPath.parent_path());
    }
    if (!options.outputExePath.parent_path().empty()) {
        std::filesystem::create_directories(options.outputExePath.parent_path());
    }
    options.runtimeIncludePath = resolveRuntimeIncludePath(repoRoot);
    options.releaseMode = cliOptions.releaseMode;
    options.debugBuild  = cliOptions.debugBuild;
    return options;
}

void cleanupGeneratedCppArtifacts(const std::filesystem::path& buildDir) {
    if (!std::filesystem::exists(buildDir) || !std::filesystem::is_directory(buildDir)) {
        return;
    }

    for (const auto& entry : std::filesystem::directory_iterator(buildDir)) {
        if (!entry.is_regular_file()) {
            continue;
        }
        const auto& path = entry.path();
        if (path.extension() == ".cpp" && path.filename().string().find(".generated.cpp") != std::string::npos) {
            std::error_code ignore;
            std::filesystem::remove(path, ignore);
        }
    }
}

std::filesystem::path makeBundlePath(
    const CliOptions& cliOptions,
    const ProjectConfig& projectConfig
) {
    if (!cliOptions.outBundlePath.empty()) {
        const std::filesystem::path outPath = std::filesystem::absolute(cliOptions.outBundlePath);
        if (!outPath.parent_path().empty()) {
            std::filesystem::create_directories(outPath.parent_path());
        }
        return outPath;
    }

    const std::filesystem::path buildDir = projectConfig.projectRoot / projectConfig.buildDir;
    std::filesystem::create_directories(buildDir);
    return buildDir / (cliOptions.inputPath.stem().string() + ".rqb");
}

std::filesystem::path makeBundleDir(
    const CliOptions& cliOptions,
    const ProjectConfig& projectConfig
) {
    if (!cliOptions.outBundlePath.empty()) {
        const std::filesystem::path outPath = std::filesystem::absolute(cliOptions.outBundlePath);
        if (!outPath.parent_path().empty()) {
            std::filesystem::create_directories(outPath.parent_path());
        }
        return outPath;
    }

    const std::filesystem::path buildDir = projectConfig.projectRoot / projectConfig.buildDir;
    std::filesystem::create_directories(buildDir);
    return buildDir / (cliOptions.inputPath.stem().string() + "-bundle");
}

static std::vector<std::string> g_scriptArgs;

int runVmProgram(const BytecodeProgram& program) {
    VM vm;
    vm.setBuiltinHandler([](const std::string& name, const std::vector<VMValue>& args) -> std::optional<VMValue> {
        if (name == "process.args") {
            VMValue::Array items;
            for (const auto& a : g_scriptArgs) {
                items.push_back(VMValue(a));
            }
            return VMValue(items);
        }
        return VM::callDefaultBuiltin(name, args);
    });
    (void)vm.run(program);
    return 0;
}

void buildVmBundle(
    const std::filesystem::path& cliExePath,
    const CliOptions& cliOptions,
    const ProjectConfig& projectConfig
) {
    auto resolved = Compiler::resolveForExecution(cliOptions.inputPath);
    if (!BytecodeCompiler::supports(
        *resolved.program,
        resolved.builtinNamespaceAliases,
        resolved.builtinSymbolAliases)) {
        throw std::runtime_error("This script uses features that are not yet supported by the VM bundle builder.");
    }

    const BytecodeProgram program = BytecodeCompiler::compile(
        *resolved.program,
        resolved.builtinNamespaceAliases,
        resolved.builtinSymbolAliases);

    const std::filesystem::path bundleDir = makeBundleDir(cliOptions, projectConfig);
    std::filesystem::create_directories(bundleDir);

    const std::string appName = cliOptions.inputPath.stem().string();
    const std::filesystem::path bundledExePath = bundleDir / (appName + ".exe");
    const std::filesystem::path bundledBytecodePath = bundleDir / (appName + ".rqb");
    const std::filesystem::path launcherPath = bundleDir / "run.bat";
    const std::filesystem::path readmePath = bundleDir / "README.txt";

    BytecodePackage::writeToFile(program, bundledBytecodePath);
    copyBinaryFile(cliExePath, bundledExePath);

    writeTextFile(
        launcherPath,
        "@echo off\r\n"
        "setlocal\r\n"
        "\"%~dp0" + appName + ".exe\"\r\n");

    writeTextFile(
        readmePath,
        "RayQuiro VM Bundle\r\n"
        "===================\r\n\r\n"
        "Run `" + appName + ".exe` or `run.bat`.\r\n"
        "This bundle contains obfuscated RayQuiro bytecode in `" + appName + ".rqb`.\r\n"
        "The original `.rq` source file is not required to run this app.\r\n");

    Log::status("Bundled", bundleDir.string());
}

int runExecutable(const std::filesystem::path& exePath, const std::filesystem::path& workingDir) {
#ifdef _WIN32
    STARTUPINFOA startupInfo = {};
    startupInfo.cb = sizeof(startupInfo);
    PROCESS_INFORMATION processInfo = {};

    std::string commandLine = "\"" + exePath.string() + "\"";
    std::vector<char> mutableCommand(commandLine.begin(), commandLine.end());
    mutableCommand.push_back('\0');

    const BOOL created = CreateProcessA(
        nullptr,
        mutableCommand.data(),
        nullptr,
        nullptr,
        FALSE,
        0,
        nullptr,
        workingDir.string().c_str(),
        &startupInfo,
        &processInfo);
    if (!created) {
        return 1;
    }

    WaitForSingleObject(processInfo.hProcess, INFINITE);
    DWORD exitCode = 1;
    GetExitCodeProcess(processInfo.hProcess, &exitCode);
    CloseHandle(processInfo.hThread);
    CloseHandle(processInfo.hProcess);
    return static_cast<int>(exitCode);
#else
    const std::string command = "\"" + exePath.string() + "\"";
    const std::filesystem::path previous = std::filesystem::current_path();
    std::filesystem::current_path(workingDir);
    const int code = std::system(command.c_str());
    std::filesystem::current_path(previous);
    return code;
#endif
}

int runTestSuite(const CliOptions& cliOptions, const ProjectConfig& projectConfig, const std::filesystem::path& exePath) {
    std::vector<std::filesystem::path> testFiles;

    if (!cliOptions.inputPath.empty()) {
        std::filesystem::path target = std::filesystem::absolute(cliOptions.inputPath);
        if (std::filesystem::is_regular_file(target)) {
            testFiles.push_back(target);
        } else if (std::filesystem::is_directory(target)) {
            for (const auto& entry : std::filesystem::recursive_directory_iterator(target)) {
                if (entry.is_regular_file() && entry.path().extension() == ".rq") {
                    std::string fname = entry.path().filename().string();
                    if (fname.find("_test.rq") != std::string::npos || fname.find("test_") != std::string::npos || target.filename() == "tests") {
                        testFiles.push_back(entry.path());
                    }
                }
            }
        } else {
            throw std::runtime_error("Test target path does not exist: " + target.string());
        }
    } else {
        std::filesystem::path testsDir = projectConfig.projectRoot / "tests";
        if (std::filesystem::exists(testsDir) && std::filesystem::is_directory(testsDir)) {
            for (const auto& entry : std::filesystem::recursive_directory_iterator(testsDir)) {
                if (entry.is_regular_file() && entry.path().extension() == ".rq") {
                    testFiles.push_back(entry.path());
                }
            }
        } else {
            for (const auto& entry : std::filesystem::recursive_directory_iterator(projectConfig.projectRoot)) {
                if (entry.is_regular_file() && entry.path().extension() == ".rq") {
                    std::string fname = entry.path().filename().string();
                    if (fname.find("_test.rq") != std::string::npos || fname.find("test_") != std::string::npos) {
                        testFiles.push_back(entry.path());
                    }
                }
            }
        }
    }

    if (!cliOptions.testFilter.empty()) {
        std::vector<std::filesystem::path> filtered;
        for (const auto& f : testFiles) {
            if (f.filename().string().find(cliOptions.testFilter) != std::string::npos ||
                f.generic_string().find(cliOptions.testFilter) != std::string::npos) {
                filtered.push_back(f);
            }
        }
        testFiles = std::move(filtered);
    }

    std::sort(testFiles.begin(), testFiles.end());

    if (!cliOptions.testJson) {
        std::cout << "\033[1;36m[RayQuiro Test Runner v" << kRayQuiroVersion << (cliOptions.testNative ? " (Native Compiler Mode)" : " (Bytecode VM Mode)") << "]\033[0m\n";
        if (testFiles.empty()) {
            std::cout << "No tests found.\n";
            return 0;
        }
        std::cout << "Discovered " << testFiles.size() << " test file(s):\n\n";
    } else if (testFiles.empty()) {
        std::cout << "{\"passed\":0,\"failed\":0,\"total\":0,\"duration_ms\":0,\"tests\":[]}\n";
        return 0;
    }

    size_t passed = 0;
    size_t failed = 0;
    std::ostringstream jsonItems;
    bool firstJson = true;
    auto totalStart = std::chrono::high_resolution_clock::now();

    for (const auto& testFile : testFiles) {
        std::filesystem::path relPath;
        try {
            relPath = std::filesystem::relative(testFile, projectConfig.projectRoot);
        } catch (...) {
            relPath = testFile;
        }

        auto start = std::chrono::high_resolution_clock::now();
        bool ok = true;
        std::string errorMsg;

        try {
            if (cliOptions.testNative) {
                CliOptions bOpt = cliOptions;
                bOpt.inputPath = testFile;
                std::filesystem::path exeRoot = exePath.parent_path();
                BuildOptions buildOptions = makeBuildOptions(bOpt, exeRoot, projectConfig);
                Compiler compiler;
                BuildResult result = compiler.compile(buildOptions);
                int buildCode = compiler.buildExecutable(result);
                std::error_code ignore;
                std::filesystem::remove(result.outputCppPath, ignore);
                if (buildCode != 0) {
                    throw std::runtime_error("Native compile failed with code " + std::to_string(buildCode));
                }
                int runCode = std::system(("\"" + result.outputExePath.string() + "\"").c_str());
                std::filesystem::remove(result.outputExePath, ignore);
                if (runCode != 0) {
                    throw std::runtime_error("Native execution exited with status code " + std::to_string(runCode));
                }
            } else {
                auto resolved = Compiler::resolveForExecution(testFile);
                if (BytecodeCompiler::supports(
                        *resolved.program,
                        resolved.builtinNamespaceAliases,
                        resolved.builtinSymbolAliases)) {
                    try {
                        const auto program = BytecodeCompiler::compile(
                            *resolved.program,
                            resolved.builtinNamespaceAliases,
                            resolved.builtinSymbolAliases);
                        int vmCode = runVmProgram(program);
                        if (vmCode != 0) {
                            throw std::runtime_error("Test exited with status code " + std::to_string(vmCode));
                        }
                    } catch (const std::exception& vmErr) {
                        Interpreter interpreter(
                            projectConfig.projectRoot,
                            exePath,
                            resolved.builtinNamespaceAliases,
                            resolved.builtinSymbolAliases);
                        int code = interpreter.run(*resolved.program);
                        if (code != 0) {
                            throw std::runtime_error("Test exited with status code " + std::to_string(code));
                        }
                    }
                } else {
                    Interpreter interpreter(
                        projectConfig.projectRoot,
                        exePath,
                        resolved.builtinNamespaceAliases,
                        resolved.builtinSymbolAliases);
                    int code = interpreter.run(*resolved.program);
                    if (code != 0) {
                        throw std::runtime_error("Test exited with status code " + std::to_string(code));
                    }
                }
            }
        } catch (const std::exception& e) {
            ok = false;
            errorMsg = e.what();
        } catch (...) {
            ok = false;
            errorMsg = "Unknown error occurred during test execution";
        }

        auto end = std::chrono::high_resolution_clock::now();
        double elapsedMs = std::chrono::duration<double, std::milli>(end - start).count();

        if (cliOptions.testJson) {
            if (!firstJson) jsonItems << ",";
            firstJson = false;
            jsonItems << "{\"file\":\"" << RayQuiroCliServices::jsonEscape(relPath.generic_string())
                      << "\",\"status\":\"" << (ok ? "pass" : "fail")
                      << "\",\"duration_ms\":" << std::fixed << std::setprecision(2) << elapsedMs;
            if (!ok) {
                jsonItems << ",\"error\":\"" << RayQuiroCliServices::jsonEscape(errorMsg) << "\"";
            }
            jsonItems << "}";
            if (ok) passed++;
            else failed++;
        } else if (ok) {
            std::cout << "  \033[1;32m[PASS]\033[0m " << relPath.string() << " (" << std::fixed << std::setprecision(1) << elapsedMs << "ms)\n";
            passed++;
        } else {
            std::cout << "  \033[1;31m[FAIL]\033[0m " << relPath.string() << " (" << std::fixed << std::setprecision(1) << elapsedMs << "ms)\n";
            std::cout << "         \033[31m" << errorMsg << "\033[0m\n";
            failed++;
        }
    }

    auto totalEnd = std::chrono::high_resolution_clock::now();
    double totalMs = std::chrono::duration<double, std::milli>(totalEnd - totalStart).count();

    if (cliOptions.testJson) {
        std::cout << "{\"passed\":" << passed
                  << ",\"failed\":" << failed
                  << ",\"total\":" << testFiles.size()
                  << ",\"duration_ms\":" << std::fixed << std::setprecision(2) << totalMs
                  << ",\"tests\":[" << jsonItems.str() << "]}\n";
        return failed > 0 ? 1 : 0;
    }

    std::cout << "\n============================================================\n";
    if (failed == 0) {
        std::cout << "\033[1;32mTESTS PASSED:\033[0m " << passed << " passed, 0 failed (total " << testFiles.size() << ") in " << std::fixed << std::setprecision(1) << totalMs << "ms\n";
    } else {
        std::cout << "\033[1;31mTESTS FAILED:\033[0m " << passed << " passed, " << failed << " failed (total " << testFiles.size() << ") in " << std::fixed << std::setprecision(1) << totalMs << "ms\n";
    }
    std::cout << "============================================================\n";

    return failed > 0 ? 1 : 0;
}
}

int main(int argc, char* argv[]) {
    Log::init();
    CliOptions cliOptions;
    try {
        const std::filesystem::path exePath = getExecutablePath(argv[0]);
        const std::filesystem::path exeRoot = exePath.parent_path();
        cliOptions = parseArguments(argc, argv);
        if (argc < 2 && cliOptions.inputPath.empty()) {
            if (const auto siblingBundle = resolveSiblingBundlePath(exePath)) {
                cliOptions.mode = CliMode::Run;
                cliOptions.inputPath = *siblingBundle;
            }
        }
        ProjectConfig projectConfig = loadProjectConfig(
            cliOptions.inputPath.empty() ? std::filesystem::current_path() : cliOptions.inputPath);

        if (cliOptions.mode == CliMode::Repl) {
            Interpreter interpreter(
                projectConfig.projectRoot, exePath, {}, {});
            return Repl::run(interpreter);
        }

        if (argc < 2 && cliOptions.inputPath.empty()) {
            if (projectConfig.found && std::filesystem::exists(projectConfig.entryPath) && std::filesystem::is_regular_file(projectConfig.entryPath)) {
                cliOptions.mode = CliMode::Run;
                cliOptions.inputPath = std::filesystem::absolute(projectConfig.entryPath);
            } else {
                Interpreter interpreter(
                    projectConfig.projectRoot, exePath, {}, {});
                return Repl::run(interpreter);
            }
        }

        if ((cliOptions.mode == CliMode::Run || cliOptions.mode == CliMode::Pack || cliOptions.mode == CliMode::Bundle || cliOptions.mode == CliMode::Build || cliOptions.mode == CliMode::Format) &&
            cliOptions.inputPath.empty()) {
            if (std::filesystem::exists(projectConfig.entryPath) && std::filesystem::is_regular_file(projectConfig.entryPath)) {
                cliOptions.inputPath = std::filesystem::absolute(projectConfig.entryPath);
            } else {
                throw std::runtime_error("No input script was provided and rqio.json entry was not found.");
            }
        }

        if (!cliOptions.inputPath.empty()) {
            projectConfig = loadProjectConfig(cliOptions.inputPath);
        }

        if (cliOptions.mode == CliMode::Help) {
            printHelp();
            return 0;
        }
        if (cliOptions.mode == CliMode::Version) {
#ifdef RQIO_LITE
            std::cout << "RayQuiro " << kRayQuiroVersion << " (lite)" << std::endl;
#else
            std::cout << "RayQuiro " << kRayQuiroVersion << std::endl;
#endif
            return 0;
        }
        if (cliOptions.mode == CliMode::Init) {
            createStarterProject(cliOptions.initPath);
            return 0;
        }

        const std::filesystem::path pkgRoot = projectConfig.found
            ? projectConfig.projectRoot
            : std::filesystem::current_path();

        if (cliOptions.mode == CliMode::PackageInit) {
            RayQuiroCliServices::initProject(pkgRoot);
            return 0;
        }
        if (cliOptions.mode == CliMode::PackageAdd) {
            if (cliOptions.packageSpec.empty()) {
                throw std::runtime_error("Usage: rqio add <name|user/repo[@branch]> [--local]");
            }
            RayQuiroCliServices::addPackage(cliOptions.packageSpec, pkgRoot,
                                            cliOptions.localInstall);
            return 0;
        }
        if (cliOptions.mode == CliMode::PackageInstall) {
            RayQuiroCliServices::installAllPackages(pkgRoot);
            return 0;
        }
        if (cliOptions.mode == CliMode::PackageRemove) {
            if (cliOptions.packageName.empty()) {
                throw std::runtime_error("Usage: rqio remove <package-name> [--local]");
            }
            RayQuiroCliServices::removePackage(cliOptions.packageName, pkgRoot,
                                               cliOptions.localInstall);
            return 0;
        }
        if (cliOptions.mode == CliMode::PackageList) {
            bool showGlobal = !cliOptions.localInstall || cliOptions.globalOnly;
            bool showLocal  = !cliOptions.globalOnly  || cliOptions.localInstall;
            if (cliOptions.globalOnly && !cliOptions.localInstall) showLocal = false;
            if (cliOptions.localInstall && !cliOptions.globalOnly) showGlobal = false;
            RayQuiroCliServices::listInstalledPackages(pkgRoot, showGlobal, showLocal);
            return 0;
        }

        if (cliOptions.mode != CliMode::Help &&
            cliOptions.mode != CliMode::Version &&
            cliOptions.mode != CliMode::Init &&
            cliOptions.mode != CliMode::SelfUpdate) {
            if (RayQuiroCliServices::shouldCheckForUpdates()) {
                const auto updateRes = RayQuiroCliServices::checkForUpdatesQuietly(kRayQuiroVersion);
                if (updateRes.hasUpdate) {
                    Log::info(std::string("A new version is available: ") + kRayQuiroVersion + " -> " + updateRes.remoteVersion);
                    std::cout << "Would you like to install the update now? [y/N]: ";
                    std::string response;
                    if (std::getline(std::cin, response)) {

                        response.erase(0, response.find_first_not_of(" \t\r\n"));
                        response.erase(response.find_last_not_of(" \t\r\n") + 1);
                        if (response == "y" || response == "Y") {
                            Log::status("Updating", "downloading update...");
                            const std::string relaunchCmd = rebuildCommandLine(argc, argv);
                            int code = RayQuiroCliServices::selfUpdate(exePath, kRayQuiroVersion, false, relaunchCmd);
                            if (code == 0) {
                                Log::status("Updating", "update scheduled. Restarting...");
                                return 0;
                            }
                        }
                    }
                }
            }
        }

        if (cliOptions.mode == CliMode::FrameworkInstall) {

            if (RayQuiroCliServices::isNativeModuleSpec(cliOptions.frameworkSpec)) {
                const std::filesystem::path installRoot = cliOptions.localInstall
                    ? (projectConfig.projectRoot / ".rq_modules" / "native")
                    : RayQuiroUserPaths::systemModulesRoot();
                return RayQuiroCliServices::installNativeModule(cliOptions.frameworkSpec, installRoot);
            }

            RayQuiroCliServices::addPackage(cliOptions.frameworkSpec, pkgRoot,
                                            cliOptions.localInstall);
            return 0;
        }
        if (cliOptions.mode == CliMode::ModuleManage) {
            const std::filesystem::path installRoot = cliOptions.localInstall
                ? (projectConfig.projectRoot / ".rq_modules" / "native")
                : RayQuiroUserPaths::systemModulesRoot();
            if (cliOptions.moduleAction == "list" || cliOptions.moduleAction == "ls") {
                return RayQuiroCliServices::listNativeModules({
                    exeRoot / "modules",
                    projectConfig.projectRoot / "modules",
                    projectConfig.projectRoot / ".rq_modules" / "native",
                    RayQuiroUserPaths::rqioHome() / "modules",
                    RayQuiroUserPaths::systemModulesRoot()
                });
            }
            if (cliOptions.moduleAction == "install" || cliOptions.moduleAction == "add") {
                if (cliOptions.moduleName.empty()) {
                    throw std::runtime_error("Usage: rqio module install <rayquiro.module> [--local]");
                }
                std::string spec = cliOptions.moduleName;
                if (spec.rfind("rayquiro.", 0) != 0) {
                    spec = "rayquiro." + spec;
                }
                return RayQuiroCliServices::installNativeModule(spec, installRoot);
            }
            if (cliOptions.moduleAction == "remove" || cliOptions.moduleAction == "rm") {
                if (cliOptions.moduleName.empty()) {
                    throw std::runtime_error("Usage: rqio module remove <module> [--local]");
                }
                return RayQuiroCliServices::removeNativeModule(cliOptions.moduleName, installRoot);
            }
            throw std::runtime_error("Usage: rqio module <install|list|remove> [name] [--local]");
        }
        if (cliOptions.mode == CliMode::SelfUpdate) {
            return RayQuiroCliServices::selfUpdate(
                exePath,
                kRayQuiroVersion,
                cliOptions.checkOnly);
        }
        if (cliOptions.mode == CliMode::Format) {
            if (cliOptions.formatCheck) {
                if (!Formatter::checkFile(cliOptions.inputPath)) {
                    Log::error("File is not formatted: " + cliOptions.inputPath.string());
                    return 1;
                }
                Log::status("Formatted", cliOptions.inputPath.string() + " (ok)");
                return 0;
            }
            Formatter::formatFile(cliOptions.inputPath);
            Log::status("Formatted", cliOptions.inputPath.string());
            return 0;
        }
        if (cliOptions.mode == CliMode::Lsp) {
            LSPServer lsp;
            return lsp.run();
        }
        if (cliOptions.mode == CliMode::Check) {
            std::filesystem::path checkTarget = cliOptions.inputPath;
            if (checkTarget.empty()) {
                checkTarget = projectConfig.entryPath;
            }
            if (!std::filesystem::exists(checkTarget)) {
                throw std::runtime_error("Cannot find file to check: " + checkTarget.string());
            }
            const std::string source = readTextFile(checkTarget);
            Lexer lexer(source);
            auto tokens = lexer.tokenize();
            Parser parser(tokens, checkTarget.parent_path().string());
            auto program = parser.parse();
            TypeChecker checker;
            checker.checkProgram(program.get());
            if (checker.hasErrors()) {
                std::cerr << checker.formatDiagnostics(checkTarget.filename().string());
                return 1;
            }
            std::cout << "\033[1;32m[PASS]\033[0m " << checkTarget.filename().string() << " syntax and types validated successfully.\n";
            return 0;
        }
        if (cliOptions.mode == CliMode::FfiGen) {
            if (cliOptions.inputPath.empty()) {
                throw std::runtime_error("Usage: rqio ffi-gen <header.h> [-o output.rq]");
            }
            if (!std::filesystem::exists(cliOptions.inputPath)) {
                throw std::runtime_error("Header file not found: " + cliOptions.inputPath.string());
            }
            std::string headerContent = readTextFile(cliOptions.inputPath);
            std::string baseStem = cliOptions.inputPath.stem().string();
            std::string rqCode = FFIGenerator::generate(headerContent, baseStem);
            std::filesystem::path outPath = cliOptions.outExePath;
            if (outPath.empty()) {
                outPath = cliOptions.inputPath.parent_path() / (baseStem + "_ffi.rq");
            }
            writeTextFile(outPath, rqCode);
            Log::status("Generated", outPath.string());
            return 0;
        }
        if (cliOptions.mode == CliMode::CCompile) {
            std::string tccBin = TCCToolchain::resolveTcc(exePath);
            if (tccBin.empty()) {
                tccBin = "tcc";
            }
            std::string cmd = "\"" + tccBin + "\"";
            for (const auto& a : cliOptions.scriptArgs) {
                if (a.find(' ') != std::string::npos) {
                    cmd += " \"" + a + "\"";
                } else {
                    cmd += " " + a;
                }
            }
#ifdef _WIN32
            return std::system(("cmd /C \"" + cmd + "\"").c_str());
#else
            return std::system(cmd.c_str());
#endif
        }
        if (cliOptions.mode == CliMode::Test) {
            return runTestSuite(cliOptions, projectConfig, exePath);
        }

        if (cliOptions.mode == CliMode::Build) {
            auto resolved = Compiler::resolveForExecution(cliOptions.inputPath);
            if (!BytecodeCompiler::supports(
                    *resolved.program,
                    resolved.builtinNamespaceAliases,
                    resolved.builtinSymbolAliases)) {
                cleanupGeneratedCppArtifacts(projectConfig.projectRoot / projectConfig.buildDir);
                const BuildOptions buildOptions = makeBuildOptions(cliOptions, exeRoot, projectConfig);
                Compiler compiler;
                const BuildResult result = compiler.compile(buildOptions);
                const auto cleanupGeneratedCpp = [&]() {
                    std::error_code ignore;
                    std::filesystem::remove(result.outputCppPath, ignore);
                    cleanupGeneratedCppArtifacts(projectConfig.projectRoot / projectConfig.buildDir);
                };
                const int buildCode = compiler.buildExecutable(result);
                if (buildCode != 0) {
                    cleanupGeneratedCpp();
                    throw std::runtime_error("Compile failed with code " + std::to_string(buildCode));
                }
                cleanupGeneratedCpp();
                Log::status("Finished", result.outputExePath.string());
                return 0;
            }
            const BytecodeProgram program = BytecodeCompiler::compile(
                *resolved.program,
                resolved.builtinNamespaceAliases,
                resolved.builtinSymbolAliases);

            std::filesystem::path outBin = cliOptions.outExePath;
            std::string effectiveTarget = cliOptions.targetTriple;
            if (effectiveTarget == "wasm" || effectiveTarget == "wasm32") {
                effectiveTarget = "wasm32-wasi";
            }
            bool isTargetWasm = (effectiveTarget.find("wasm") != std::string::npos);
            bool isTargetWindows = !isTargetWasm && (effectiveTarget.empty() ?
#ifdef _WIN32
                true
#else
                false
#endif
                : (effectiveTarget.find("windows") != std::string::npos || effectiveTarget.find("win32") != std::string::npos));

            if (outBin.empty()) {
                outBin = cliOptions.inputPath.parent_path() / cliOptions.inputPath.stem();
                if (isTargetWasm) {
                    outBin.replace_extension(".wasm");
                } else if (isTargetWindows) {
                    outBin.replace_extension(".exe");
                }
            }

            std::string optFlags = cliOptions.releaseMode ? "-O3" :
                                   cliOptions.debugBuild  ? "-O0 -g" : "-O2";

            std::filesystem::path srcDir = std::filesystem::absolute(cliOptions.inputPath).parent_path();

#ifdef _WIN32
            auto q = [](const std::filesystem::path& p) {
                return "\"" + p.string() + "\"";
            };
            auto runCmd = [](const std::string& cmd) -> int {
                return std::system(("\"" + cmd + "\"").c_str());
            };
#else
            auto q = [](const std::filesystem::path& p) {
                std::string s = p.string();
                std::string r = "\"";
                for (char c : s) { if (c == '"') r += "\\\""; else r += c; }
                return r + "\"";
            };
            auto runCmd = [](const std::string& cmd) -> int {
                return std::system(cmd.c_str());
            };
#endif

            std::string cc;
            if (isTargetWasm) {
                cc = LLVMToolchain::resolveClang();
                if (cc.empty()) cc = "clang";
            } else if (cliOptions.useTCC) {
                cc = TCCToolchain::resolveTcc(exePath);
                if (cc.empty()) cc = "tcc";
            } else if (cliOptions.useLLVM) {
                cc = LLVMToolchain::resolveClang();
            } else if (cliOptions.releaseMode) {
                cc = LLVMToolchain::resolveClang();
                if (cc.empty()) cc = TCCToolchain::resolveTcc(exePath);
            } else {
                cc = TCCToolchain::resolveTcc(exePath);
                if (cc.empty() && !cliOptions.noLLVM) {
                    cc = LLVMToolchain::resolveClang();
                }
            }

            if (cc.empty()) {
                cc = TCCToolchain::resolveTcc(exePath);
            }
            if (cc.empty()) {
#ifdef _WIN32
                if (std::system("where gcc >nul 2>&1") == 0) cc = "gcc";
                else if (std::system("where clang >nul 2>&1") == 0) cc = "clang";
                else if (std::system("where tcc >nul 2>&1") == 0) cc = "tcc";
#else
                if (std::system("which clang >/dev/null 2>&1") == 0) cc = "clang";
                else if (std::system("which gcc >/dev/null 2>&1") == 0) cc = "gcc";
                else if (std::system("which tcc >/dev/null 2>&1") == 0) cc = "tcc";
#endif
            }

            if (cc.empty()) {
                Log::status("Compiling", cliOptions.inputPath.filename().string() + " (standalone bundle)");
                const std::filesystem::path bundleDir = outBin.parent_path();
                const std::string appName = outBin.stem().string();
                const std::filesystem::path bundledBytecodePath = bundleDir / (appName + ".rqb");
                BytecodePackage::writeToFile(program, bundledBytecodePath);
                copyBinaryFile(exePath, outBin);
                Log::status("Finished", outBin.string());
                return 0;
            }

            if (cliOptions.emitLLVM) {
                std::filesystem::path llFile = cliOptions.outExePath.empty()
                    ? (outBin.parent_path() / (outBin.stem().string() + ".ll"))
                    : (cliOptions.outExePath.extension() == ".ll" ? cliOptions.outExePath : (outBin.parent_path() / (outBin.stem().string() + ".ll")));
                std::string llSrc = LLVMEmitter::emit(program, effectiveTarget);
                {
                    std::ofstream f(llFile);
                    if (!f) throw std::runtime_error("rqio build: cannot write LLVM IR file.");
                    f << llSrc;
                }
                Log::status("Emitted", llFile.string());
                return 0;
            }

            std::string cSrc = CEmitter::emit(program);
            std::filesystem::path cFile = srcDir / "_rqio_tmp.c";
            {
                std::ofstream f(cFile);
                if (!f) throw std::runtime_error("rqio build: cannot write temp C file.");
                f << cSrc;
            }

            std::string platformFlags;
            if (isTargetWindows) {
                platformFlags = " -mconsole";
            }
            bool isTCC = (cc.find("tcc") != std::string::npos);
            bool isLLVM = (cc.find("clang") != std::string::npos);
            std::string targetFlag = (effectiveTarget.empty() || isTCC) ? "" : (" --target=" + effectiveTarget);
            std::string mathFlag = (isTargetWindows || isTargetWasm) ? "" : " -lm ";
            std::string cmd = q(std::filesystem::path(cc))
                + " " + optFlags + platformFlags + targetFlag
                + mathFlag
                + " " + q(cFile)
                + " -o " + q(outBin);

            std::string modeDesc = cliOptions.releaseMode ? "release" : cliOptions.debugBuild ? "debug" : "optimized";
            if (!effectiveTarget.empty() && !isTCC) {
                modeDesc += " -> " + effectiveTarget;
            }
            std::string backendName = isLLVM ? " via LLVM" : isTCC ? " via TinyCC" : " via GCC";
            Log::status("Compiling", cliOptions.inputPath.filename().string()
                + " (" + modeDesc + backendName + ")");

            int ret = runCmd(cmd);
            std::filesystem::remove(cFile);
            if (ret != 0) throw std::runtime_error("Compiler exited with code " + std::to_string(ret));
            Log::status("Finished", outBin.string());
            return 0;
        }

        if (cliOptions.mode == CliMode::Run && cliOptions.inputPath.extension() == ".rqb") {
            return runVmProgram(BytecodePackage::readFromFile(cliOptions.inputPath));
        }

        if (cliOptions.mode == CliMode::Pack) {
            auto resolved = Compiler::resolveForExecution(cliOptions.inputPath);
            if (!BytecodeCompiler::supports(
                *resolved.program,
                resolved.builtinNamespaceAliases,
                resolved.builtinSymbolAliases)) {
                throw std::runtime_error("This script uses features that are not yet supported by the VM packer.");
            }

            const BytecodeProgram program = BytecodeCompiler::compile(
                *resolved.program,
                resolved.builtinNamespaceAliases,
                resolved.builtinSymbolAliases);
            const std::filesystem::path bundlePath = makeBundlePath(cliOptions, projectConfig);
            BytecodePackage::writeToFile(program, bundlePath);
            Log::status("Packed", bundlePath.string());
            return 0;
        }

        if (cliOptions.mode == CliMode::Bundle) {
            buildVmBundle(exePath, cliOptions, projectConfig);
            return 0;
        }

        if (cliOptions.mode == CliMode::Run) {
            auto runOnce = [&]() -> int {
                auto resolved = Compiler::resolveForExecution(cliOptions.inputPath);
                g_scriptArgs = cliOptions.scriptArgs;

                if (BytecodeCompiler::supports(
                        *resolved.program,
                        resolved.builtinNamespaceAliases,
                        resolved.builtinSymbolAliases)) {
                    try {
                        const auto program = BytecodeCompiler::compile(
                            *resolved.program,
                            resolved.builtinNamespaceAliases,
                            resolved.builtinSymbolAliases);
                        return runVmProgram(program);
                    } catch (const std::exception& vmErr) {
                        if (cliOptions.debugBuild || std::getenv("RAYQUIRO_VERBOSE")) {
                            Log::warn(std::string("VM: ") + vmErr.what() + " - falling back to interpreter");
                        }
                    }
                }

                Interpreter interpreter(
                    projectConfig.projectRoot,
                    exePath,
                    resolved.builtinNamespaceAliases,
                    resolved.builtinSymbolAliases);
                interpreter.setProcessArgs(cliOptions.scriptArgs);

                if (interpreter.supports(*resolved.program)) {
                    const std::filesystem::path previousPath = std::filesystem::current_path();
                    std::filesystem::current_path(projectConfig.projectRoot);
                    try {
                        const int code = interpreter.run(*resolved.program);
                        std::filesystem::current_path(previousPath);
                        return code;
                    } catch (...) {
                        std::filesystem::current_path(previousPath);
                        throw;
                    }
                }
                return 0;
            };

            if (cliOptions.watchMode) {
                Log::status("Watching", cliOptions.inputPath.filename().string() + " (Stateful Hot Reload active)");
                std::error_code ec;
                auto lastTime = std::filesystem::last_write_time(cliOptions.inputPath, ec);
                std::unique_ptr<VM> statefulVM = std::make_unique<VM>();
                statefulVM->setBuiltinHandler([](const std::string& name, const std::vector<VMValue>& args) -> std::optional<VMValue> {
                    if (name == "process.args") {
                        VMValue::Array items;
                        for (const auto& a : g_scriptArgs) {
                            items.push_back(VMValue(a));
                        }
                        return VMValue(items);
                    }
                    return VM::callDefaultBuiltin(name, args);
                });

                auto runIteration = [&](bool preserve) {
                    auto resolved = Compiler::resolveForExecution(cliOptions.inputPath);
                    g_scriptArgs = cliOptions.scriptArgs;
                    if (BytecodeCompiler::supports(*resolved.program, resolved.builtinNamespaceAliases, resolved.builtinSymbolAliases)) {
                        const auto program = BytecodeCompiler::compile(*resolved.program, resolved.builtinNamespaceAliases, resolved.builtinSymbolAliases);
                        if (preserve) {
                            statefulVM->runPreservingState(program);
                        } else {
                            statefulVM->run(program);
                        }
                    } else {
                        runOnce();
                    }
                };

                try {
                    runIteration(false);
                } catch (const std::exception& e) {
                    Log::reportException(e, cliOptions.inputPath);
                }

                while (true) {
                    std::this_thread::sleep_for(std::chrono::milliseconds(200));
                    auto curTime = std::filesystem::last_write_time(cliOptions.inputPath, ec);
                    if (!ec && curTime != lastTime) {
                        lastTime = curTime;
                        std::cout << "\n\033[1;36m[rqio]\033[0m File changed. Reloading statefully...\n";
                        try {
                            runIteration(true);
                        } catch (const std::exception& e) {
                            Log::reportException(e, cliOptions.inputPath);
                        }
                    }
                }
                return 0;
            }

            return runOnce();
        }

        if (cliOptions.mode == CliMode::Debug) {
            auto resolved = Compiler::resolveForExecution(cliOptions.inputPath);
            const std::string absPath =
                std::filesystem::absolute(cliOptions.inputPath).string();

            auto dap = std::make_shared<DAPServer>(cliOptions.dapPort);
            if (!dap->start()) {
                std::cerr << "[DAP] Failed to start server on port "
                          << cliOptions.dapPort << "\n";
                return 1;
            }

            Interpreter interpreter(
                projectConfig.projectRoot, exePath,
                resolved.builtinNamespaceAliases,
                resolved.builtinSymbolAliases);
            interpreter.setSourcePath(absPath);

            interpreter.setDebugHook(
                [&dap, &absPath]
                (const std::string& filePath, int line) {
                    if (!dap->isConnected()) return;
                    const std::string& path = filePath.empty() ? absPath : filePath;
                    if (!dap->shouldPause(path, line)) return;

                    dap->setStackFrames({{"<script>", path, line}});

                    dap->waitForResume();
                });

            dap->sendEvent("process", {{"name", absPath}, {"isLocalProcess", true}});

            const std::filesystem::path previousPath = std::filesystem::current_path();
            std::filesystem::current_path(projectConfig.projectRoot);
            try {
                interpreter.run(*resolved.program);
            } catch (const std::exception& e) {
                dap->sendOutput(std::string("Runtime error: ") + e.what(), "stderr");
            }
            std::filesystem::current_path(previousPath);

            dap->sendEvent("exited",    {{"exitCode", 0}});
            dap->sendEvent("terminated", {});
            dap->stop();
            return 0;
        }

        cleanupGeneratedCppArtifacts(projectConfig.projectRoot / projectConfig.buildDir);

        const BuildOptions buildOptions = makeBuildOptions(cliOptions, exeRoot, projectConfig);
        Compiler compiler;
        const BuildResult result = compiler.compile(buildOptions);
        const auto cleanupGeneratedCpp = [&]() {
            std::error_code ignore;
            std::filesystem::remove(result.outputCppPath, ignore);
            cleanupGeneratedCppArtifacts(projectConfig.projectRoot / projectConfig.buildDir);
        };

        const int buildCode = compiler.buildExecutable(result);
        if (buildCode != 0) {
            cleanupGeneratedCpp();
            Log::error("Compile failed with code " + std::to_string(buildCode));
            return 1;
        }

        cleanupGeneratedCpp();

        Log::status("Finished", result.outputExePath.string());

        if (cliOptions.mode == CliMode::Run) {
            return runExecutable(result.outputExePath, projectConfig.projectRoot);
        }

        return 0;
    } catch (const std::exception& e) {
        Log::reportException(e, cliOptions.inputPath);
        return 1;
    }
}

