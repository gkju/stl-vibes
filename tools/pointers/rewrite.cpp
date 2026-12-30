#include "arguments.hpp"
#include "rewrite.hpp"

#include <clang/Basic/Diagnostic.h>
#include <clang/Basic/SourceManager.h>
#include <clang/Frontend/FrontendActions.h>
#include <clang/Tooling/ArgumentsAdjusters.h>
#include <clang/Tooling/CompilationDatabase.h>
#include <clang/Tooling/Tooling.h>
#include <llvm/ADT/SmallString.h>
#include <llvm/ADT/StringExtras.h>
#include <llvm/Support/MemoryBuffer.h>
#include <llvm/Support/Path.h>
#include <llvm/Support/raw_ostream.h>

#include <algorithm>
#include <array>
#include <atomic>
#include <cctype>
#include <functional>
#include <mutex>
#include <optional>
#include <regex>
#include <thread>

using namespace clang::tooling;

namespace {

const char* const not_spelled_out = "its class derives from a container, or its type is not spelled out, as with an alias template or std::set s{1, 2}";

std::string read(const std::string& path) {
    const auto b = llvm::MemoryBuffer::getFile(path);
    return b ? (*b)->getBuffer().str() : "";
}
bool has(const std::string& s, const std::string& part) { return s.find(part) != std::string::npos; }
unsigned line_of(const std::string& text, std::size_t at) { return 1 + static_cast<unsigned>(std::count(text.begin(), text.begin() + static_cast<std::ptrdiff_t>(at), '\n')); }

template<class F>
void parallel(unsigned threads, std::size_t n, F f) {
    std::atomic<std::size_t> next = 0;
    std::vector<std::thread> all;
    for (unsigned t = 0; t < threads; ++t) all.emplace_back([&] { for (std::size_t i; (i = next++) < n;) f(i); });
    for (auto& t : all) t.join();
}

// Where to put our #include: before the first one that is always read, or else after
// the include guard.
std::size_t include_place(const std::string& text) {
    std::size_t after_guard = 0, at = 0;
    int depth = 0, directives = 0;
    std::string guard;
    bool comment = false;
    while (at < text.size()) {
        const std::size_t end = std::min(text.find('\n', at), text.size() - 1) + 1;
        llvm::StringRef l = llvm::StringRef(text).slice(at, end).trim();
        const bool inside = comment;
        for (llvm::StringRef r = l; !r.empty();) {
            const auto c = r.find(comment ? "*/" : "/*");
            if (c == llvm::StringRef::npos || (!comment && r.find("//") < c)) break;
            comment = !comment;
            r = r.drop_front(c + 2);
        }
        if (!inside && l.consume_front("#")) {
            l = l.ltrim();
            const auto word = l.take_while([](char c) { return std::isalpha(static_cast<unsigned char>(c)); });
            const auto rest = l.drop_front(word.size()).trim().str();
            if (word == "include" && !depth) {
                const bool precompiled = has(rest, "stdafx.h") || has(rest, "pch.h");
                return precompiled ? end : at;
            }
            if (word == "pragma" && rest == "once") after_guard = end;
            if (word == "define" && directives == 1 && !guard.empty() && rest == guard) depth = 0, after_guard = end;
            if (word.starts_with("if")) {
                if (!directives && word == "ifndef") guard = rest;
                ++depth;
            }
            if (word == "endif") --depth;
            ++directives;
        }
        at = end;
    }
    return after_guard;
}

struct error {
    std::vector<std::pair<std::string, unsigned>> at; // Its place and those of its notes.
    std::string text;
    bool warning = false; // Only warnings about pointers to temporary objects are on.
    bool operator==(const error& e) const { return text == e.text && at.empty() == e.at.empty() && (at.empty() || at[0] == e.at[0]); }
};

struct collector_of_errors : clang::DiagnosticConsumer {
    std::vector<error> all;
    void HandleDiagnostic(clang::DiagnosticsEngine::Level level, const clang::Diagnostic& d) override {
        if (level >= clang::DiagnosticsEngine::Warning) {
            llvm::SmallString<128> s;
            d.FormatDiagnostic(s);
            all.push_back({{}, s.str().str(), level == clang::DiagnosticsEngine::Warning});
        }
        if (all.empty() || !d.hasSourceManager() || d.getLocation().isInvalid()) return;
        const auto& sm = d.getSourceManager();
        const auto l = sm.getDecomposedLoc(sm.getExpansionLoc(d.getLocation()));
        const auto e = sm.getFileEntryRefForID(l.first);
        if (!e) return;
        llvm::SmallString<256> path(e->getName());
        sm.getFileManager().makeAbsolutePath(path);
        llvm::sys::path::remove_dots(path, true);
        all.back().at.emplace_back(path.str().str(), sm.getLineNumber(l.first, l.second));
    }
};

// Sites that must name the same type, and the types to try, best first. The last is std.
struct group {
    std::vector<sym> sites;
    std::set<sym> places;
    std::vector<std::string> types;
    std::size_t at = 0;
    std::string label;                  // For tuned containers.
    std::set<std::string> why;          // Why it did not get something faster.
    bool offer = false;                 // Would get a fast type with --accept.
    bool moves = true;                  // The type may move its elements.
};

class rewriter {
    const facts& a_;
    const std::map<sym, report>& reports_;
    const rewrite_options& o_;
    const CompilationDatabase& commands_;
    const std::vector<std::string>& sources_;
    const std::vector<std::set<std::string>>& reads_;

