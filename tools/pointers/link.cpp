// Second pass: follows pointers and changes through calls, over the whole
// program, and decides for each container.
#include "link.hpp"

#include <algorithm>
#include <functional>
#include <limits>
#include <utility>

void merge(facts& all, const facts& one) {
    std::vector<sym> to(one.text.size());
    for (std::size_t i = 0; i < to.size(); ++i) to[i] = all.text(one.text[static_cast<sym>(i)]);
    const auto t = [&](sym& s) { s = to[static_cast<std::size_t>(s)]; };
    const auto tp = [&](place& p) { t(p.key), t(p.object); };
    const auto tl = [&](std::vector<live_loan>& v) { for (auto& l : v) t(l.holder), t(l.use); };

    for (auto [key, i] : one.places) {
        sym k = key;
        t(k), t(i.name), t(i.type), t(i.loc), t(i.canon);
        const auto [it, added] = all.places.try_emplace(k, i);
        if (added) continue;
        const bool alias = it->second.alias || i.alias;
        if (i.declared && !it->second.declared) it->second = i;
        it->second.alias = alias;
    }
    std::map<sym, sym> fresh; // Its number here, and the one it gets.
    for (auto [key, f] : one.functions) {
        sym id = key;
        t(id), t(f.name);
        for (auto& l : f.table) tp(l.of), t(l.variable), t(l.how), t(l.loc);
        for (auto& c : f.calls) {
            t(c.callee), t(c.loc), tl(c.live);
            for (auto& p : c.busy) tp(p);
            for (auto& a : c.args) {
                t(a.object);
                for (auto& p : a.containers) tp(p);
            }
        }
        for (auto& c : f.changes) tp(c.of), t(c.how), t(c.loc), tl(c.live);
        for (auto* list : {&f.escapes, &f.copies, &f.held}) for (auto& e : *list) t(e.where), t(e.loc);
        std::set<sym> touches;
        for (sym k : f.touches) t(k), touches.insert(k);
        f.touches = std::move(touches);
        f.base = id;
        // Usually another file includes the same header. But two programs may have
        // different functions with the same name.
        sym at = id;
        bool known = false;
        for (int n = 2;; ++n) {
            const auto it = all.functions.find(at);
            if (it == all.functions.end()) break;
            if ((known = it->second == f)) break;
            at = all.text(all.text[id] + "&" + std::to_string(n));
        }
        if (known) continue;
        fresh[id] = at;
        if (at != id) all.overriders.emplace_back(id, at);
        all.functions.emplace(at, std::move(f));
    }
    for (auto [a, b] : one.names) t(a), tp(b), all.names.emplace_back(a, b);
    for (auto [a, b] : one.overriders) t(a), t(b), all.overriders.emplace_back(a, b);
    for (auto [key, list] : one.stored) {
        sym v = key;
        t(v);
        for (auto& [f, l] : list) if (t(f); fresh.contains(f)) all.stored[v].emplace_back(fresh.at(f), l);
    }
    for (sym s : one.unread) t(s), all.unread.push_back(s);
    for (auto [p, a, b] : one.doubts) t(p), t(a), t(b), all.doubts.emplace_back(p, a, b);
    for (const auto& [f, n] : one.called) {
        sym x = f, y = n;
        t(x), t(y), all.called.emplace(x, y);
    }
    for (auto [key, list] : one.reach) {
        sym f = key;
        t(f);
        for (sym k : list) t(k), all.reach[f].insert(k);
    }
    for (auto [k, c] : one.makes) t(k), t(c), all.makes.emplace(k, c);
    for (auto [f, l] : one.threads) t(f), t(l), all.threads.emplace(f, l);
    for (sym l : one.broken) t(l), all.broken.push_back(l);
    for (auto [key, s] : one.sites) {
        sym k = key;
        t(k), t(s.file), t(s.loc), t(s.was);
        const auto [it, added] = all.sites.try_emplace(k, s);
        if (!added) it->second.fixed |= s.fixed, it->second.default_order &= s.default_order, it->second.hashable &= s.hashable, it->second.number &= s.number;
    }
    for (auto [a, b] : one.same) t(a), t(b), all.same.emplace(a, b);
    for (auto [a, b] : one.holds) t(a), t(b), all.holds.emplace(a, b);
    for (auto [key, list] : one.near) {
        sym line = key;
        t(line);
        for (sym s : list) t(s), all.near[line].insert(s);
    }
    for (auto [e, s] : one.references) t(e.file), t(e.to), t(s), all.references.emplace(e, s);
    for (sym s : one.shares) t(s), all.shares.insert(s);
    for (sym l : one.counts) t(l), all.counts.insert(l);
    for (auto e : one.algorithms) t(e.file), t(e.to), all.algorithms.insert(e);
    for (auto [s, k] : one.keys) t(s), t(k), all.keys.emplace(s, k);
    for (auto [k, why, l] : one.keyed) t(k), t(why), t(l), all.keyed.emplace(k, why, l);
    for (auto [g, s, l] : one.given) t(g), t(s), t(l), all.given.emplace(g, s, l);
    for (auto o : one.copied) t(o.site), t(o.why), t(o.loc), all.copied.insert(o);
    for (auto o : one.obstacles) t(o.site), t(o.why), t(o.loc), all.obstacles.insert(o);
    for (auto [s, what, l] : one.iterates) t(s), t(what), t(l), all.iterates.emplace(s, what, l);
    for (auto [key, l] : one.uses_order) {
        sym s = key;
        t(s), t(l), all.uses_order.emplace(s, l);
    }
    for (auto [p, a, b] : one.std_only) tp(p), t(a), t(b), all.std_only.emplace_back(p, a, b);
}

