// What the first pass (collect.cpp) writes down about each function, and the
// second pass (link.cpp) puts together for the whole program.
#pragma once

#include <map>
#include <set>
#include <string>
#include <tuple>
#include <unordered_map>
#include <vector>

// Strings are stored once and passed around as numbers.
using sym = int;
class symbols {
    std::unordered_map<std::string, sym> ids_;
    std::vector<const std::string*> text_;

public:
    symbols() { (*this)(""); }
    sym operator()(const std::string& s) {
        const auto [it, added] = ids_.try_emplace(s, static_cast<sym>(text_.size()));
        if (added) text_.push_back(&it->first);
        return it->second;
    }
    const std::string& operator[](sym s) const { return *text_[static_cast<std::size_t>(s)]; }
    std::size_t size() const { return text_.size(); }
};

// A container, or a name for one. The first letter of the key says which:
//   v  a local variable         g  a global or static variable
//   f  a member, of any object  p  what parameter i of a function refers to
//   r  what a function returns  n  one made with new, by its place in the source
//   t  any container of this type
//   i  any container of this type that lies inside another object
// "[]" at the end stands for the containers inside another object.
// object says whose member it is, empty if that is not known. It starts with P<i>
// for parameter i (0 is `this`), L<name> for a local variable, G<name> for another
// variable or R<name> for what a pointer refers to. Then follows each member, after
// one of these characters, which no name contains.
inline constexpr char member = 1, pointed = 2; // pointed: what a member that is a pointer or reference refers to.
struct place {
    sym key = 0, object = 0;
    auto operator<=>(const place&) const = default;
};

enum class family { ordered_set, ordered_map, unordered_set, unordered_map };
struct place_info {
    sym name = 0, type = 0, loc = 0;
    sym canon = 0;          // The container's type, spelled in one way.
    family kind = family::ordered_set;
    bool multi = false;     // Holds equal keys.
    bool remembers = false; // An ordered fast iterator finds its key again after a change.
    bool declared = false;  // By value, in the program's own code: something one could replace.
    bool alias = false;     // A pointer or reference to a container that has other names.
    bool constant = false;  // It cannot change.
    bool external = false;  // A global variable that other files can name.
};

// A pointer, reference or iterator that may point to an element.
struct loan {
    enum source { element, parameter, call, captured } from = element;
    place of;         // element: of this container
    int index = 0;    // parameter: its number. call: the number of the call_site
    sym variable = 0; // captured: the variable that a lambda shares
    bool iterator = false, end = false, through_iterator = false;
    bool followed = false; // Not the thing itself but what it points to.
    // For names of objects, two things matter: where the object is, and what the
    // pointers stored in it point to. The second kind is marked `within`.
    bool within = false;
    bool stored = false; // parameter: not the object it refers to, but what is stored there.
    sym how = 0, loc = 0;
    auto operator<=>(const loan&) const = default;
};
using loans = std::vector<int>; // Sorted numbers of loans in function::table.

struct live_loan {
    int which = 0;
    sym holder = 0, use = 0;
    bool operator==(const live_loan&) const = default;
};
struct argument {
    loans held;
    loans later; // A local variable passed by reference: all that it ever holds.
    std::vector<place> containers;
    sym object = 0;
    bool operator==(const argument&) const = default;
};
struct call_site {
    sym callee = 0, loc = 0;
    std::vector<argument> args; // args[0] is `this`.
    std::vector<live_loan> live; // Still needed when the call returns.
    std::vector<place> busy; // Called by a member function of these containers, which may be in the middle of a change.
    bool outside = false; // Called by the standard library, with arguments that are not known exactly.
    bool listed = false; // Has its arguments filled in.
    bool operator==(const call_site&) const = default;
};
struct change {
    place of;
    bool moves = false; // The container itself moves, so iterators cannot search in it.
    sym how = 0, loc = 0;
    std::vector<live_loan> live;
    bool operator==(const change&) const = default;
};
struct escape {
    loans held;
    sym where = 0, loc = 0;
    bool named = false; // function::copies: holds no copy that has no name.
    bool operator==(const escape&) const = default;
};