    std::map<std::string, std::string> headers_, text_;
    std::map<std::string, std::string> now_;                  // What the files that change look like.
    std::map<std::string, std::pair<unsigned, unsigned>> added_; // Line where #includes went, how many.
    std::vector<group> groups_;
    std::map<sym, int> group_of_;
    std::map<sym, std::pair<sym, sym>> named_;                 // Sites whose type is looked for by name: why, where.
    std::map<sym, sym> unwritten_;                             // Sites with one of facts::references in this file, which may not change.
    std::map<edit, std::string> algorithms_;                   // The replacement.
    std::optional<std::set<std::string>> ranges_;
    std::map<std::string, std::string> refused_algorithms_;    // Place, why.

public:
    rewriter(const facts& a, const std::map<sym, report>& r, const rewrite_options& o, const CompilationDatabase& c, const std::vector<std::string>& s, const std::vector<std::set<std::string>>& reads)
        : a_(a), reports_(r), o_(o), commands_(c), sources_(s), reads_(reads) {}

    rewritten run() {
        make_groups();
        for (auto& g : groups_) choose(g);
        choose_algorithms();
        std::set<std::string> changed = produce();
        std::vector<std::optional<std::vector<error>>> original(sources_.size()); // Errors as C++20 without our changes.
        std::set<std::size_t> stale, failing; // Not compiled since the last change; of those, had errors before.
        for (;;) {
            for (std::size_t i = 0; i < sources_.size(); ++i)
                if (std::any_of(reads_[i].begin(), reads_[i].end(), [&](const auto& f) { return changed.count(f) != 0; })) stale.insert(i);
            if (stale.empty()) break;
            // Files with errors first, until they have none, because each error changes headers that many files read.
            std::vector<std::size_t> again;
            std::set_intersection(stale.begin(), stale.end(), failing.begin(), failing.end(), std::back_inserter(again));
            if (again.empty()) again.assign(stale.begin(), stale.end());
            std::vector<std::vector<error>> errors(again.size());
            parallel(o_.threads, again.size(), [&](std::size_t k) {
                const std::size_t i = again[k];
                errors[k] = compile(sources_[i], true);
                if (errors[k].empty()) return;
                if (!original[i]) original[i] = compile(sources_[i], false);
                std::erase_if(errors[k], [&](const error& e) { return std::find(original[i]->begin(), original[i]->end(), e) != original[i]->end(); });
            });
            std::set<int> once; // One step at a time, however many errors there are.
            for (std::size_t k = 0; k < again.size(); ++k) {
                stale.erase(again[k]);
                failing.erase(again[k]);
                if (errors[k].empty()) continue;
                failing.insert(again[k]);
                take_back(errors[k], reads_[again[k]], once);
            }
            changed = produce();
        }
        rewritten r;
        for (const auto& [f, s] : now_) r.before[f] = text_.at(f), r.after[f] = s;
        r.summary = summary();
        for (const auto& g : groups_) for (const sym p : g.places) r.chosen[p] = {g.types[g.at], g.why};
        for (const auto& [p, x] : reports_) r.chosen.try_emplace(p, rewritten::choice{"std", {not_spelled_out}});
        r.left = refused_algorithms_, r.algorithms = algorithms_.size();
        for (std::size_t i = 0; i < sources_.size(); ++i)
            if (original[i] && !original[i]->empty() && !original[i]->front().warning) r.summary += shown(sources_[i]) + " does not compile as C++20 even without changes, so it is not fully checked: " + original[i]->front().text + "\n";
        return r;
    }

private:
    const std::string& t(sym s) const { return a_.text[s]; }
    bool changeable(const std::string& path) const {
        const auto in = [&](const std::string& f) { return path == f || (path.starts_with(f) && (f.ends_with("/") || path[f.size()] == '/')); };
        return in(o_.root) && std::none_of(o_.kept.begin(), o_.kept.end(), in) && llvm::sys::fs::can_write(path);
    }
    std::string shown(const std::string& path) const { return !o_.root.empty() && path.starts_with(o_.root) ? path.substr(o_.root.size()) : path; }
    const std::string& text(const std::string& path) {
        const auto [it, added] = text_.try_emplace(path);
        if (added) it->second = read(path);
        return it->second;
    }