namespace {

// A loan, once calls are followed: an element, or whatever parameter `index` points to.
struct reach {
    int index = -1; // -1 for an element.
    place of{};
    bool iterator = false, end = false, through_iterator = false, followed = false;
    bool within = false, stored = false; // As in loan.
    sym owner = 0; // The function whose parameter it is, if a lambda in that function has it.
    auto operator<=>(const reach&) const = default;
};
// What a function does with a parameter: its number, whether it follows it first,
// and whether it is about what is stored in the object.
struct aspect {
    int index = 0;
    bool followed = false, stored = false;
    auto operator<=>(const aspect&) const = default;
};
aspect about(const reach& r, bool followed = false) { return {r.index, r.followed || followed, r.stored}; }
struct origin { sym how = 0, loc = 0; };
using reaches = std::map<reach, origin>;

struct cause { sym how = 0, loc = 0, through = 0; bool moves = false; };
using changed = std::map<place, cause>;

struct summary {
    reaches returned;
    changed changes;
    std::map<aspect, changed> while_needed;     // Changes while the parameter is needed.
    std::map<aspect, std::pair<sym, sym>> kept; // Where a pointer to it is kept.
};

class linker {
    facts& a_;
    std::map<sym, summary> of_;
    std::map<sym, std::vector<reaches>> known_;      // What each loan of a function can be of.
    std::set<sym> shown_;                            // Functions whose loans lambdas see.
    std::map<sym, std::size_t> version_;             // How often a summary changed.
    std::map<sym, std::size_t> version_of_returned_;
    // What summarise() remembers of a function: the versions of the functions it calls
    // when each call was last looked at, and the parameters needed after each call.
    struct memory { std::size_t returned = std::numeric_limits<std::size_t>::max(); std::vector<std::size_t> calls; std::vector<std::vector<aspect>> needed; };
    std::map<sym, memory> memory_;
    std::map<sym, std::vector<sym>> overriders_;
    std::map<sym, std::set<sym>> names_;
    std::map<sym, std::set<sym>> means_;             // resolve(), remembered.
    std::map<sym, std::set<sym>> declared_;          // containers(), remembered.
    std::map<sym, std::vector<sym>> targets_;        // targets(), remembered.
    std::map<sym, std::vector<sym>> direct_;         // called(), remembered.
    std::map<sym, std::vector<sym>> groups_;         // Functions that one call can reach, under one name.
    std::map<sym, std::vector<sym>> by_type_;        // Declared containers.
    std::set<sym> open_;                             // Functions that are called with containers nobody knows.
    std::set<sym> unread_;
    std::set<sym> again_;                            // Functions with a parameter that a lambda in them keeps, as was just found.
    std::map<sym, report> out_;

public:
    explicit linker(facts& a) : a_(a) {
        for (const auto& [f, g] : a.overriders) if (f != g) overriders_[f].push_back(g);
        for (auto& [f, list] : overriders_) {
            std::sort(list.begin(), list.end());
            list.erase(std::unique(list.begin(), list.end()), list.end());
        }
        for (const auto& [n, p] : a.names) if (p.key) names_[n].insert(p.key);
        for (auto& [k, i] : a.places) if (i.declared) by_type_[i.canon].push_back(k);
        unread_.insert(a.unread.begin(), a.unread.end());
    }

