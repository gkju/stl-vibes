// What a function of the standard library, or another one outside the program, may
// do to the program: which of its functions it calls, which containers it changes.
// Nearly all of the standard library is in headers, so its source answers this.
#pragma once

#include "source.hpp"

#include <map>
#include <set>

struct effects {
    std::set<const FunctionDecl*> calls;                          // Functions of the program.
    std::set<const CXXRecordDecl*> destroys;                      // Classes of the program.
    std::set<std::pair<const CXXRecordDecl*, bool>> changes;      // Kinds of containers, and whether they only move.
    std::set<const FunctionDecl*> later;                          // Functions of the library that it keeps, to call them later,
    std::set<const FunctionDecl*> cleanup;                        // or to destroy something.
    bool indirect = false; // Calls a function that it was given.
    bool cleans_up = false; // Calls something from `cleanup`.
    bool overridden = false; // Calls a virtual function of the library, such as those of std::streambuf, which the program may override.
    bool opaque = false;   // Its source is not there.
    bool threads = false;  // Starts one.
    bool none() const { return calls.empty() && destroys.empty() && changes.empty() && later.empty() && cleanup.empty() && !indirect && !cleans_up && !overridden && !opaque && !threads; }
};

class outside {
    struct step { effects own; std::vector<const FunctionDecl*> then; };
    class walker;
    file& f_;
    std::map<const FunctionDecl*, step> steps_; // Callers hold references into these.
    std::map<const FunctionDecl*, effects> all_;
    std::map<const Type*, effects> deaths_;

    const step& look(const FunctionDecl* d);
    effects closure(step from);
    void destroy(QualType t, step& to, int depth = 0);
    bool about_the_program(const CXXRecordDecl* r, int depth = 0);

public:
    explicit outside(file& f) : f_(f) {}
    // Functions of the C and C++ libraries whose source is not there, but which are
    // known to keep no pointer and to call nothing but what they are given.
    bool known(const FunctionDecl* d) const;
    const effects& of(const FunctionDecl* d);
    // Of the end of an object's life.
    const effects& death(QualType t);
};
