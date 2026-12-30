#pragma once

// Makes a command written for GCC work with Clang.

#include <clang/Driver/Options.h>
#include <llvm/Option/ArgList.h>
#include <llvm/Option/OptTable.h>
#include <llvm/Support/Path.h>
#include <llvm/TargetParser/X86TargetParser.h>

#include <string>
#include <vector>

inline std::vector<std::string> for_clang(const std::vector<std::string>& args) {
    std::vector<std::string> r;
    for (const std::string& a : args) {
        // CMake asks GCC to look for modules in every C++20 file.
        if (a == "-fmodules-ts" || a.starts_with("-fmodule-mapper=") || a.starts_with("-fdeps-")) continue;
        if (a.starts_with("-march=") && a != "-march=native") {
            // A newer processor than this Clang knows. The older one has the same macros.
            const std::string cpu = a.substr(7);
            if (cpu.starts_with("znver") && llvm::X86::parseArchX86(cpu) == llvm::X86::CK_None) {
                r.push_back("-march=znver4");
                continue;
            }
        }
        // Profiles of GCC, which Clang can't read and this tool doesn't need.
        if (a.starts_with("-fprofile-") || a.starts_with("-mtune=")) continue;
        r.push_back(a);
    }
    // Options that only GCC has.
    if (r.size() > 1) {
        std::vector<const char*> list;
        for (std::size_t i = 1; i < r.size(); ++i) list.push_back(r[i].c_str());
        unsigned missing = 0, count = 0;
        const auto parsed = clang::driver::getDriverOptTable().ParseArgs(list, missing, count);
        std::vector<bool> unknown(r.size());
        for (const llvm::opt::Arg* a : parsed.filtered(clang::driver::options::OPT_UNKNOWN)) unknown[a->getIndex() + 1] = true;
        std::vector<std::string> known;
        for (std::size_t i = 0; i < r.size(); ++i) if (!unknown[i]) known.push_back(std::move(r[i]));
        r = std::move(known);
    }
    // Every GCC has this on. Clang does from version 19.
    r.push_back("-fsized-deallocation");
    r.push_back("-Qunused-arguments");
    return r;
}

// C++20 for a command that leaves the standard to the compiler. CMake writes no -std if that
// is C++20 already, as in GCC 16, but Clang's own default is older.
inline std::vector<std::string> with_standard(std::vector<std::string> args, llvm::StringRef file) {
    if (args.empty()) return args;
    // Like the compiler: g++ also reads .c as C++, and -x goes before the name of the file.
    bool c = file.ends_with(".c") && !llvm::sys::path::filename(args[0]).contains("++");
    for (std::size_t i = 1; i < args.size(); ++i) {
        const llvm::StringRef a = args[i];
        if (a.starts_with("-std=") || a.starts_with("--std") || a == "-ansi") return args;
        if (a.starts_with("-x")) {
            const llvm::StringRef language = a.size() > 2 ? a.substr(2) : i + 1 < args.size() ? llvm::StringRef(args[i + 1]) : "";
            c = !language.starts_with("c++");
        }
    }
    if (!c) args.push_back("-std=gnu++20");
    return args;
}