    std::map<sym, report> run() {
        for (auto& [id, f] : a_.functions) for (const auto& c : f.calls) if (c.listed) {
            if (text(c.callee)[0] == '*' || c.outside) for (const sym g : targets(c.callee)) open_.insert(base(g));
            name_parameters(c);
        }
        for (const auto& [f, list] : std::map(overriders_)) for (const sym g : list) { // What a virtual function returns.
            const sym r = a_.text("r:" + text(f)), q = a_.text("r:" + text(g));
            if (r != q && a_.places.contains(r)) names_[r].insert(q), a_.places[q].alias = true, a_.places[q].canon = a_.places[r].canon;
        }
        std::map<sym, std::set<sym>> callers;
        for (auto& [id, f] : a_.functions) {
            for (const auto& c : f.calls) if (c.listed) for (const sym g : called(c.callee)) callers[g].insert(id);
        }
        for (const auto& [h, list] : groups_) for (const sym g : list) callers[g].insert(h);
        // A lambda and the function around it see each other's variables.
        std::map<sym, std::set<sym>> writers;
        for (const auto& [v, list] : a_.stored) for (const auto& [g, l] : list) writers[v].insert(g);
        for (const auto& [id, f] : a_.functions) for (const auto& l : f.table) if (l.from == loan::captured) if (const auto it = writers.find(l.variable); it != writers.end()) for (const sym g : it->second) callers[g].insert(id), shown_.insert(g);
        // Functions come after those they call, so that most are done once.
        const auto rank = callees_first();
        std::set<std::pair<int, sym>> todo;
        for (const auto& [id, n] : rank) todo.emplace(n, id);
        while (!todo.empty()) {
            const sym id = todo.begin()->second;
            todo.erase(todo.begin());
            const auto group = groups_.find(id);
            const bool more = group != groups_.end() ? gather(id, group->second) : summarise(id, a_.functions.at(id));
            for (const sym g : std::exchange(again_, {})) {
                ++version_[g];
                for (const sym c : callers[g]) todo.emplace(rank.at(c), c);
            }
            if (!more) continue;
            ++version_[id];
            for (const sym c : callers[id]) todo.emplace(rank.at(c), c);
            todo.emplace(rank.at(id), id);
        }
        for (auto& [key, info] : a_.places) if (info.declared) out_[key];
        for (auto& [id, f] : a_.functions) judge(id, f);
        for (const auto& [k, why, at] : a_.doubts) doubt(k, why, at);
        for (const auto& [k, ctor] : a_.makes) for (const sym g : targets(ctor)) if (const auto s = of_.find(g); s != of_.end()) {
            const bool gives = std::any_of(s->second.kept.begin(), s->second.kept.end(), [](const auto& x) { return x.first.index == 0 && !x.first.stored; }) ||
                               std::any_of(s->second.returned.begin(), s->second.returned.end(), [](const auto& x) { return x.first.index == 0 && !x.first.stored && !x.first.owner; });
            if (gives) doubt(k, a_.text("has elements whose constructor gives away `this`: " + text(name_of(g))), 0);
        }
        for (const sym file : a_.broken) for (auto& [k, r] : out_) {
            const auto& loc = text(a_.places.at(k).loc);
            if (text(k)[0] != 'v' || loc.starts_with(text(file) + ":")) r.doubts.emplace(a_.text("may be used in " + text(file) + ", which has errors"), 0);
        }
        // A pointer kept for later is harmless if the container never changes.
        std::set<sym> changing;
        for (const auto& [id, f] : a_.functions) for (const auto& c : f.changes) for (const sym k : containers(c.of.key)) changing.insert(k);
        share(changing);
        for (const auto& [p, how, at] : a_.std_only) for (const sym k : containers(p.key)) at_place(k, [&](report& r) { r.std_only.emplace(how, at); });
        for (auto& [k, r] : out_) {
            const auto& info = a_.places.at(k);
            if (info.kind == family::priority_queue)
                r.std_only.emplace(a_.text("vibes::priority_queue can be slower on small queues and requires an explicit choice"), info.loc);
            if (!changing.contains(k)) r.maybe.clear();
            if (info.constant) r.maybe.clear(), r.doubts.clear();
            const bool copies = !r.copies.empty() && copies_keys(info);
            r.answer = !r.proof.empty() || !r.std_only.empty() ? verdict::stable : !r.maybe.empty() || !r.doubts.empty() || copies ? verdict::unsure : verdict::movable;
        }
        return std::move(out_);
    }

private:
    const std::string& text(sym s) const { return a_.text[s]; }
    template<class F>
    void at_place(sym k, F f) { if (const auto it = out_.find(k); it != out_.end()) f(it->second); }
    void doubt(sym key, sym why, sym at) { for (const sym k : containers(key)) at_place(k, [&](report& r) { r.doubts.emplace(why, at); }); }
    sym base(sym f) const { const auto it = a_.functions.find(f); return it == a_.functions.end() || !it->second.base ? f : it->second.base; }

    // The functions that a call may reach. The names of some stand for many: see `any_function`.
    const std::vector<sym>& targets(sym callee) {
        if (const auto it = targets_.find(callee); it != targets_.end()) return it->second;
        std::vector<sym> r{callee};
        std::set<sym> seen{callee};
        for (std::size_t i = 0; i < r.size(); ++i) if (const auto it = overriders_.find(r[i]); it != overriders_.end())
            for (const sym g : it->second) if (seen.insert(g).second) r.push_back(g);
        return targets_[callee] = std::move(r);
    }
    // The same, but when there are many, one name stands for all that can be read.
    const std::vector<sym>& called(sym callee) {
        if (const auto it = direct_.find(callee); it != direct_.end()) return it->second;
        std::vector<sym> many, r;
        for (const sym g : targets(callee)) (a_.functions.contains(g) && !unseen(g) && !(g == callee && text(g)[0] == '*') ? many : r).push_back(g);
        if (many.size() > 3) {
            const sym h = a_.text("group:" + text(callee));
            groups_[h] = std::move(many);
            r.push_back(h);
        } else r = targets(callee);
        return direct_[callee] = std::move(r);
    }
    std::map<sym, int> callees_first() {
        std::map<sym, int> rank;
        std::set<sym> met;
        struct at { sym id; std::vector<sym> next; };
        for (const auto& [first, f] : a_.functions) {
            std::vector<at> path;
            const auto enter = [&](sym id) {
                const auto group = groups_.find(id);
                if ((group == groups_.end() && !a_.functions.contains(id)) || !met.insert(id).second) return;
                std::vector<sym> next;
                if (group != groups_.end()) next = group->second;
                else for (const auto& c : a_.functions.at(id).calls) if (c.listed) for (const sym g : called(c.callee)) next.push_back(g);
                path.push_back({id, std::move(next)});
            };
            enter(first);
            while (!path.empty()) {
                if (path.back().next.empty()) {
                    const int n = static_cast<int>(rank.size());
                    rank[path.back().id] = n;
                    path.pop_back();
                } else {
                    const sym g = path.back().next.back();
                    path.back().next.pop_back();
                    enter(g);
                }
            }
        }
        return rank;
    }
    // Whether g is a function of the program that the tool cannot look into.
    bool unseen(sym g) const { return unread_.contains(base(g)) || (!a_.functions.contains(g) && a_.called.contains(g)); }
    static std::string parameter(int i, const std::string& f) { return "p:" + std::to_string(i) + ":" + f; }

