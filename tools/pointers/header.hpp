#pragma once

// Lets Clang read programs that keep a std::vector of a type that is not complete yet, as in
//   struct part;
//   struct shape { std::vector<part> parts = {}; };
// GCC accepts this as C++20. Clang needs the body of a constexpr destructor right there, and
// libstdc++ has made that of std::vector constexpr in C++20. So if a file has errors, it is
// read again with a std::vector whose destructor is not constexpr. Nothing else changes: the
// file is still read as C++20, and all of its code is there.

#include <clang/Basic/SourceManager.h>
#include <clang/Frontend/TextDiagnosticPrinter.h>
#include <clang/Tooling/Tooling.h>
#include <llvm/Support/MemoryBuffer.h>

#include <algorithm>
#include <cctype>
#include <string>
#include <string_view>

// Another text for a header, or nothing.
struct replaced_header {
    std::string path, text;
    explicit operator bool() const { return !path.empty(); }
    void use(clang::tooling::ClangTool& tool) const { if (*this) tool.mapVirtualFile(path, text); }

    // path: bits/stl_vector.h, spelled as Clang found it.
    static replaced_header vector(const std::string& path) {
        const auto file = llvm::MemoryBuffer::getFile(path);
        if (!file) return {};
        std::string s = (*file)->getBuffer().str();
        constexpr std::string_view word = "_GLIBCXX20_CONSTEXPR";
        bool found = false;
        for (std::size_t at = 0; (at = s.find(word, at)) != s.npos; at += word.size()) {
            std::size_t next = at + word.size();
            while (next < s.size() && std::isspace(static_cast<unsigned char>(s[next]))) ++next;
            if (next == s.size() || s[next] != '~') continue;
            std::fill_n(s.begin() + static_cast<std::ptrdiff_t>(at), word.size(), ' '); // All places stay the same.
            found = true;
        }
        return found ? replaced_header{path, std::move(s)} : replaced_header{};
    }
};

// Prints errors, and finds libstdc++'s vector if there are any.
class errors_with_header : public clang::TextDiagnosticPrinter {
    std::string& vector_;

public:
    template<class Options>
    errors_with_header(llvm::raw_ostream& out, Options&& how, std::string& vector) : TextDiagnosticPrinter(out, how), vector_(vector) {}
    void HandleDiagnostic(clang::DiagnosticsEngine::Level level, const clang::Diagnostic& d) override {
        TextDiagnosticPrinter::HandleDiagnostic(level, d);
        if (level < clang::DiagnosticsEngine::Error || !vector_.empty() || !d.hasSourceManager()) return;
        const auto& files = d.getSourceManager();
        for (auto it = files.fileinfo_begin(); it != files.fileinfo_end(); ++it)
            if (it->first.getName().ends_with("/bits/stl_vector.h")) vector_ = it->first.getName().str();
    }
};
