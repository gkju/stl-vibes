// Second pass: follows pointers and changes through calls, over the whole
// program, and decides for each container.
#include "link.hpp"

#include <algorithm>
#include <functional>

void merge(facts& all, const facts& one) {
    std::vector<sym> to(one.text.size());
    for (std::size_t i = 0; i < to.size(); ++i) to[i] = all.text(one.text[static_cast<sym>(i)]);
    const auto t = [&](sym& s) { s = to[static_cast<std::size_t>(s)]; };
    const auto tp = [&](place& p) { t(p.key), t(p.object); };
    const auto tl = [&](std::vector<live_loan>& v) { for (auto& l : v) t(l.holder), t(l.use); };

    for (auto [key, i] : one.places) {
        sym k = key;
        t(k), t(i.name), t(i.type), t(i.loc);
        const auto [it, added] = all.places.try_emplace(k, i);
        if (!added && i.declared && !it->second.declared) it->second = i;
    }
    std::set<sym> fresh;
    for (auto [key, f] : one.functions) {
        sym id = key;
        t(id);
        if (all.functions.contains(id)) continue; // Another file includes the same header.
        fresh.insert(id);
        t(f.name);
        for (auto& l : f.table) tp(l.of), t(l.variable), t(l.how), t(l.loc);
        for (auto& c : f.calls) {
            t(c.callee), t(c.loc), tl(c.live);
            for (auto& a : c.args) {
                t(a.object);
                for (auto& p : a.containers) tp(p);
            }
        }
        for (auto& c : f.changes) tp(c.of), t(c.how), t(c.loc), tl(c.live);
        for (auto& e : f.escapes) t(e.where), t(e.loc);
        for (auto& e : f.copies) t(e.where), t(e.loc);
        all.functions.emplace(id, std::move(f));
    }
    for (auto [a, b] : one.names) t(a), tp(b), all.names.emplace_back(a, b);
    for (auto [a, b] : one.overriders) t(a), t(b), all.overriders.emplace_back(a, b);
    for (auto [key, list] : one.stored) {
        sym v = key;
        t(v);
        for (auto& [f, l] : list) if (t(f); fresh.contains(f)) all.stored[v].emplace_back(f, l);
    }
    for (sym s : one.unread) t(s), all.unread.push_back(s);
    for (auto [p, a, b] : one.handed_out) tp(p), t(a), t(b), all.handed_out.emplace_back(p, a, b);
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
    for (auto e : one.algorithms) t(e.file), t(e.to), all.algorithms.insert(e);
    for (auto o : one.obstacles) t(o.site), t(o.why), t(o.loc), all.obstacles.insert(o);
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

struct cause { sym how = 0, loc = 0, through = 0; };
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
    std::map<sym, std::vector<sym>> overriders_;
    std::map<sym, std::set<sym>> names_;
    std::map<sym, std::set<sym>> means_; // resolve(), remembered.
    std::map<sym, report> out_;

public:
    explicit linker(facts& a) : a_(a) {
        for (const auto& [f, g] : a.overriders) overriders_[f].push_back(g);
        for (const auto& [n, p] : a.names) names_[n].insert(p.key);
    }

    std::map<sym, report> run() {
        for (auto& [id, f] : a_.functions) name_parameters(f);
        for (bool again = true; again;) {
            again = false;
            for (auto& [id, f] : a_.functions) again |= summarise(id, f);
        }
        for (auto& [key, info] : a_.places) if (info.declared) out_[key];
        for (auto& [id, f] : a_.functions) judge(id, f);
        // A pointer kept for later is harmless if the container never changes.
        std::set<sym> changing;
        for (const auto& [id, f] : a_.functions) for (const auto& c : f.changes) for (const sym k : resolve(c.of.key)) changing.insert(k);
        for (const auto& [p, who, at] : a_.handed_out) if (!a_.functions.contains(who)) for (const sym k : resolve(p.key)) changing.insert(k), at_place(k, [&](report& r) { r.unseen.emplace(who, at); });
        for (const auto& [p, how, at] : a_.std_only) for (const sym k : resolve(p.key)) at_place(k, [&](report& r) { r.std_only.emplace(how, at); });
        for (auto& [k, r] : out_) {
            if (!changing.contains(k)) r.maybe.clear(), r.unseen.clear();
            r.answer = !r.proof.empty() || !r.std_only.empty() ? verdict::stable : !r.maybe.empty() || !r.unseen.empty() ? verdict::unsure : verdict::movable;
        }
        return std::move(out_);
    }

private:
    const std::string& text(sym s) const { return a_.text[s]; }
    template<class F>
    void at_place(sym k, F f) { if (const auto it = out_.find(k); it != out_.end()) f(it->second); }

    std::vector<sym> targets(sym callee) const {
        std::vector<sym> r{callee};
        if (const auto it = overriders_.find(callee); it != overriders_.end()) r.insert(r.end(), it->second.begin(), it->second.end());
        return r;
    }
    static std::string parameter(int i, const std::string& f) { return "p:" + std::to_string(i) + ":" + f; }

    void name_parameters(const function& f) {
        for (const auto& c : f.calls) if (c.listed)
            for (const sym g : targets(c.callee)) for (std::size_t i = 0; i < c.args.size(); ++i) for (const auto& p : c.args[i].containers)
                names_[a_.text(parameter(static_cast<int>(i), text(g)))].insert(p.key);
    }

    // The declared containers that a key may stand for.
    const std::set<sym>& resolve(sym key) {
        if (const auto it = means_.find(key); it != means_.end()) return it->second;
        std::set<sym> seen{key}, r;
        std::vector<sym> open{key};
        while (!open.empty()) {
            const sym k = open.back();
            open.pop_back();
            std::string s = text(k);
            std::string end;
            if (s.ends_with("[]")) s.resize(s.size() - 2), end = "[]";
            const auto it = names_.find(a_.text(s));
            if (it == names_.end() || it->second.empty()) { r.insert(k); continue; }
            for (const sym n : it->second) {
                const sym m = end.empty() || text(n).ends_with("[]") || text(n).starts_with("t:") ? n : a_.text(text(n) + end);
                if (seen.insert(m).second) open.push_back(m);
            }
        }
        return means_[key] = std::move(r);
    }

    // The same object, seen from the caller.
    sym object_outside(sym object, const call_site& c) {
        const std::string& s = text(object);
        if (s.empty() || s[0] != 'P') return 0;
        const auto dot = s.find('.');
        const auto i = static_cast<std::size_t>(std::stoi(s.substr(1)));
        if (i >= c.args.size() || !c.args[i].object) return 0;
        const std::string path = dot == std::string::npos ? "" : s.substr(dot);
        const std::string whole = text(c.args[i].object) + path;
        return std::count(whole.begin(), whole.end(), '.') > 5 ? 0 : a_.text(whole);
    }
    std::vector<place> outside(place p, const call_site& c, sym callee) {
        std::string s = text(p.key);
        std::string end;
        if (s.ends_with("[]")) s.resize(s.size() - 2), end = "[]";
        if (s.starts_with("p:")) {
            const auto colon = s.find(':', 2);
            if (s.compare(colon + 1, std::string::npos, text(callee)) == 0) {
                const auto i = static_cast<std::size_t>(std::stoi(s.substr(2)));
                std::vector<place> r;
                if (i < c.args.size()) for (place q : c.args[i].containers) {
                    if (!end.empty() && !text(q.key).ends_with("[]") && !text(q.key).starts_with("t:")) q = {a_.text(text(q.key) + end), 0};
                    r.push_back(q);
                }
                return r;
            }
        }
        return {{p.key, object_outside(p.object, c)}};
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
    void find(sym id, const function& f, int which, reaches& to, std::set<std::pair<sym, int>>& busy, bool followed = false) {
        if (!busy.emplace(id, which * 2 + followed).second) return;
        const loan& l = f.table[static_cast<std::size_t>(which)];
        const auto put = [&](reach r, origin o) {
            if (l.followed || followed) {
                r.through_iterator |= r.iterator;
                r.iterator = r.end = false;
                if (r.index >= 0) r.followed = true;
            }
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
            for (const sym g : targets(c.callee)) {
                const auto s = of_.find(g);
                if (s == of_.end()) continue;
                for (const auto& [r, o] : s->second.returned) {
                    if (r.index < 0) for (const auto& p : outside(r.of, c, g)) { reach q = r; q.of = p; put(q, {o.how, c.loc}); }
                    else if (static_cast<std::size_t>(r.index) < c.args.size()) for (const int w : c.args[static_cast<std::size_t>(r.index)].held) {
                        reaches part;
                        find(id, f, w, part, busy, l.followed || followed || r.followed);
                        for (auto [q, from] : pick(part, r.stored)) to.try_emplace(with(q, r.within || l.within), from);
                    }
                }
            }
            break;
        }
        case loan::captured:
            if (const auto it = a_.stored.find(l.variable); it != a_.stored.end())
                for (const auto& [g, list] : it->second) for (const int w : list) {
                    reaches inner;
                    find(g, a_.functions.at(g), w, inner, busy);
                    for (const auto& [r, o] : inner) if (r.index < 0) put(r, o);
                }
            break;
        }
    }
    reaches find(sym id, const function& f, const loans& all) {
        reaches r;
        for (const int w : all) {
            std::set<std::pair<sym, int>> busy;
            find(id, f, w, r, busy);
        }
        return r;
    }

    changed changes_of(const call_site& c) {
        changed r;
        for (const sym g : targets(c.callee)) if (const auto s = of_.find(g); s != of_.end())
            for (const auto& [p, why] : s->second.changes) for (const auto& q : outside(p, c, g)) r.try_emplace(q, cause{why.how, why.loc, g});
        return r;
    }
    // What the caller hands over for an aspect of a parameter.
    reaches handed(sym id, const function& f, const call_site& c, const aspect& a) {
        reaches r;
        if (static_cast<std::size_t>(a.index) >= c.args.size()) return r;
        for (auto [q, o] : pick(find(id, f, c.args[static_cast<std::size_t>(a.index)].held), a.stored)) {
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
    void inside(const call_site& c, F f) {
        for (const sym g : targets(c.callee)) if (const auto s = of_.find(g); s != of_.end())
            for (const auto& [which, list] : s->second.while_needed) {
                changed r;
                for (const auto& [p, why] : list) for (const auto& q : outside(p, c, g)) r.try_emplace(q, cause{why.how, why.loc, g});
                if (!r.empty()) f(which, r);
            }
    }

    static bool put(changed& to, const changed& from) {
        const auto n = to.size();
        to.insert(from.begin(), from.end());
        return to.size() != n;
    }

    bool summarise(sym id, const function& f) {
        summary s = of_[id];
        bool more = false;
        const auto returned = find(id, f, f.returned);
        const auto n = s.returned.size();
        s.returned.insert(returned.begin(), returned.end());
        more |= s.returned.size() != n;

        const auto needed = [&](const std::vector<live_loan>& live, const changed& c) {
            if (c.empty()) return;
            for (const auto& l : live) for (const auto& [r, o] : find(id, f, loans{l.which})) if (r.index >= 0) more |= put(s.while_needed[about(r)], c);
        };
        for (const auto& c : f.changes) {
            const changed one{{c.of, cause{c.how, c.loc, 0}}};
            more |= put(s.changes, one);
            needed(c.live, one);
        }
        for (const auto& c : f.calls) if (c.listed) {
            const auto all = changes_of(c);
            more |= put(s.changes, all);
            needed(c.live, all);
            inside(c, [&](const aspect& a, const changed& list) {
                for (const auto& [r, o] : handed(id, f, c, a)) if (r.index >= 0) more |= put(s.while_needed[about(r)], list);
            });
            for (const sym g : targets(c.callee)) if (const auto t = of_.find(g); t != of_.end()) {
                const auto kept = t->second.kept;
                for (const auto& [a, where] : kept) for (const auto& [r, o] : handed(id, f, c, a)) if (r.index >= 0) more |= s.kept.try_emplace(about(r), where).second;
            }
        }
        for (const auto& e : f.escapes) for (const auto& [r, o] : find(id, f, e.held)) if (r.index >= 0) more |= s.kept.try_emplace(about(r), e.where, e.loc).second;
        if (more) of_[id] = std::move(s);
        return more;
    }

    // -------------------------------------------------------------- verdicts

    enum class sameness { no, perhaps, yes };
    sameness same(const place& a, const place& b) {
        if (a.key == b.key) {
            const std::string& k = text(a.key);
            if (k.ends_with("[]")) return sameness::perhaps;
            if (k[0] != 'f') return k[0] == 't' ? sameness::perhaps : sameness::yes;
            if (!a.object || !b.object) return sameness::perhaps;
            if (a.object == b.object) return sameness::yes;
            // this->a.m and this->b.m are different; this->m and other->m need not be.
            const std::string &x = text(a.object), &y = text(b.object);
            return x.substr(0, x.find('.')) == y.substr(0, y.find('.')) ? sameness::no : sameness::perhaps;
        }
        const char x = text(a.key)[0], y = text(b.key)[0];
        if (x != 'p' && x != 'r' && y != 'p' && y != 'r' && !names_.contains(a.key) && !names_.contains(b.key) && !text(a.key).ends_with("[]")) return sameness::no;
        const auto &p = resolve(a.key), &q = resolve(b.key);
        return std::any_of(p.begin(), p.end(), [&](sym k) { return q.contains(k); }) ? sameness::perhaps : sameness::no;
    }

    void hit(const reach& r, const origin& o, sym holder, sym use, const changed& list, sym through_call) {
        if (r.index >= 0 || r.end) return;
        for (const auto& [p, why] : list) {
            const auto s = same(r.of, p);
            if (s == sameness::no) continue;
            finding n{.how = o.how, .taken = o.loc, .holder = holder, .change = why.how, .change_at = why.loc, .use = use, .iterator = r.iterator};
            if (why.through) n.through = name_of(why.through), n.called_at = through_call;
            for (const sym k : resolve(r.of.key)) {
                if (s == sameness::perhaps && !resolve(p.key).contains(k)) continue;
                const auto info = a_.places.find(k);
                if (info == a_.places.end()) continue;
                const auto kind = info->second.kind;
                const bool searches = r.iterator && (kind == family::unordered_map || kind == family::unordered_set || info->second.remembers);
                at_place(k, [&](report& x) { (searches ? x.searches : s == sameness::yes ? x.proof : x.maybe).insert(n); });
            }
        }
    }
    sym name_of(sym function) const { const auto it = a_.functions.find(function); return it == a_.functions.end() ? 0 : it->second.name; }

    void judge(sym id, const function& f) {
        const auto check = [&](const std::vector<live_loan>& live, const changed& list, sym at) {
            if (list.empty()) return;
            for (const auto& l : live) for (const auto& [r, o] : find(id, f, loans{l.which})) hit(r, o, l.holder, l.use, list, at);
        };
        const auto keep = [&](const reaches& held, sym where, sym loc) {
            for (const auto& [r, o] : held) {
                if (r.index >= 0 || r.end) continue;
                finding n{.how = o.how, .taken = o.loc, .iterator = r.iterator, .kept = where, .kept_at = loc};
                for (const sym k : resolve(r.of.key)) if (const auto info = a_.places.find(k); info != a_.places.end())
                    at_place(k, [&](report& x) {
                        const bool searches = n.iterator && (info->second.kind == family::unordered_map || info->second.kind == family::unordered_set || info->second.remembers);
                        (searches ? x.searches : x.maybe).insert(n);
                    });
            }
        };
        for (const auto& c : f.changes) check(c.live, {{c.of, cause{c.how, c.loc, 0}}}, c.loc);
        for (const auto& c : f.calls) if (c.listed) {
            check(c.live, changes_of(c), c.loc);
            inside(c, [&](const aspect& a, const changed& list) {
                for (const auto& [r, o] : handed(id, f, c, a)) hit(r, o, 0, 0, list, c.loc);
            });
            for (const sym g : targets(c.callee)) if (const auto t = of_.find(g); t != of_.end())
                for (const auto& [a, where] : t->second.kept) keep(handed(id, f, c, a), where.first, where.second);
        }
        for (const auto& e : f.escapes) keep(find(id, f, e.held), e.where, e.loc);
        for (const auto& e : f.copies) for (const auto& [r, o] : find(id, f, e.held)) {
            if (r.index >= 0 || !r.through_iterator) continue;
            for (const sym k : resolve(r.of.key)) if (const auto i = a_.places.find(k); i != a_.places.end() && (i->second.kind == family::unordered_map || i->second.kind == family::ordered_map))
                at_place(k, [&](report& x) { x.copies.insert({.how = o.how, .taken = o.loc, .kept = e.where, .kept_at = e.loc}); });
        }
    }
};

} // namespace

std::map<sym, report> link(facts& all) { return linker(all).run(); }