    void name_parameters(const call_site& c) {
        if (c.outside) return;
        for (const sym g : targets(c.callee)) for (std::size_t i = 0; i < c.args.size(); ++i) for (const auto& p : c.args[i].containers)
            if (p.key) names_[a_.text(parameter(static_cast<int>(i), text(base(g))))].insert(p.key);
    }

    sym type_of(sym key) const { const auto it = a_.places.find(key); return it == a_.places.end() ? 0 : it->second.canon; }
    // The keys that a key may stand for, down to those that stand for themselves.
    const std::set<sym>& resolve(sym key) {
        if (const auto it = means_.find(key); it != means_.end()) return it->second;
        const sym type = type_of(key);
        const sym any = a_.text("t:" + text(type));
        std::set<sym> seen{key}, r;
        std::vector<sym> open{key};
        while (!open.empty()) {
            const sym k = open.back();
            open.pop_back();
            std::string s = text(k);
            const auto info = a_.places.find(k);
            std::string end;
            if (s.ends_with("[]")) s.resize(s.size() - 2), end = "[]";
            const bool parameter = s.starts_with("p:");
            const bool alias = parameter || s.starts_with("r:") || (info != a_.places.end() && info->second.alias);
            const bool is_open = parameter && open_.contains(a_.text(s.substr(s.find(':', 2) + 1)));
            if (is_open) r.insert(any);
            const auto it = names_.find(a_.text(s));
            if (it == names_.end() || it->second.empty()) {
                r.insert(alias && !parameter ? any : k); // A function that nothing calls has no arguments.
                continue;
            }
            for (const sym n : it->second) {
                const bool whole = end.empty() || text(n).ends_with("[]") || text(n).starts_with("t:") || text(n).starts_with("i:");
                const sym m = whole ? n : a_.text(text(n) + end);
                if (seen.insert(m).second) open.push_back(m);
            }
        }
        return means_[key] = std::move(r);
    }
    // The containers that the program declares which a key may stand for.
    const std::set<sym>& containers(sym key) {
        if (const auto it = declared_.find(key); it != declared_.end()) return it->second;
        std::set<sym> r;
        for (const sym k : resolve(key)) {
            const auto& s = text(k);
            const char kind = s.empty() ? 0 : s[0];
            if (kind != 't' && kind != 'i') { r.insert(k); continue; }
            const std::string type = s.substr(2);
            for (const auto& [t, list] : by_type_) if (type.empty() || text(t) == type)
                for (const sym d : list) if (kind == 't' || text(d)[0] == 'f' || text(d).ends_with("[]")) r.insert(d);
        }
        return declared_[key] = std::move(r);
    }

    // The same object, seen from the caller.
    sym object_outside(sym object, const call_site& c) {
        const std::string& s = text(object);
        if (s.empty() || s[0] != 'P') return 0;
        const auto dot = s.find_first_of(std::string{member, pointed});
        const auto i = static_cast<std::size_t>(std::stoi(s.substr(1)));
        if (c.outside || i >= c.args.size() || !c.args[i].object) return 0;
        const std::string path = dot == std::string::npos ? "" : s.substr(dot);
        const std::string whole = text(c.args[i].object) + path;
        return std::count_if(whole.begin(), whole.end(), [](char x) { return x == member || x == pointed; }) > 5 ? 0 : a_.text(whole);
    }
    std::vector<place> outside(place p, const call_site& c, sym callee) {
        if (!text(p.key).starts_with("p:")) return {{p.key, object_outside(p.object, c)}};
        std::string s = text(p.key);
        std::string end;
        if (s.ends_with("[]")) s.resize(s.size() - 2), end = "[]";
        const auto colon = s.find(':', 2);
        if (s.compare(colon + 1, std::string::npos, text(base(callee))) == 0) {
            const auto i = static_cast<std::size_t>(std::stoi(s.substr(2)));
            std::vector<place> r;
            if (c.outside || i >= c.args.size()) return {{a_.text("t:" + text(type_of(p.key))), 0}};
            for (place q : c.args[i].containers) {
                if (!end.empty() && !text(q.key).ends_with("[]") && !text(q.key).starts_with("t:") && !text(q.key).starts_with("i:")) q = {typed(text(q.key) + end, type_of(p.key)), 0};
                r.push_back(q);
            }
            return r;
        }
        return {{p.key, object_outside(p.object, c)}};
    }

    // A key that no file wrote down, with its type.
    sym typed(const std::string& key, sym type) {
        const sym k = a_.text(key);
        auto& i = a_.places[k];
        if (!i.canon) i.canon = type;
        return k;
    }