struct function {
    sym name = 0;
    sym base = 0; // Its key, or that of another function with the same name, from another program.
    std::vector<loan> table;
    std::vector<call_site> calls;
    std::vector<change> changes;
    std::vector<escape> escapes;
    std::vector<escape> held;   // Put in a variable or returned.
    std::set<sym> touches;      // Containers that it uses.
    std::vector<escape> copies; // Pointers to what an iterator returned.
    loans returned;
    bool operator==(const function&) const = default;
};

// ------------------------------------------ for rewriting, from types.cpp

// A place in the source where a container's type is written: std::map<int, long>.
// Its number is the text "file:offset".
struct type_site {
    sym file = 0, loc = 0, was = 0;      // was: map, unordered_set, ...
    unsigned begin = 0, end = 0;         // The name, with std:: in front if it is there.
    unsigned arguments = 0;              // Offset of the first template argument.
    int written = 0;                     // How many arguments there are.
    bool fixed = false;                  // Cannot be changed: in a macro, or a base class.
    bool default_order = false, hashable = false, number = false; // Of the key.
};
struct edit {
    sym file = 0;
    unsigned begin = 0, end = 0;
    sym to = 0;
    auto operator<=>(const edit&) const = default;
};
// Something that changes its meaning, without an error, with some of our types.
enum class against { fast_trees, fast_tables, all };
struct obstacle {
    sym site = 0;
    against types = against::fast_trees;
    sym why = 0, loc = 0;
    auto operator<=>(const obstacle&) const = default;
};

struct facts {
    symbols text;
    std::map<sym, place_info> places;
    std::map<sym, function> functions;
    std::vector<std::pair<sym, place>> names;                 // The first is another name for the second.
    std::vector<std::pair<sym, sym>> overriders;              // Virtual function, what overrides it.
    std::map<sym, std::vector<std::pair<sym, loans>>> stored; // Captured variable: function, loans it put there.
    std::vector<sym> unread;                                  // Functions that the tool cannot follow.
    std::vector<std::tuple<sym, sym, sym>> doubts;            // Container, why nothing can be proved about it, where.
    std::vector<std::tuple<sym, sym, sym>> orders;            // The same, if elements are erased. See order.hpp.
    std::map<sym, sym> called;                                // Functions of the program without a body here: name.
    std::map<sym, std::set<sym>> reach;                       // For those, containers that their arguments lead to.
    std::set<std::pair<sym, sym>> makes;                      // Container, constructor of something in its elements.
    std::set<std::pair<sym, sym>> threads;                    // Function that another thread or a signal may run, where it starts.
    std::vector<sym> broken;                                  // Files that could not be read in full.
    std::vector<std::tuple<place, sym, sym>> std_only;        // Container, member the replacements lack, where.

    std::map<sym, type_site> sites;
    std::set<std::pair<sym, sym>> same;       // Sites that have to name the same type.
    std::set<std::pair<sym, sym>> holds;      // Site, key of a container with that type.
    std::map<sym, std::set<sym>> near;        // Line of the source: sites that matter there.
    std::set<sym> shares; // Sites of containers with a shared_ptr in their elements.
    std::set<sym> counts; // Where use_count() is called. Another copy of an element shows there.
    std::set<std::pair<edit, sym>> references; // What to write differently if the site gets a fast type.
    std::set<edit> algorithms;                // std:: names, with the name alone as `to`.
    std::set<obstacle> copied; // Copies of an element that `references` changes, for the notes.
    std::set<obstacle> obstacles;
    std::set<std::pair<sym, sym>> keys;            // Site, a name for the type there, without its comparison and allocator.
    std::set<std::tuple<sym, sym, sym>> keyed;     // Such a name: why containers with that type have to stay in std, where.
    std::set<std::tuple<sym, sym, sym>> given; // Function without a body here, site of a container that it gets, where.
    std::set<std::tuple<sym, sym, sym>> iterates; // Site of a container, member or function that the fastfast types lack, where.
    std::map<sym, sym> uses_order;            // Sites of containers whose order the program sees: where.
};
