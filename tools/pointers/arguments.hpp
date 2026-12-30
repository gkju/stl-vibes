#pragma once

// Makes a command written for GCC work with Clang.

#include <clang/Driver/Driver.h>
#include <clang/Driver/Options.h>
#include <clang/Driver/Types.h>
#include <llvm/Option/ArgList.h>
#include <llvm/Option/OptTable.h>
#include <llvm/Support/Path.h>
#include <llvm/TargetParser/X86TargetParser.h>

#include <algorithm>
#include <string>
#include <vector>

// Adds options, before the -- that some commands have in front of the file. Clang's library
// writes one itself for a file that is not in compile_commands.json, such as a header.
inline void add(std::vector<std::string>& args, const std::vector<std::string>& more) {
    args.insert(std::find(args.begin(), args.end(), "--"), more.begin(), more.end());
}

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
    add(r, {"-fsized-deallocation", "-Qunused-arguments"});
    return r;
}

// C++20 for a command that leaves the standard to the compiler. CMake writes no -std if that
// is C++20 already, as in GCC 16, but Clang's own default is older.
inline std::vector<std::string> with_standard(std::vector<std::string> args, llvm::StringRef file) {
    namespace options = clang::driver::options;
    namespace types = clang::driver::types;
    if (args.empty()) return args;
    std::vector<const char*> list;
    for (std::size_t i = 1; i < args.size(); ++i) list.push_back(args[i].c_str());
    unsigned missing = 0, count = 0;
    const auto parsed = clang::driver::getDriverOptTable().ParseArgs(list, missing, count);
    if (parsed.hasArg(options::OPT_std_EQ, options::OPT_ansi)) return args;
    auto named = types::lookupTypeForExtension(llvm::sys::path::extension(file).ltrim('.'));
    if (clang::driver::getDriverMode(args[0], list) == "g++") named = types::lookupCXXTypeForCType(named); // g++ also reads .c as C++.
    auto type = named;
    for (const llvm::opt::Arg* a : parsed.filtered(options::OPT_x, options::OPT_INPUT)) {
        const llvm::StringRef value = a->getValue();
        if (a->getOption().matches(options::OPT_x)) type = value == "none" ? named : types::lookupTypeForTypeSpecifier(a->getValue());
        else if (llvm::sys::path::filename(value) == llvm::sys::path::filename(file)) break; // An -x after the file isn't for it.
    }
    // In front, because the file may come after a --.
    if (type != types::TY_INVALID && types::isCXX(type)) args.insert(args.begin() + 1, "-std=gnu++20");
    return args;
}

// The standard of the switched program. Our headers need C++20.
inline std::string switched_standard(const std::vector<std::string>& args) {
    std::string s;
    for (const auto& a : args) if (a.starts_with("-std=")) s = a.substr(5);
    return s.find("++2") != s.npos ? s : s.empty() || s.starts_with("gnu") ? "gnu++20" : "c++20";
}
// Reads C++ as that, because code that is only there as C++20 may keep pointers too.
inline std::vector<std::string> as_switched(std::vector<std::string> args) {
    if (std::any_of(args.begin(), args.end(), [](llvm::StringRef a) { return (a.starts_with("-std=") || a.starts_with("--std=")) && a.contains("++"); })) add(args, {"-std=" + switched_standard(args)});
    return args;
}