    static reach with(reach r, bool within) { r.within |= within; return r; }
    // Of what an argument hands over, what a parameter is about.
    static reaches pick(const reaches& all, bool stored) {
        reaches r;
        for (auto [q, o] : all) if (q.within == stored) {
            reach p = q;
            p.within = false;
            r.try_emplace(p, o);
        }
        return r;
    }
    static const loans& held(const call_site& c, int i) {
        static const loans none;
        if (static_cast<std::size_t>(i) < c.args.size()) return c.args[static_cast<std::size_t>(i)].held;
        return c.outside && !c.args.empty() ? c.args.back().held : none;
    }
    // What a pointer into the result of a pointer is: an iterator was followed.
    static reach follow(reach r) {
        r.through_iterator |= r.iterator;
        r.iterator = r.end = false;
        if (r.index >= 0) r.followed = true;
        return r;
    }
    // What a loan can be of, given what is known of the others in its function.
    // Returns whether that grew.
    bool grow(sym id, const function& f, std::vector<reaches>& known, std::size_t which) {
        const loan& l = f.table[which];
        reaches& to = known[which];
        const auto before = to.size();
        const auto put = [&](reach r, const origin& o) {
            if (l.followed) r = follow(r);
            r.within |= l.within;
            to.try_emplace(r, o);
        };
        switch (l.from) {
        case loan::element:
            put({.of = l.of, .iterator = l.iterator, .end = l.end, .through_iterator = l.through_iterator}, {l.how, l.loc});
            break;
        case loan::parameter:
            put({.index = l.index, .stored = l.stored}, {});
            break;
        case loan::call: {
            const auto& c = f.calls[static_cast<std::size_t>(l.index)];
            if (!c.listed) break;
            for (const sym g : called(c.callee)) {
                if (unseen(g) || (g == c.callee && text(g)[0] == '*' && targets(g).size() == 1)) { // It may return anything it got.
                    for (const auto& a : c.args) {
                        for (const int w : a.held) for (const auto& [q, from] : reaches(known[static_cast<std::size_t>(w)]))
                            for (const reach& x : {q, follow(q)}) put(x, from), put(with(x, true), from);
                        for (const auto& p : a.containers) for (const bool iterator : {false, true}) put({.of = p, .iterator = iterator}, {a_.text(text(c.callee)[0] == '*' ? "a function" : text(a_.called[g])), c.loc});
                    }
                    continue;
                }
                const auto s = of_.find(g);
                if (s == of_.end()) continue;
                for (const auto& [r, o] : s->second.returned) {
                    if (r.index >= 0 && r.owner) { reach q = r; if (q.owner == id) q.owner = 0; put(q, {o.how, c.loc}); }
                    else if (r.index < 0) for (const auto& p : outside(r.of, c, g)) { reach q = r; q.of = p; put(q, {o.how, c.loc}); }
                    else for (const int w : held(c, r.index))
                        for (const auto& [q, from] : pick(known[static_cast<std::size_t>(w)], r.stored)) put(with(r.followed ? follow(q) : q, r.within), from);
                }
            }
            break;
        }
        case loan::captured:
            if (const auto it = a_.stored.find(l.variable); it != a_.stored.end())
                for (const auto& [g, list] : it->second) if (const auto t = known_.find(g); t != known_.end())
                    for (const int w : list) for (const auto& [q, o] : reaches(t->second[static_cast<std::size_t>(w)])) {
                        reach r = q;
                        if (r.index >= 0 && !r.owner) r.owner = g;
                        if (r.owner == id) r.owner = 0;
                        put(r, o);
                    }
            break;
        }
        return to.size() != before;
    }
    // The same for all loans of a function.
    bool grow(sym id, const function& f) {
        auto& known = known_.try_emplace(id, f.table.size()).first->second;
        const std::size_t n = f.table.size();
        bool grew = false;
        // Most loans are made of earlier ones, but not in loops.
        for (bool more = true; more;) {
            more = false;
            for (std::size_t i = 0; i < n; ++i) more |= grow(id, f, known, i);
            grew |= more;
        }
        return grew;
    }
    reaches find(sym id, const loans& all) const {
        reaches r;
        const auto& known = known_.at(id);
        for (const int w : all) {
            const auto& one = known[static_cast<std::size_t>(w)];
            r.insert(one.begin(), one.end());
        }
        return r;
    }

    // A variable of g itself. When g calls itself, that is another one.
    bool own(const place& p, sym g) const {
        const auto info = a_.places.find(p.key);
        return info != a_.places.end() && !info->second.alias && text(p.key).starts_with("v:" + text(base(g)) + "#");
    }
    cause through(cause why, sym g) const { if (!groups_.contains(g)) why.through = g; return why; }
    changed changes_of(const call_site& c) {
        changed r;
        for (const sym g : called(c.callee)) if (const auto s = of_.find(g); s != of_.end())
            for (const auto& [p, why] : s->second.changes) if (!own(p, g)) for (const auto& q : outside(p, c, g)) r.try_emplace(q, through(why, g));
        return r;
    }
    // What the caller hands over for an aspect of a parameter.
    reaches handed(sym id, const call_site& c, const aspect& a) {
        reaches r;
        for (auto [q, o] : pick(find(id, held(c, a.index)), a.stored)) {
            reach p = q;
            if (a.followed) {
                p.through_iterator |= p.iterator;
                p.iterator = p.end = false;
                p.followed = p.index >= 0;
            }
            r.try_emplace(p, o);
        }
        return r;
    }
    // Calls f(aspect of a parameter, changes while it is needed).
    template<class F>
    void inside(sym id, const call_site& c, F f) {
        for (const sym g : called(c.callee)) if (const auto s = of_.find(g); s != of_.end()) {
            std::map<aspect, changed> own_needs; // f may add to those of the function itself.
            if (g == id) own_needs = s->second.while_needed;
            for (const auto& [which, list] : g == id ? own_needs : s->second.while_needed) {
                changed r;
                for (const auto& [p, why] : list) if (!own(p, g)) for (const auto& q : outside(p, c, g)) r.try_emplace(q, through(why, g));
                if (!r.empty()) f(which, r);
            }
        }
    }

