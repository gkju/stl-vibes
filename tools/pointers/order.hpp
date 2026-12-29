#pragma once

#include "outside.hpp"

// Whether the order of a set or map depends on nothing but its keys.
//
// The fast trees may compare with a key that was erased a while ago, and their
// iterators compare keys on the way to the next one. That is fine if two keys always
// compare the same. It is not if the comparison looks something up in a table, or
// follows a pointer in the key: the program may erase a key, change what decides its
// place, and insert it again, or delete what the keys point to in a loop over them.
// With std that works.
class order {
    file& f_;
    outside& others_;
    bool pointing_ = false;              // Whether keys can point to something that is not a part of them.
    std::set<const FunctionDecl*> seen_;
    class walker;

    std::string function(const FunctionDecl* d);
    std::string library(const FunctionDecl* d, const std::vector<const Expr*>& args);
    std::string comparison(const CXXRecordDecl* r, QualType key, int depth);
    bool follows(QualType t, int depth = 0);
    static bool has_unique_ptr(QualType t, int depth = 0);

public:
    order(file& f, outside& o) : f_(f), others_(o) {}
    // What else decides the order of this container's elements, or nothing.
    std::string other_than_keys(const CXXRecordDecl* container);
};
