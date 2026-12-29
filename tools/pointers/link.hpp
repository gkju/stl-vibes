#pragma once

#include "facts.hpp"

#include <map>
#include <set>
#include <string>
#include <vector>

// Adds what one source file showed. Call it in the same order every time.
void merge(facts& all, const facts& one);

struct finding {
    sym how = 0, taken = 0;           // The pointer: where it comes from.
    sym holder = 0;                   // The variable that has it, if any.
    sym change = 0, change_at = 0;    // What may change the container, and where.
    sym through = 0, called_at = 0;   // The function that does it, if it is not done here.
    sym use = 0;                      // Where the pointer is used again.
    bool iterator = false;
    sym kept = 0, kept_at = 0;        // Or: where the pointer is kept for later.
    auto operator<=>(const finding&) const = default;
};

// movable: every pointer, reference and iterator to an element is accounted for, and
// none is used after a change. unsure: that could not be shown.
enum class verdict { movable, unsure, stable };
struct report {
    verdict answer = verdict::movable;
    std::set<finding> proof;    // A pointer or reference is used after a possible change.
    std::set<finding> maybe;    // The same, if two names mean the same container; or a pointer is kept.
    std::set<finding> searches; // Iterators used after a change. The fast types allow it.
    std::set<finding> copies;   // Pointers to what the fast type's iterators return, which may be a copy.
    std::set<finding> outlived; // Such copies that are used after a change. A hash table's iterators return references.
    std::set<std::pair<sym, sym>> doubts;   // Why nothing can be proved, and where.
    std::set<std::pair<sym, sym>> std_only;
};

std::map<sym, report> link(facts& all); // By place_info key.