    static bool put(changed& to, const changed& from) {
        const auto n = to.size();
        for (const auto& [p, why] : from) {
            // Many objects with the same member count as any object.
            const auto first = to.lower_bound({p.key, std::numeric_limits<sym>::min()});
            int others = 0;
            for (auto it = first; it != to.end() && it->first.key == p.key && others < 8; ++it) ++others;
            to.try_emplace(others < 8 ? p : place{p.key, 0}, why);
        }
        return to.size() != n;
    }

    std::size_t versions(const std::map<sym, std::size_t>& of, const call_site& c) {
        std::size_t r = 0;
        for (const sym g : called(c.callee)) if (const auto v = of.find(g); v != of.end()) r += v->second;
        return r;
    }

    // Puts together what the functions of a group do.
    bool gather(sym h, const std::vector<sym>& all) {
        summary& s = of_[h];
        auto& last = memory_[h].calls;
        last.resize(all.size(), std::numeric_limits<std::size_t>::max());
        const std::string to = text(h);
        bool more = false;
        for (std::size_t i = 0; i < all.size(); ++i) {
            const sym g = all[i];
            const auto one = of_.find(g);
            const auto v = version_.find(g);
            const std::size_t version = v == version_.end() ? 0 : v->second;
            if (std::exchange(last[i], version) == version || one == of_.end()) continue;
            // A parameter of g is one of the group.
            const auto rename = [&](place p) {
                const std::string& k = text(p.key);
                if (!k.starts_with("p:")) return p;
                const auto colon = k.find(':', 2);
                const std::string end = k.ends_with("[]") ? "[]" : "";
                if (k.compare(colon + 1, k.size() - colon - 1 - end.size(), text(base(g))) == 0) p.key = typed(k.substr(0, colon + 1) + to + end, type_of(p.key));
                return p;
            };
            const auto add = [&](changed& list, const changed& from) {
                changed r;
                for (const auto& [p, why] : from) if (!own(p, g)) r.try_emplace(rename(p), through(why, g));
                more |= put(list, r);
            };
            add(s.changes, one->second.changes);
            for (const auto& [a, list] : one->second.while_needed) add(s.while_needed[a], list);
            for (const auto& [a, where] : one->second.kept) more |= s.kept.try_emplace(a, where).second;
            const auto n = s.returned.size();
            for (const auto& [r, o] : one->second.returned) {
                reach q = r;
                q.of = rename(q.of);
                s.returned.try_emplace(q, o);
            }
            if (s.returned.size() != n) more = true, ++version_of_returned_[h];
        }
        return more;
    }
    bool summarise(sym id, const function& f) {
        summary& s = of_[id];
        auto& last = memory_[id];
        // The loans only change if a function that is called returns more, or a lambda's variables hold more.
        std::size_t calls = 0;
        for (const auto& c : f.calls) if (c.listed) calls += versions(version_of_returned_, c);
        const bool first = last.calls.size() != f.calls.size() || last.returned == std::numeric_limits<std::size_t>::max();
        const bool lambda = std::any_of(f.table.begin(), f.table.end(), [](const loan& l) { return l.from == loan::captured; });
        const bool grew = (first || lambda || last.returned != calls) && grow(id, f);
        last.returned = calls;
        bool more = grew && shown_.contains(id);
        if (first) last.calls.assign(f.calls.size(), std::numeric_limits<std::size_t>::max());

        const auto keeps = [&](const reach& r, const std::pair<sym, sym>& where) {
            if (r.index < 0) return;
            const bool fresh = of_[r.owner ? r.owner : id].kept.try_emplace(about(r), where).second;
            if (fresh && r.owner) again_.insert(r.owner);
            else more |= fresh;
        };
        const auto& known = known_.at(id);
        const auto parameters = [&](const std::vector<live_loan>& live) {
            std::set<aspect> r;
            for (const auto& l : live) for (const auto& [x, o] : known[static_cast<std::size_t>(l.which)]) if (x.index >= 0 && !x.owner) r.insert(about(x));
            return std::vector<aspect>(r.begin(), r.end());
        };
        if (first || grew) {
            const auto returned = find(id, f.returned);
            const auto n = s.returned.size();
            s.returned.insert(returned.begin(), returned.end());
            if (s.returned.size() != n) more = true, ++version_of_returned_[id];

            for (const auto& c : f.changes) {
                const changed one{{c.of, cause{c.how, c.loc, 0, c.moves}}};
                more |= put(s.changes, one);
                for (const aspect& a : parameters(c.live)) more |= put(s.while_needed[a], one);
            }
            for (const auto& e : f.escapes) for (const auto& [r, o] : find(id, e.held)) keeps(r, {e.where, e.loc});
            last.needed.clear();
            for (const auto& c : f.calls) last.needed.push_back(c.listed ? parameters(c.live) : std::vector<aspect>{});
        }
        for (std::size_t i = 0; i < f.calls.size(); ++i) if (const auto& c = f.calls[i]; c.listed) {
            const std::size_t version = versions(version_, c);
            if (std::exchange(last.calls[i], version) == version && !grew) continue;
            const auto all = changes_of(c);
            if (!all.empty()) {
                more |= put(s.changes, all);
                for (const aspect& a : last.needed[i]) more |= put(s.while_needed[a], all);
            }
            inside(id, c, [&](const aspect& a, const changed& list) {
                for (const auto& [r, o] : handed(id, c, a)) if (r.index >= 0 && !r.owner) more |= put(s.while_needed[about(r)], list);
            });
            for (const sym g : called(c.callee)) if (const auto t = of_.find(g); t != of_.end()) {
                const auto kept = t->second.kept;
                for (const auto& [a, where] : kept) if (static_cast<std::size_t>(a.index) < c.args.size()) for (const auto& [r, o] : find(id, c.args[static_cast<std::size_t>(a.index)].later)) keeps(r, where);
                for (const auto& [a, where] : kept) for (const auto& [r, o] : handed(id, c, a)) keeps(r, where);
            }
        }
        return more;
    }