    // ---------------------------------------------------------------- plans

    void make_groups() {
        std::map<sym, std::pair<sym, sym>> why;
        for (const auto& [k, w, l] : a_.keyed) why.try_emplace(k, w, l);
        for (const auto& [e, s] : a_.references) if (!changeable(t(e.file))) unwritten_.emplace(s, e.file);
        for (const auto& [s, k] : a_.keys) if (const auto it = why.find(k); it != why.end()) named_.emplace(s, it->second);
        std::map<sym, sym> up;
        for (const auto& [k, s] : a_.sites) up[k] = k;
        const std::function<sym(sym)> top = [&](sym s) { return up[s] == s ? s : up[s] = top(up[s]); };
        for (const auto& [x, y] : a_.same) if (up.count(x) && up.count(y)) up[top(x)] = top(y);
        std::map<sym, int> number;
        for (const auto& [k, s] : a_.sites) {
            const auto [it, added] = number.try_emplace(top(k), static_cast<int>(groups_.size()));
            if (added) groups_.emplace_back();
            groups_[static_cast<std::size_t>(it->second)].sites.push_back(k);
            group_of_[k] = it->second;
        }
        for (const auto& [s, p] : a_.holds) if (group_of_.count(s) && reports_.count(p)) groups_[static_cast<std::size_t>(group_of_[s])].places.insert(p);
    }
    std::string header(const std::string& name, std::initializer_list<const char*> files) {
        for (const char* f : files) {
            auto [it, added] = headers_.try_emplace(f);
            if (added) it->second = read(o_.vibes + "/vibes/" + f);
            if (has(it->second, "class " + name + " ") || has(it->second, "using " + name + " ")) return f;
        }
        return "";
    }
    // The types that a group could have, whatever its containers need.
    static std::string plain(const std::string& was) { return was.starts_with("unordered_") ? "fast_" + was : "fast" + was; }
    std::string header_of(const std::string& type) {
        return header(type, {"fastset.hpp", "fastmap.hpp", "fast_unordered.hpp", "set.hpp", "map.hpp", "unordered.hpp", "tuned.hpp"});
    }
    bool accepted(sym place) const {
        const auto& i = a_.places.at(place);
        const std::string& at = t(i.loc);
        return std::any_of(o_.accepted.begin(), o_.accepted.end(), [&](const std::string& s) { return s == t(i.name) || at == s || at.starts_with(s + ":"); });
    }
    void choose(group& g) {
        const auto all = [&](auto f) { return std::all_of(g.sites.begin(), g.sites.end(), [&](sym s) { return f(a_.sites.at(s)); }); };
        const std::string was = t(a_.sites.at(g.sites[0]).was);
        const bool hashed = was.starts_with("unordered_"), map = was.ends_with("map");
        const bool inside = all([&](const type_site& s) { return changeable(t(s.file)); });
        if (g.places.empty()) g.why.insert("no container with this type was found");
        else if (!all([&](const type_site& s) { return s.was == a_.sites.at(g.sites[0]).was; })) g.why.insert("the same code is used with different kinds of containers");
        else if (!all([](const type_site& s) { return !s.fixed; })) g.why.insert("the type is written in a macro, or is a base class");
        else if (!inside) g.why.insert("the type is written in a file that has to stay as it is, or cannot be written");
        else {
            verdict worst = verdict::movable;
            bool copies = false;
            std::string only;
            for (const sym p : g.places) {
                const auto& r = reports_.at(p);
                if (!r.std_only.empty()) only = shown(t(r.std_only.begin()->second)) + " " + t(r.std_only.begin()->first);
                copies |= !r.copies.empty() || !r.outlived.empty();
                if (r.answer != verdict::unsure || !accepted(p)) worst = std::max(worst, r.answer);
            }
            const auto here = [&](sym s) { return group_of_.count(s) && &groups_[static_cast<std::size_t>(group_of_[s])] == &g; };
            std::string fast_obstacle, any_obstacle, counted; // For the fast types, for all of ours, and only for fast hash tables.
            for (const auto& o : a_.obstacles) if (here(o.site)) (o.types == against::all ? any_obstacle : fast_obstacle) = shown(t(o.loc)) + " " + t(o.why);
            for (const sym s : g.sites) if (const auto it = unwritten_.find(s); it != unwritten_.end()) fast_obstacle = "code that would have to change with it is in " + shown(t(it->second)) + ", which has to stay as it is";
            for (const sym s : g.sites) if (const auto it = named_.find(s); it != named_.end()) any_obstacle = shown(t(it->second.second)) + " " + t(it->second.first);
            for (const auto& [f, s, l] : a_.given) if (!a_.functions.contains(f) && here(s)) any_obstacle = shown(t(l)) + " passes it to code that is not among the files";
            if (!a_.counts.empty() && std::any_of(g.sites.begin(), g.sites.end(), [&](sym s) { return a_.shares.count(s) != 0; })) counted = shown(t(*a_.counts.begin())) + " asks whether a shared_ptr has other owners, and the fast type's iterators hold a copy of the key, which has a shared_ptr";
            const auto try_type = [&](const std::string& name) { if (!header_of(name).empty()) g.types.push_back("vibes::" + name); };
            const bool basic = all([&](const type_site& s) { return s.written == (map ? 2 : 1); });
            const auto order_seen = std::find_if(g.sites.begin(), g.sites.end(), [&](sym s) { return a_.uses_order.count(s) != 0; });
            const bool multi = has(was, "multi");
            if (!only.empty()) g.why.insert(only);
            else if (!any_obstacle.empty()) g.why.insert(any_obstacle);
            else {
                if (o_.stable_only) {}
                else if (worst == verdict::stable) g.why.insert("elements have to stay in place");
                else if (worst == verdict::unsure) g.why.insert("elements may have to stay in place"), g.offer = !header_of(plain(was)).empty();
                else if (multi) try_type(plain(was));
                else if (hashed) {
                    if (!fast_obstacle.empty()) g.why.insert(fast_obstacle);
                    else if (!counted.empty()) g.why.insert(counted);
                    else try_type(plain(was));
                } else {
                    const bool numbers = basic && all([](const type_site& s) { return s.number && s.default_order; });
                    rewrite_options::fastest best;
                    if ((o_.tuned || !o_.measured.empty()) && numbers && fast_obstacle.empty()) {
                        name(g);
                        if (const auto it = o_.measured.find(g.label); it != o_.measured.end()) best = it->second;
                    }
                    // Why this cannot be a hash table, or nothing.
                    const auto needs_tree = [&](bool fast) -> std::string {
                        if (order_seen != g.sites.end()) return "its order is used at " + t(a_.uses_order.at(*order_seen));
                        if (!basic || !all([](const type_site& s) { return s.hashable && s.default_order; })) return "it has its own order or a key without a hash";
                        if (!fast) return "";
                        if (copies) return "a reference that an iterator returned is used after a change, or kept";
                        return fast_obstacle.empty() ? counted : fast_obstacle;
                    };
                    if (!best.unordered.empty()) {
                        const std::string no = needs_tree(best.unordered.starts_with("vibes::fast"));
                        if (no.empty()) try_type(best.unordered.substr(7));
                        else g.why.insert(best.unordered + " was faster in the recording, but " + no);
                    }
                    if (o_.tuned || best.type.starts_with("vibes::dist")) if (!g.label.empty()) try_type(map ? "tuned_map" : "tuned_set");
                    if (o_.pick && needs_tree(true).empty()) try_type(map ? "fast_unordered_map" : "fast_unordered_set");
                    if (best.type == "vibes::" + was && !o_.stable_in_std) g.why.insert(best.type + " was faster than vibes::" + plain(was) + " in the recording");
                    else if (fast_obstacle.empty()) try_type(plain(was));
                    else g.why.insert(fast_obstacle);
                }
                if (!o_.stable_in_std) try_type(was);
            }
        }
        g.types.push_back("std");
    }
    // A name for the recorder: the container's, and a number if it is taken.
    void name(group& g) {
        std::string n = t(a_.places.at(*g.places.begin()).name);
        for (char& c : n) if (!std::isalnum(static_cast<unsigned char>(c)) && c != '_' && c != ':') c = '_';
        std::string label = n;
        const auto taken = [&] { return std::any_of(groups_.begin(), groups_.end(), [&](const group& o) { return &o != &g && o.label == label; }); };
        for (int i = 2; taken(); ++i) label = n + "#" + std::to_string(i);
        g.label = label;
    }
    void choose_algorithms() {
        for (const auto& e : a_.algorithms) {
            if (!changeable(t(e.file))) continue;
            if (llvm::StringRef name = t(e.to); name.consume_front("ranges::")) {
                if (ranges().count(name.str())) algorithms_[e] = "algorithm.hpp";
                continue;
            }
            for (const char* f : {"sort.hpp", "algorithm.hpp", "numeric.hpp"}) {
                auto [it, added] = headers_.try_emplace(f);
                if (added) it->second = read(o_.vibes + "/vibes/" + f);
                llvm::StringRef rest(it->second);
                bool found = false;
                while (!rest.empty() && !found) {
                    const auto [l, r] = rest.split('\n');
                    found = !l.empty() && std::isalpha(static_cast<unsigned char>(l[0])) && l.contains(" " + t(e.to) + "(");
                    rest = r;
                }
                if (!found) continue;
                algorithms_[e] = f;
                break;
            }
        }
    }
    // The objects in vibes::ranges with code of their own. The others are those of std.
    const std::set<std::string>& ranges() {
        if (ranges_) return *ranges_;
        ranges_.emplace();
        const std::string all = read(o_.vibes + "/vibes/detail/ranges_algorithm.hpp");
        for (const std::regex& written : {std::regex("algorithm<std::ranges::(\\w+),"), std::regex("\nVIBES_RANGE_\\w+\\((\\w+)")})
            for (std::sregex_iterator i(all.begin(), all.end(), written), end; i != end; ++i) ranges_->insert((*i)[1]);
        return *ranges_;
    }
    void freeze(const std::string& file, const std::string& why) {
        for (auto& g : groups_)
            if (g.at + 1 < g.types.size() && std::any_of(g.sites.begin(), g.sites.end(), [&](sym s) { return t(a_.sites.at(s).file) == file; })) g.at = g.types.size() - 1, g.why = {why};
        std::erase_if(algorithms_, [&](const auto& e) {
            if (t(e.first.file) != file) return false;
            refused_algorithms_[place(e.first)] = why;
            return true;
        });
    }
    std::string place(const edit& e) { return shown(t(e.file)) + ":" + std::to_string(line_of(text(t(e.file)), e.begin)); }

