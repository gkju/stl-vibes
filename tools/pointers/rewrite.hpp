#pragma once

#include "header.hpp"
#include "link.hpp"

#include <map>
#include <set>
#include <string>
#include <vector>

namespace clang::tooling { class CompilationDatabase; }

struct rewrite_options {
    std::string vibes;                   // Folder that has vibes/fastset.hpp.
    std::string root;                    // Files outside of it stay as they are.
    std::vector<std::string> kept;       // Files and folders in it that stay as they are too.
    std::vector<std::string> accepted;   // Containers that a person has checked: a name, or file:line.
    bool stable_only = false;            // Only the types whose elements stay in place.
    bool stable_in_std = false;          // Leave containers that need stable elements in std.
    bool pick = false;                   // Hash tables for sorted containers whose order is never seen.
    bool tuned = false;                  // Named containers that tools/profile can record.
    struct fastest { std::string type, unordered; }; // What tools/profile found. unordered: a faster hash table, if the order is never needed.
    std::map<std::string, fastest> measured; // By the name of a tuned container.
    std::map<std::string, replaced_header> headers; // By source file.
    unsigned threads = 1;
};

struct rewritten {
    std::map<std::string, std::string> before, after; // By path, only files that change.
    std::string summary;
    struct choice { std::string type; std::set<std::string> why; }; // The type in the new source, and why not a faster one.
    std::map<sym, choice> chosen;                     // By the key of the container in the reports.
    std::map<std::string, std::string> left;          // Calls of algorithms that stay in std, by place, and why.
    std::size_t algorithms = 0;                       // How many are replaced.
    std::string diff(const std::string& root) const;
};

// Replaces containers and algorithms by those of this library, compiles the result in
// memory, and takes back what does not compile. reads[i] are the files with something
// to replace that sources[i] includes, or is.
rewritten rewrite(const facts& all, const std::map<sym, report>& reports, const rewrite_options& options,
                  const clang::tooling::CompilationDatabase& commands, const std::vector<std::string>& sources, const std::vector<std::set<std::string>>& reads);