    // -------------------------------------------------------------- verdicts

    enum class sameness { no, perhaps, yes };
    sameness same(const place& a, const place& b) {
        if (a.key == b.key) {
            const std::string& k = text(a.key);
            if (k.ends_with("[]") || k[0] == 't' || k[0] == 'i' || k[0] == 'r' || k[0] == 'n') return sameness::perhaps;
            if (k[0] != 'f') return sameness::yes;
            if (!a.object || !b.object) return sameness::perhaps;
            if (a.object == b.object) return sameness::yes;
            // this->a.m and this->b.m are different, and so are members of two variables.
            // this->m and other->m need not be, and neither need left->m and right->m.
            const std::string &x = text(a.object), &y = text(b.object);
            if (x.find(pointed) != std::string::npos || y.find(pointed) != std::string::npos) return sameness::perhaps;
            const auto root = [](const std::string& s) { return s.substr(0, s.find(member)); };
            const auto own = [](char c) { return c == 'L' || c == 'G'; };
            if (root(x) == root(y)) return sameness::no;
            return (x[0] == 'L' && y[0] != 'R') || (y[0] == 'L' && x[0] != 'R') || (own(x[0]) && own(y[0])) ? sameness::no : sameness::perhaps;
        }
        const auto &p = containers(a.key), &q = containers(b.key);
        for (auto x = p.begin(), y = q.begin(); x != p.end() && y != q.end();)
            if (*x == *y) return sameness::perhaps;
            else if (*x < *y) ++x;
            else ++y;
        return sameness::no;
    }

    // Whether the fast type's iterators return copies of the keys, so that later
    // changes do not matter, but pointers to what they return do.
    static bool copies_keys(const place_info& i) { return i.kind == family::ordered_set && i.remembers; }

    void hit(const reach& r, const origin& o, sym holder, sym use, const changed& list, sym through_call) {
        if (r.index >= 0 || r.end) return;
        for (const auto& [p, why] : list) {
            const auto s = same(r.of, p);
            if (s == sameness::no) continue;
            finding n{.how = o.how, .taken = o.loc, .holder = holder, .change = why.how, .change_at = why.loc, .use = use, .iterator = r.iterator};
            if (why.through) n.through = name_of(why.through), n.called_at = through_call;
            for (const sym k : containers(r.of.key)) {
                if (s == sameness::perhaps && !containers(p.key).contains(k)) continue;
                const auto info = a_.places.find(k);
                if (info == a_.places.end()) continue;
                const auto kind = info->second.kind;
                if (r.through_iterator && copies_keys(info->second)) { // See `copies`.
                    at_place(k, [&](report& x) { x.outlived.insert(n); });
                    continue;
                }
                const bool searches = r.iterator && !why.moves && (kind == family::unordered_map || kind == family::unordered_set || info->second.remembers);
                at_place(k, [&](report& x) { (searches ? x.searches : s == sameness::yes ? x.proof : x.maybe).insert(n); });
            }
        }
    }
    // With threads, a pointer may be in use while another thread changes the container.
    void share(const std::set<sym>& changing) {
        if (a_.threads.empty()) return;
        // What such code reaches, if the function `without` is not called.
        const auto reach = [&](sym without) {
            std::vector<sym> open, all;
            std::set<sym> seen;
            const auto visit = [&](sym g) { if (seen.insert(g).second && base(g) != without && a_.functions.contains(g)) open.push_back(g); };
            for (const auto& [f, at] : a_.threads) for (const sym g : targets(f)) visit(g);
            while (!open.empty()) {
                const sym g = open.back();
                open.pop_back();
                all.push_back(g);
                for (const auto& c : a_.functions.at(g).calls) if (c.listed) for (const sym h : targets(c.callee)) visit(h);
            }
            return all;
        };
        std::set<sym> used;
        std::map<sym, std::vector<sym>> variables; // Function: its variables that others use, such as its lambdas.
        for (const sym g : reach(0)) {
            const auto& f = a_.functions.at(g);
            const std::string own = "v:" + text(f.base) + "#";
            for (const sym k : f.touches) for (const sym d : containers(k)) {
                const auto& s = text(d);
                if (s[0] != 'v') used.insert(d);
                // Each thread has its own, unless a pointer to it got here some other way than through a call.
                else if (!s.starts_with(own) && text(k)[0] != 'p' && text(k)[0] != 'r') variables[a_.text(s.substr(2, s.rfind('#') - 2))].push_back(d);
            }
        }
        for (const auto& [f, list] : variables) for (const sym g : reach(f)) for (const sym k : a_.functions.at(g).touches) if (text(k)[0] != 'p' && text(k)[0] != 'r')
            for (const sym d : containers(k)) if (std::find(list.begin(), list.end(), d) != list.end()) used.insert(d);
        for (auto& [id, f] : a_.functions) for (const auto& h : f.held) for (const auto& [r, o] : find(id, h.held)) if (r.index < 0 && !r.end)
            for (const sym k : containers(r.of.key)) if (used.contains(k) && changing.contains(k))
                at_place(k, [&](report& x) { x.doubts.emplace(a_.text("is used by code that another thread may run, while this points into it"), h.loc); });
    }
    sym name_of(sym function) const { const auto it = a_.functions.find(function); return it == a_.functions.end() ? 0 : it->second.name; }