    // ---------------------------------------------------------------- edits

    // Applies the plans to the sources. Returns the files that changed since the last time.
    std::set<std::string> produce() {
        struct replacement { unsigned begin, end; std::string to; };
        std::map<std::string, std::vector<replacement>> edits;
        std::map<std::string, std::set<std::string>> includes;
        for (const auto& [k, s] : a_.sites) {
            const auto& g = groups_[static_cast<std::size_t>(group_of_.at(k))];
            const std::string& type = g.types[g.at];
            if (type == "std") continue;
            edits[t(s.file)].push_back({s.begin, s.end, type});
            if (type.starts_with("vibes::tuned")) edits[t(s.file)].push_back({s.arguments, s.arguments, "\"" + g.label + "\", "});
            includes[t(s.file)].insert(header_of(type.substr(7)));
        }
        for (const auto& [e, s] : a_.references) {
            const auto g = group_of_.find(s);
            if (g == group_of_.end()) continue;
            const auto& type = groups_[static_cast<std::size_t>(g->second)].types[groups_[static_cast<std::size_t>(g->second)].at];
            if (type.starts_with("vibes::fast") || type.starts_with("vibes::tuned")) edits[t(e.file)].push_back({e.begin, e.end, t(e.to)});
        }
        for (const auto& [e, header] : algorithms_) {
            edits[t(e.file)].push_back({e.begin, e.end, "vibes::" + t(e.to)});
            includes[t(e.file)].insert(header);
        }
        std::map<std::string, std::string> next;
        for (auto& [file, list] : edits) {
            const std::string& old = text(file);
            const auto key = [](const replacement& r) { return std::tie(r.begin, r.end, r.to); };
            std::sort(list.begin(), list.end(), [&](const auto& x, const auto& y) { return key(x) < key(y); });
            list.erase(std::unique(list.begin(), list.end(), [&](const auto& x, const auto& y) { return key(x) == key(y); }), list.end());
            const std::size_t where = include_place(old);
            std::string head;
            unsigned lines = 0;
            for (const auto& h : includes[file]) {
                if (has(old, "<vibes/" + h + ">")) continue;
                head += "#include <vibes/" + h + (has(old, "\r\n") ? ">\r\n" : ">\n");
                ++lines;
            }
            added_[file] = {line_of(old, where), lines};
            std::string s = old.substr(0, where) + head;
            std::size_t at = where;
            for (const auto& e : list) {
                if (e.begin < at) continue;
                s.append(old, at, e.begin - at).append(e.to);
                at = e.end;
            }
            next[file] = s.append(old, at);
        }
        std::set<std::string> changed;
        for (const auto& [f, s] : next) if (const auto it = now_.find(f); it == now_.end() || it->second != s) changed.insert(f);
        for (const auto& [f, s] : now_) if (!next.count(f)) changed.insert(f);
        now_ = std::move(next);
        return changed;
    }