    void judge(sym id, const function& f) {
        const auto check = [&](const std::vector<live_loan>& live, const changed& list, sym at) {
            if (list.empty()) return;
            for (const auto& l : live) for (const auto& [r, o] : find(id, loans{l.which})) hit(r, o, l.holder, l.use, list, at);
        };
        const auto keep = [&](const reaches& held, sym where, sym loc) {
            for (const auto& [r, o] : held) {
                if (r.index >= 0 || r.end) continue;
                finding n{.how = o.how, .taken = o.loc, .iterator = r.iterator, .kept = where, .kept_at = loc};
                for (const sym k : containers(r.of.key)) if (const auto info = a_.places.find(k); info != a_.places.end())
                    at_place(k, [&](report& x) {
                        const bool searches = n.iterator && (info->second.kind == family::unordered_map || info->second.kind == family::unordered_set || info->second.remembers);
                        (r.through_iterator && copies_keys(info->second) ? x.copies : searches ? x.searches : x.maybe).insert(n);
                    });
            }
        };
        for (const auto& c : f.changes) check(c.live, {{c.of, cause{c.how, c.loc, 0, c.moves}}}, c.loc);
        for (const auto& c : f.calls) if (c.listed) {
            check(c.live, changes_of(c), c.loc);
            // Such as the constructor of a new value. std::map allows it in most cases.
            if (!c.busy.empty()) for (const auto& [p, why] : changes_of(c)) for (const auto& q : c.busy) if (same(p, q) != sameness::no)
                for (const sym k : containers(q.key)) at_place(k, [&](report& x) { x.std_only.emplace(a_.text("runs code that may change the same container, " + text(a_.functions.contains(c.callee) ? a_.functions.at(c.callee).name : c.callee)), c.loc); });
            inside(id, c, [&](const aspect& a, const changed& list) {
                for (const auto& [r, o] : handed(id, c, a)) hit(r, o, 0, 0, list, c.loc);
            });
            for (const sym g : called(c.callee)) if (const auto t = of_.find(g); t != of_.end())
                for (const auto& [a, where] : t->second.kept) {
                    keep(handed(id, c, a), where.first, where.second);
                    if (static_cast<std::size_t>(a.index) < c.args.size()) keep(find(id, c.args[static_cast<std::size_t>(a.index)].later), where.first, where.second);
                }
            for (const sym g : called(c.callee)) {
                const bool nothing = !c.outside && g == c.callee && text(g)[0] == '*' && targets(g).size() == 1;
                if (!unseen(g) && !nothing) continue;
                const std::string what = nothing ? "a function that the program got from elsewhere" : text(a_.called[g]) + ", whose source is not among the files";
                const sym who = a_.text(what), why = a_.text("is passed to " + what);
                for (const auto& a : c.args) {
                    keep(find(id, a.held), who, c.loc);
                    keep(find(id, a.later), who, c.loc);
                    for (const auto& p : a.containers) doubt(p.key, why, c.loc);
                }
                if (const auto it = a_.reach.find(g); it != a_.reach.end()) for (const sym k : it->second) doubt(k, a_.text("can be reached by " + what), c.loc);
                if (!nothing) for (auto& [k, i] : a_.places) if (i.declared && i.external) doubt(k, a_.text("can be reached by " + what), c.loc);
            }
        }
        for (const auto& e : f.escapes) if (!e.named) keep(find(id, e.held), e.where, e.loc); // The others are followed by their variable.
        for (const auto& e : f.copies) for (const auto& [r, o] : find(id, e.held)) {
            if (r.index >= 0 || !r.through_iterator) continue;
            for (const sym k : containers(r.of.key)) if (const auto i = a_.places.find(k); i != a_.places.end() && copies_keys(i->second) && !e.named)
                at_place(k, [&](report& x) { x.copies.insert({.how = o.how, .taken = o.loc, .kept = e.where, .kept_at = e.loc}); });
        }
    }
};

} // namespace

std::map<sym, report> link(facts& all) { return linker(all).run(); }