    // ------------------------------------------------------------- compiling

    std::vector<error> compile(const std::string& source, bool edited) const {
        ClangTool tool(commands_, source, std::make_shared<clang::PCHContainerOperations>(), llvm::vfs::createPhysicalFileSystem());
        tool.appendArgumentsAdjuster([&](const CommandLineArguments& args, llvm::StringRef) {
            CommandLineArguments r = for_clang(args);
            add(r, {"-std=" + switched_standard(args), "-Wno-everything", "-Wdangling", "-Wreturn-stack-address", "-Wno-error", "-ferror-limit=40", "-resource-dir", CLANG_RESOURCE_DIR, "-I" + o_.vibes});
            return r;
        });
        if (edited) for (const auto& [f, s] : now_) tool.mapVirtualFile(f, s);
        if (const auto h = o_.headers.find(source); h != o_.headers.end()) h->second.use(tool);
        collector_of_errors errors;
        tool.setDiagnosticConsumer(&errors);
        const int failed = tool.run(newFrontendActionFactory<clang::SyntaxOnlyAction>().get());
        if (failed && errors.all.empty()) errors.all.push_back({{}, "Clang failed"});
        // Give lines as they were before our #includes.
        if (edited) for (auto& e : errors.all) for (auto& [file, line] : e.at)
            if (const auto it = added_.find(file); it != added_.end() && now_.count(file) && line >= it->second.first) line -= std::min(line - it->second.first, it->second.second);
        return errors.all;
    }
    void step_down(int g, const std::string& why, std::set<int>& once) {
        auto& x = groups_[static_cast<std::size_t>(g)];
        if (!once.insert(g).second) return;
        x.why.insert(x.types[x.at] + " does not compile: " + why);
        ++x.at;
    }
    bool movable(int g) const { return groups_[static_cast<std::size_t>(g)].at + 1 < groups_[static_cast<std::size_t>(g)].types.size(); }
    void take_back(const std::vector<error>& errors, const std::set<std::string>& files, std::set<int>& once) {
        bool any = false;
        for (const auto& e : errors) {
            for (const auto& [file, line] : e.at) {
                const std::string why = shown(file) + ":" + std::to_string(line) + ": " + e.text;
                bool found = std::erase_if(algorithms_, [&, &file = file, &line = line](const auto& x) {
                    if (t(x.first.file) != file || line_of(text(file), x.first.begin) != line) return false;
                    refused_algorithms_[place(x.first)] = why;
                    return true;
                }) != 0;
                for (const sym s : near(file, line)) if (const auto g = group_of_.find(s); g != group_of_.end() && (movable(g->second) || once.count(g->second))) step_down(g->second, why, once), found = true;
                if (found) { any = true; break; }
            }
        }
        if (any) return;
        // Not clear which: every container of the files with errors, or else of all files.
        for (const bool everywhere : {false, true}) {
            for (std::size_t g = 0; g < groups_.size(); ++g) {
                const bool here = std::any_of(groups_[g].sites.begin(), groups_[g].sites.end(), [&](sym s) {
                    const auto& f = t(a_.sites.at(s).file);
                    return everywhere ? files.count(f) != 0 : std::any_of(errors.begin(), errors.end(), [&](const error& e) { return std::any_of(e.at.begin(), e.at.end(), [&](const auto& x) { return x.first == f; }); });
                });
                if (here && movable(static_cast<int>(g))) step_down(static_cast<int>(g), errors[0].text, once), any = true;
                any |= here && once.count(static_cast<int>(g));
            }
            if (any) return;
        }
        for (const auto& f : files) freeze(f, errors[0].text);
    }
    std::set<sym> near(const std::string& file, unsigned line) const {
        if (!lines_) {
            lines_.emplace();
            for (const auto& [l, sites] : a_.near) (*lines_)[t(l)] = &sites;
        }
        const auto it = lines_->find(file + ":" + std::to_string(line));
        return it == lines_->end() ? std::set<sym>{} : *it->second;
    }
    mutable std::optional<std::map<std::string, const std::set<sym>*>> lines_;

    // ------------------------------------------------------------- the report

    std::string summary() {
        std::string s;
        llvm::raw_string_ostream out(s);
        std::map<std::string, int> count;
        int left = 0, order = 0;
        for (const auto& g : groups_) {
            const auto& type = g.types[g.at];
            const std::string was = "std::" + t(a_.sites.at(g.sites[0]).was);
            if (g.places.empty()) continue;
            for (const sym p : g.places) {
                const auto& i = a_.places.at(p);
                out << t(i.loc) << ": " << t(i.name) << ": " << was << (type == "std" ? " stays" : " becomes " + type) << "\n";
                type == "std" ? ++left : ++count[type];
            }
            for (const auto& w : g.why) out << "    " << w << "\n";
            if (g.offer && !type.starts_with("vibes::fast")) {
                out << "    If you know that no pointer, reference or iterator is used after a change:";
                for (const sym p : g.places) if (reports_.at(p).answer == verdict::unsure) out << " --accept=" << t(a_.places.at(p).name);
                out << "\n";
            }
            if (has(type, "fast_unordered") && std::any_of(g.sites.begin(), g.sites.end(), [&](sym x) { return a_.uses_order.count(x) != 0; })) ++order;
        }
        std::set<sym> seen;
        for (const auto& g : groups_) seen.insert(g.places.begin(), g.places.end());
        for (const auto& [p, r] : reports_) {
            if (seen.count(p)) continue;
            const auto& i = a_.places.at(p);
            out << t(i.loc) << ": " << t(i.name) << ": " << t(i.type) << " stays\n    " << not_spelled_out << "\n";
            ++left;
        }
        for (const auto& [where, why] : refused_algorithms_) out << where << ": the algorithm stays in std\n    " << why << "\n";
        out << "\n";
        for (const auto& [type, n] : count) out << n << " " << type << ", ";
        out << left << " left in std, " << algorithms_.size() << " algorithm call" << (algorithms_.size() == 1 ? "" : "s") << " replaced, in " << now_.size() << " file" << (now_.size() == 1 ? "" : "s") << ".\n";
        if (!o_.tuned && std::any_of(count.begin(), count.end(), [](const auto& c) { return c.first.starts_with("vibes::tuned"); })) out << "Compile with -include and the file that profile wrote with --header, or the tuned containers are plain trees.\n";
        if (order) out << "The program walks through " << order << " hash table" << (order == 1 ? "" : "s") << ", which now " << (order == 1 ? "has" : "have") << " another order.\n";
        if (!now_.empty()) out << "Compile with C++20 or later and -I" << o_.vibes << ", then run the program's tests.\n";
        return s;
    }
};

std::vector<llvm::StringRef> lines(llvm::StringRef s) {
    std::vector<llvm::StringRef> r;
    while (!s.empty()) {
        const auto n = std::min(s.find('\n'), s.size() - 1) + 1;
        r.push_back(s.take_front(n));
        s = s.drop_front(n);
    }
    return r;
}

} // namespace

// The edits never join or split lines, they only add some in one place. So lines can
// be compared in order.
std::string rewritten::diff(const std::string& root) const {
    std::string s;
    llvm::raw_string_ostream out(s);
    for (const auto& [file, text] : after) {
        const auto a = lines(before.at(file)), b = lines(text);
        const std::size_t extra = b.size() - a.size();
        std::size_t place = 0;
        while (extra && !b[place].starts_with("#include <vibes/")) ++place;
        struct pair { const llvm::StringRef *from, *to; };
        std::vector<pair> all;
        for (std::size_t i = 0; i <= a.size(); ++i) {
            if (extra && i == place) for (std::size_t k = 0; k < extra; ++k) all.push_back({nullptr, &b[i + k]});
            if (i < a.size()) all.push_back({&a[i], &b[extra && i >= place ? i + extra : i]});
        }
        const auto differs = [&](std::size_t i) { return !all[i].from || *all[i].from != *all[i].to; };
        const std::string name = file.starts_with(root) ? file.substr(root.size()) : file;
        out << "--- a/" << name << "\n+++ b/" << name << "\n";
        const auto put = [&](char c, llvm::StringRef l) { out << c << l << (l.ends_with("\n") ? "" : "\n\\ No newline at end of file\n"); };
        std::size_t from = 1, to = 1;
        for (std::size_t i = 0, done = 0; i < all.size(); ++i) {
            if (!differs(i)) continue;
            const std::size_t first = std::max(done, i < 3 ? 0 : i - 3);
            std::size_t last = i + 1;
            for (std::size_t k = last; k < all.size() && k < last + 6; ++k) if (differs(k)) last = k + 1;
            const std::size_t end = std::min(all.size(), last + 3);
            for (; done < first; ++done) ++from, ++to;
            std::size_t n = 0;
            for (std::size_t k = first; k < end; ++k) n += all[k].from != nullptr;
            out << "@@ -" << (n ? from : from - 1) << "," << n << " +" << to << "," << end - first << " @@\n";
            for (std::size_t k = first; k < end;) {
                if (!differs(k)) { put(' ', *all[k++].from); continue; }
                std::size_t stop = k;
                while (stop < end && differs(stop)) ++stop;
                for (std::size_t j = k; j < stop; ++j) if (all[j].from) put('-', *all[j].from);
                for (std::size_t j = k; j < stop; ++j) put('+', *all[j].to);
                k = stop;
            }
            from += n, to += end - first;
            done = end;
            i = end - 1;
        }
    }
    return s;
}

rewritten rewrite(const facts& all, const std::map<sym, report>& reports, const rewrite_options& options, const CompilationDatabase& commands, const std::vector<std::string>& sources, const std::vector<std::set<std::string>>& reads) {
    return rewriter(all, reports, options, commands, sources, reads).run();
}
