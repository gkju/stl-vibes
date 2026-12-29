// First pass: reads one source file and writes down, for each function, which
// variables and temporaries may point into which container, and which of them are
// still needed when a container may change.
//
// "Can be fast" has to mean that every pointer is accounted for. So whatever this
// file does not know how to follow is written down as an escape or a doubt, and
// a container whose name it cannot find out counts as any container of that type.
#include "order.hpp"
#include "types.hpp"

#include <clang/AST/ASTConsumer.h>
#include <clang/AST/ParentMap.h>
#include <clang/AST/RecursiveASTVisitor.h>
#include <clang/AST/StmtOpenMP.h>
#include <clang/Analysis/Analyses/PostOrderCFGView.h>
#include <clang/Analysis/CFG.h>
#include <clang/Frontend/CompilerInstance.h>
#include <clang/Tooling/Tooling.h>

#include <deque>
#include <set>

namespace {

// Functions that are not in the source under a name of their own.
std::string end_of(file& f, const CXXRecordDecl* r) { return "~:" + f.id(r); }      // What happens when an r is destroyed.
std::string start_of(file& f, const Decl* d) { return "=:" + f.id(d); }             // An initialiser or default argument.
constexpr const char* any_function = "*";          // One that the program took the address of or gave away.
constexpr const char* any_cleanup = "*~";          // One that a std::function or std::shared_ptr calls at its end.
constexpr const char* any_override = "*v";         // One that overrides a virtual function of the standard library.
std::string any_of_type(file& f, const FunctionProtoType* t) {
    std::string s = "*:" + t->getReturnType().getCanonicalType().getAsString(f.policy) + "(";
    for (const auto p : t->param_types()) s += p.getCanonicalType().getUnqualifiedType().getAsString(f.policy) + ",";
    return s + ")";
}
const VarDecl* variable(const ValueDecl* d) {
    if (const auto* b = dyn_cast_or_null<BindingDecl>(d)) return dyn_cast_or_null<VarDecl>(b->getDecomposedDecl());
    return dyn_cast_or_null<VarDecl>(d);
}

// What one file knows about the functions outside the program.
struct world {
    file& f;
    outside others{f};
    std::set<const FunctionDecl*> kept_;

    explicit world(file& x) : f(x) {}
    // d may be called by code that got a pointer to it.
    void given_away(const FunctionDecl* d, const std::string& to = any_function) {
        if (f.foreign(d)) return kept(d, to);
        const sym id = f.text(f.id(d));
        f.out.overriders.emplace_back(f.text(to), id);
        if (const auto* t = d->getType()->getAs<FunctionProtoType>()) f.out.overriders.emplace_back(f.text(any_of_type(f, t)), id);
    }
    // The library keeps its function d, and will call it later.
    void kept(const FunctionDecl* d, const std::string& to) {
        if (!kept_.insert(d->getCanonicalDecl()).second) return;
        const auto& e = others.of(d);
        const sym t = f.text(to);
        for (const auto* g : e.calls) f.out.overriders.emplace_back(t, f.text(f.id(g)));
        for (const auto* r : e.destroys) f.out.overriders.emplace_back(t, f.text(end_of(f, r)));
        if (e.indirect && to != any_function) f.out.overriders.emplace_back(t, f.text(any_function));
        if (e.cleans_up && to != any_cleanup) f.out.overriders.emplace_back(t, f.text(any_cleanup));
        if (e.overridden && to != any_override) f.out.overriders.emplace_back(t, f.text(any_override));
        for (const auto* g : e.later) kept(g, any_function);
        for (const auto* g : e.cleanup) kept(g, any_cleanup);
        if (e.changes.empty()) return;
        const sym x = f.text(to + "!" + f.id(d));
        f.out.overriders.emplace_back(t, x);
        auto& fn = f.out.functions[x];
        fn.name = f.text("a function of the standard library");
        for (const auto& [r, moves] : e.changes) fn.changes.push_back({.of = {f.text((moves ? "i:" : "t:") + f.canon(r)), 0}, .moves = moves, .how = f.text(d->getNameAsString()), .loc = f.where(d->getLocation()), .live = {}});
    }
};

// ------------------------------------------------------------- one function

// Looks through a function's source for things that the reader has to know first.
class scan : public RecursiveASTVisitor<scan> {
    file& f_;
    outside& o_;

public:
    std::set<const VarDecl*> shared;   // Someone else may read or write it: its address was taken, or a lambda refers to it.
    std::set<const VarDecl*> changed;  // Pointers and iterators that do not always mean what they were made from.
    std::set<const ValueDecl*> uses;   // Variables and members with containers.
    std::string strange;               // Something that the reader cannot follow.
    std::set<const FunctionDecl*> calls;
    std::map<const Stmt*, const Expr*> argument_of;

    scan(file& f, outside& o) : f_(f), o_(o) {}
    bool shouldVisitImplicitCode() const { return true; }

    static const VarDecl* named(const Expr* e) {
        for (;;) {
            e = e->IgnoreParenImpCasts();
            if (const auto* m = dyn_cast<MemberExpr>(e); m && !m->isArrow() && isa<FieldDecl>(m->getMemberDecl())) e = m->getBase();
            else if (const auto* a = dyn_cast<ArraySubscriptExpr>(e)) e = a->getBase();
            else break;
        }
        const auto* d = dyn_cast<DeclRefExpr>(e);
        return d ? variable(d->getDecl()) : nullptr;
    }
    bool TraverseLambdaExpr(LambdaExpr* l) {
        for (const auto& c : l->captures()) if (c.capturesVariable()) if (const auto* v = variable(c.getCapturedVar())) {
            if (c.getCaptureKind() == LCK_ByRef) shared.insert(v), changed.insert(v);
            uses.insert(v);
            if (v->isInitCapture() && v->getInit()) TraverseStmt(const_cast<Expr*>(v->getInit()));
        }
        return true;
    }
    bool TraverseUnaryExprOrTypeTraitExpr(UnaryExprOrTypeTraitExpr*) { return true; }
    bool TraverseCXXNoexceptExpr(CXXNoexceptExpr*) { return true; }
    bool TraverseInitListExpr(InitListExpr* l) { return TraverseSynOrSemInitListExpr(converted(l)); }

    bool VisitUnaryOperator(UnaryOperator* u) {
        if (u->getOpcode() == UO_AddrOf && !argument_of.count(u)) if (const auto* v = named(u->getSubExpr())) shared.insert(v), changed.insert(v);
        return true;
    }
    bool VisitVarDecl(VarDecl* v) {
        if (v->getType()->isReferenceType() && v->getInit() && !v->isImplicit()) if (const auto* w = named(v->getInit())) shared.insert(w), changed.insert(w);
        if (f_.mentions_container(v->getType())) uses.insert(v);
        if (v->hasAttr<CleanupAttr>()) strange = "__attribute__((cleanup))";
        return true;
    }
    bool VisitInitListExpr(InitListExpr* l) {
        if (const auto* r = record(l->getType()); r && !l->isSemanticForm() && l->getSemanticForm()) return true;
        if (const auto* r = record(l->getType()); r && l->isSemanticForm()) {
            unsigned i = 0;
            for (const auto* x : r->fields()) {
                if (i + r->getNumBases() >= l->getNumInits()) break;
                if (x->getType()->isReferenceType()) if (const auto* v = named(l->getInit(i + r->getNumBases()))) shared.insert(v), changed.insert(v);
                ++i;
            }
        }
        return true;
    }
    void arguments(const Expr* call, const FunctionDecl* d, llvm::ArrayRef<const Expr*> args, unsigned skip) {
        // An unseen function could keep the address. The linker finds out about others.
        const bool keeps = isa<CXXConstructExpr>(call) && d && !f_.foreign(d);
        for (unsigned i = 0; i < args.size(); ++i) {
            const auto* e = args[i]->IgnoreParenImpCasts();
            const auto* u = dyn_cast<UnaryOperator>(e);
            const bool address = u && u->getOpcode() == UO_AddrOf;
            if (address) argument_of[u] = call;
            const auto* v = named(address ? u->getSubExpr() : e);
            if (!v) continue;
            const QualType p = d && i >= skip && i - skip < d->getNumParams() ? d->getParamDecl(i - skip)->getType() : QualType();
            const bool reference = address || p.isNull() || p->isReferenceType();
            if (!reference) continue;
            if (address || p.isNull() || !p->getPointeeType().isConstQualified()) changed.insert(v);
            if ((keeps && (address || f_.refers(call->getType(), v->getType()))) || f_.refers(call->isGLValue() ? f_.ast.getLValueReferenceType(call->getType()) : call->getType(), v->getType())) {
                // A reference to something else than the variable: v.front(), *it.
                const auto* m = d ? dyn_cast<CXXMethodDecl>(d) : nullptr;
                if (d && f_.foreign(d) && ((m && m->isInstance() && i < skip + 1) || (d->getIdentifier() && in(d->getName(), {"get", "forward", "move", "as_const", "max", "min", "begin", "end", "cbegin", "cend", "rbegin", "rend", "data", "size", "next", "prev", "make_pair", "back_inserter", "inserter"})))) continue;
                shared.insert(v), changed.insert(v);
            }
        }
    }
    bool VisitCallExpr(CallExpr* c) {
        const auto* d = c->getDirectCallee();
        const auto* m = dyn_cast_or_null<CXXMethodDecl>(d);
        const bool with_object = isa<CXXOperatorCallExpr>(c) && m && m->isInstance();
        arguments(c, d, {c->getArgs(), c->getNumArgs()}, with_object);
        if (const auto* o = dyn_cast<CXXOperatorCallExpr>(c); o && o->getOperator() == OO_Equal) if (const auto* v = named(o->getArg(0))) changed.insert(v);
        if (d && !f_.foreign(d)) calls.insert(d);
        if (d && d->getIdentifier() && d->getName().ends_with("setjmp")) strange = "setjmp";
        return true;
    }
    bool VisitCXXConstructExpr(CXXConstructExpr* c) {
        if (!f_.foreign(c->getConstructor())) calls.insert(c->getConstructor());
        return arguments(c, c->getConstructor(), {c->getArgs(), c->getNumArgs()}, 0), true;
    }
    bool VisitBinaryOperator(BinaryOperator* b) {
        if (b->getOpcode() == BO_Assign) if (const auto* v = named(b->getLHS())) changed.insert(v);
        return true;
    }
    bool VisitDeclRefExpr(DeclRefExpr* d) {
        if (const auto* v = variable(d->getDecl()); v && f_.mentions_container(v->getType())) uses.insert(v);
        return true;
    }
    bool VisitMemberExpr(MemberExpr* m) {
        if (f_.mentions_container(m->getMemberDecl()->getType()) && !isa<FunctionDecl>(m->getMemberDecl())) uses.insert(m->getMemberDecl());
        return true;
    }
    bool VisitStmt(Stmt* s) {
        if (isa<AsmStmt>(s)) strange = "assembly";
        else if (isa<CoroutineBodyStmt, CoawaitExpr, CoyieldExpr, CoreturnStmt>(s)) strange = "a coroutine";
        else if (isa<OMPExecutableDirective>(s)) strange = "OpenMP";
        else if (isa<CXXInheritedCtorInitExpr>(s)) strange = "an inherited constructor";
        else if (isa<SEHTryStmt, IndirectGotoStmt>(s)) strange = "a jump";
        return true;
    }
};

class reader {
    using vars = std::set<const void*>;
    using state = std::map<const void*, loans>;

    world& w_;
    file& f_;
    const FunctionDecl* fn_; // Null for the initialiser of a variable or member.
    const Decl* at_;
    Stmt* body_;
    std::string id_;
    function& to_;
    ParentMap parents_;
    scan seen_;
    std::map<loan, int> numbers_;
    std::map<std::pair<const void*, const void*>, int> sites_;
    std::set<const VarDecl*> captured_;
    std::set<const Expr*> parts_; // What a constructor makes its bases and members with.
    vars pinned_; // Always needed.
    vars temporaries_; // Those whose end does something.
    state all_;   // Everything that each variable ever holds.
    const Expr* initial_ = nullptr;
    bool writing_ = false;
    llvm::DenseMap<llvm::PointerIntPair<const Expr*, 2>, loans> answers_; // See answer().
    const state* asking_ = nullptr;
    int asked_ = 0;
    static constexpr char this_ = 0, result_ = 0;

public:
    reader(world& w, const FunctionDecl* fn, function& to) : reader(w, fn, fn, fn->getBody(), w.f.id(fn), to) {
        if (const auto* c = dyn_cast<CXXConstructorDecl>(fn)) for (const auto* i : c->inits()) if (Expr* e = i->getInit()) {
            if (const auto* d = dyn_cast<CXXDefaultInitExpr>(e)) e = const_cast<Expr*>(d->getExpr());
            const Expr* x = e;
            while (isa<FullExpr, CXXBindTemporaryExpr>(x)) x = isa<FullExpr>(x) ? cast<FullExpr>(x)->getSubExpr() : cast<CXXBindTemporaryExpr>(x)->getSubExpr();
            parts_.insert(x);
            parents_.addStmt(e);
            seen_.TraverseStmt(e);
        }
    }
    reader(world& w, const Decl* at, const FunctionDecl* fn, Stmt* body, const std::string& id, function& to) : w_(w), f_(w.f), fn_(fn), at_(at), body_(body), id_(id), to_(to), parents_(body), seen_(w.f, w.others) { seen_.TraverseStmt(body); }

    void run() {
        CFG::BuildOptions o;
        o.setAllAlwaysAdd();
        o.AddInitializers = o.AddImplicitDtors = o.AddTemporaryDtors = o.AddCXXDefaultInitExprInCtors = true;
        // Clang can crash here if the file has errors.
        const bool sound = seen_.strange.empty() && !f_.ast.getDiagnostics().hasUncompilableErrorOccurred();
        const auto cfg = sound ? CFG::buildCFG(at_, body_, &f_.ast, o) : nullptr;
        if (!cfg) return blind();
        for (const auto* v : seen_.shared) pinned_.insert(v);
        pinned_.insert(&result_);
        for (const auto* b : *cfg) for (const auto& e : *b) if (const auto s = e.getAs<CFGStmt>()) {
            if (const auto* l = dyn_cast<LambdaExpr>(s->getStmt())) for (const auto& c : l->captures()) if (c.capturesVariable()) if (const auto* v = variable(c.getCapturedVar())) captured_.insert(v);
            if (const auto* d = dyn_cast<DeclStmt>(s->getStmt())) for (const auto* x : d->decls()) if (const auto* v = dyn_cast<VarDecl>(x); v && f_.carries(v->getType()) && !w_.others.death(v->getType().getNonReferenceType()).none()) pinned_.insert(v);
            if (const auto* t = dyn_cast<CXXBindTemporaryExpr>(s->getStmt()); t && f_.carries(t->getType()) && !w_.others.death(t->getType()).none()) pinned_.insert(t), temporaries_.insert(t);
        }

        std::map<const CFGBlock*, state> before;
        state& start = before[&cfg->getEntry()];
        if (method()) start[&this_] = {number({.from = loan::parameter, .index = 0}), number({.from = loan::parameter, .index = 0, .within = true, .stored = true})};
        if (fn_) for (const auto* p : fn_->parameters()) if (f_.carries(p->getType())) {
            const int i = static_cast<int>(p->getFunctionScopeIndex()) + 1;
            start[p] = {number({.from = loan::parameter, .index = i})};
            const auto t = p->getType();
            if ((t->isReferenceType() || t->isPointerType()) && f_.carries(t->getPointeeType())) add(start[p], {number({.from = loan::parameter, .index = i, .within = true, .stored = true})});
        }
        for (const auto* b : *cfg) for (const auto& e : *b) if (const auto c = e.getAs<CFGStmt>()) if (const auto* d = dyn_cast<DeclRefExpr>(c->getStmt()))
            if (const auto* v = variable(d->getDecl()); v && !mine(v) && v->hasLocalStorage() && (f_.carries(v->getType()) || halves(v))) {
                start[v] = of_variable(v, {});
                pinned_.insert(v); // The function around the lambda may need it afterwards.
            }

        if (!fn_) { // An initialiser: its value goes back.
            initial_ = dyn_cast<Expr>(body_);
        }
        const PostOrderCFGView view(cfg.get());
        std::vector<const CFGBlock*> order(view.begin(), view.end()); // Each block after those before it, except in loops.
        const std::set<const CFGBlock*> reached(order.begin(), order.end());
        for (const auto* b : *cfg) if (!reached.count(b)) order.push_back(b);
        // An exception may come from anywhere.
        std::vector<const CFGBlock*> handlers;
        for (const auto* b : order) if (isa_and_nonnull<CXXCatchStmt>(b->getLabel())) handlers.push_back(b);

        // Forwards: what each variable may point to.
        for (bool again = true; again;) {
            again = false;
            const auto join = [&](const CFGBlock* n, const state& s) {
                auto& into = before[n];
                for (const auto& [v, l] : s) {
                    auto& old = into[v];
                    const auto size = old.size();
                    add(old, l);
                    again |= old.size() != size;
                }
            };
            for (const auto* b : order) {
                state s = before[b];
                for (const auto& e : *b) {
                    for (const auto* h : handlers) join(h, s);
                    step(e, s);
                }
                for (const auto* h : handlers) join(h, s);
                for (const auto& n : b->succs()) if (n) join(n, s);
                for (const auto& [v, l] : s) add(all_[v], l);
            }
        }
        for (const auto* b : order) {
            state s = before[b];
            for (const auto& e : *b) {
                step(e, s);
                for (const auto& [v, l] : s) add(all_[v], l);
            }
        }
        // Backwards: which variables are still needed.
        std::map<const CFGBlock*, vars> needed;
        const auto handled = [&](vars& v) {
            for (const auto* h : handlers) if (const auto it = needed.find(h); it != needed.end()) v.insert(it->second.begin(), it->second.end());
        };
        const auto at_end = [&](const CFGBlock* b) {
            vars v;
            for (const auto& n : b->succs()) if (n) if (const auto it = needed.find(n); it != needed.end()) v.insert(it->second.begin(), it->second.end());
            return v;
        };
        for (bool again = true; again;) {
            again = false;
            for (const auto* b : llvm::reverse(order)) {
                vars v = at_end(b);
                handled(v);
                for (const auto& e : llvm::reverse(*b)) unstep(e, v), handled(v);
                auto& old = needed[b];
                if (old != v) old = std::move(v), again = true;
            }
        }
        // The ends of variables after a `throw`. For Clang nothing leads there, but they happen
        // on the way to a handler, here or in a function that called this one.
        std::set<const CFGBlock*> lost(cfg->begin(), cfg->end());
        std::vector<const CFGBlock*> todo{&cfg->getEntry()};
        todo.insert(todo.end(), handlers.begin(), handlers.end());
        while (!todo.empty()) {
            const auto* b = todo.back();
            todo.pop_back();
            if (lost.erase(b)) for (const auto& n : b->succs()) if (n) todo.push_back(n);
        }
        // Forwards once more, to write down what is needed at each change and call.
        writing_ = true;
        if (fn_) for (const auto* p : fn_->parameters()) if (const auto it = start.find(p); captured_.count(p) && it != start.end()) remember(p, it->second);
        for (const auto* b : order) {
            std::vector<vars> after(b->size());
            vars v = lost.count(b) ? vars{} : at_end(b);
            handled(v);
            for (std::size_t i = b->size(); i-- > 0;) {
                after[i] = v;
                after[i].insert(pinned_.begin(), pinned_.end());
                unstep((*b)[static_cast<unsigned>(i)], v), handled(v);
            }
            state s = lost.count(b) ? all_ : before[b];
            for (std::size_t i = 0; i < b->size(); ++i) {
                const auto& e = (*b)[static_cast<unsigned>(i)];
                if (const auto c = e.getAs<CFGStmt>()) {
                    if (const auto* x = dyn_cast<Expr>(c->getStmt())) note(x, s, after[i], b, i);
                } else if (const auto d = e.getAs<CFGImplicitDtor>()) ending(e, s, after[i], b, i);
                step(e, s);
            }
            if (initial_ && llvm::is_contained(cfg->getExit().preds(), b)) give_back(initial_, makes, s);
        }
    }
    QualType makes; // For an initialiser: the type of what it is for.
    // Nothing is known about this function.
    void blind() {
        const sym why = f_.text(seen_.strange.empty() ? "is used in a function that Clang makes no flow graph for" : "is used in a function with " + seen_.strange);
        for (const auto* g : seen_.calls) {
            if (seen_.strange == "OpenMP") f_.out.threads.emplace(f_.text(f_.id(g)), f_.where(body_->getBeginLoc()));
            call_site c;
            c.callee = f_.text(f_.id(g)), c.loc = f_.where(body_->getBeginLoc()), c.listed = c.outside = true;
            to_.calls.push_back(std::move(c));
        }
        for (const auto* v : seen_.uses) {
            if (f_.foreign(v)) continue;
            const auto* x = dyn_cast<VarDecl>(v);
            const std::string k = x ? f_.key(x) : "f:" + f_.id(v);
            for (const auto* end : {"", "[]"}) f_.out.doubts.emplace_back(f_.text(k + end), why, f_.where(body_->getBeginLoc()));
        }
        f_.out.unread.push_back(f_.text(id_));
    }

private:
    bool method() const { const auto* m = dyn_cast_or_null<CXXMethodDecl>(fn_); return m && m->isInstance() && !m->getParent()->isLambda(); }
    // What a lambda made for itself, as in [p = f()], stays from one call to the next.
    bool mine(const VarDecl* v) const { return fn_ && v->getDeclContext() == fn_ && !v->isInitCapture(); }

    int number(const loan& l) {
        const auto [it, added] = numbers_.try_emplace(l, static_cast<int>(to_.table.size()));
        if (added) to_.table.push_back(l);
        return it->second;
    }
    template<class F>
    loans each(const loans& from, F change) {
        loans r;
        for (const int i : from) {
            loan l = to_.table[static_cast<std::size_t>(i)];
            change(l);
            r.push_back(number(l));
        }
        std::sort(r.begin(), r.end());
        r.erase(std::unique(r.begin(), r.end()), r.end());
        return r;
    }
    // From an iterator or pointer to what it points to.
    loans follow(const loans& from) {
        return each(from, [](loan& l) {
            l.through_iterator |= l.iterator;
            l.iterator = l.end = false;
            if (l.from != loan::element) l.followed = true;
        });
    }
    loans moved(const loans& from) { return each(from, [](loan& l) { l.end = false; }); }
    loans itself(const loans& from) {
        loans r;
        std::copy_if(from.begin(), from.end(), std::back_inserter(r), [&](int i) { return !to_.table[static_cast<std::size_t>(i)].within; });
        return r;
    }
    loans within(const loans& from) { return each(from, [](loan& l) { l.within = true; }); }
    loans stored(const loans& from) {
        loans r;
        std::copy_if(from.begin(), from.end(), std::back_inserter(r), [&](int i) { return to_.table[static_cast<std::size_t>(i)].within; });
        return each(r, [](loan& l) { l.within = false; });
    }
    // What is stored in the thing itself, and in what that leads to.
    loans both(const loans& from) {
        auto r = from;
        add(r, within(from));
        return r;
    }
    int site(const void* e, const void* f = nullptr) {
        const auto [it, added] = sites_.try_emplace({e, f}, static_cast<int>(to_.calls.size()));
        if (added) to_.calls.emplace_back();
        return it->second;
    }
    // The graph may have the same call at several places. The end of a variable is there
    // once for each way out of its scope.
    static void fill(call_site& c, const std::vector<argument>& args, const std::vector<live_loan>& live) {
        if (!c.listed) {
            c.listed = true, c.args = args, c.live = live;
            return;
        }
        for (const auto& l : live) if (llvm::none_of(c.live, [&](const live_loan& o) { return o.which == l.which; })) c.live.push_back(l);
        c.args.resize(std::max(c.args.size(), args.size()));
        for (std::size_t i = 0; i < args.size(); ++i) {
            auto& to = c.args[i];
            add(to.held, args[i].held), add(to.later, args[i].later);
            for (const auto& p : args[i].containers) if (!llvm::is_contained(to.containers, p)) to.containers.push_back(p);
            if (to.object != args[i].object) to.object = 0;
        }
    }
    loans call_result(const Expr* e, const void* f = nullptr) { return {number({.from = loan::call, .index = site(e, f)})}; }

    // ----------------------------------------------------------- containers

    static const Expr* bare(const Expr* e) { return e->IgnoreParenImpCasts(); }

    // Names of objects, to tell a.m from b.m. See facts.hpp.
    std::string object(const Expr* e, int depth = 0) {
        if (depth > 6 || turned(e)) return "";
        e = e->IgnoreParenCasts();
        if (const auto* c = dyn_cast<ExprWithCleanups>(e)) e = c->getSubExpr()->IgnoreParenCasts();
        if (isa<CXXThisExpr>(e)) return method() ? "P0" : fn_ ? "Rthis" : "";
        if (const auto* u = dyn_cast<UnaryOperator>(e); u && (u->getOpcode() == UO_Deref || u->getOpcode() == UO_AddrOf)) return object(u->getSubExpr(), depth + 1);
        if (const auto* m = dyn_cast<MemberExpr>(e); m && isa<FieldDecl>(m->getMemberDecl())) {
            const auto b = object(m->getBase(), depth + 1);
            const auto t = m->getMemberDecl()->getType();
            return b.empty() ? b : b + (t->isPointerType() || t->isReferenceType() ? pointed : member) + m->getMemberDecl()->getNameAsString();
        }
        if (const auto* d = dyn_cast<DeclRefExpr>(e)) if (const auto* v = dyn_cast<VarDecl>(d->getDecl())) {
            if (v->getType()->isReferenceType() && v->getInit() && !isa<ParmVarDecl>(v)) return v->isCXXForRangeDecl() ? "R" + f_.key(v) : object(v->getInit(), depth + 1);
            const auto* p = dyn_cast<ParmVarDecl>(v);
            const bool leads = v->getType()->isReferenceType() || v->getType()->isPointerType();
            if (p && mine(v) && (leads ? !seen_.changed.count(v) || v->getType()->isReferenceType() : true)) return (leads ? "P" : "L") + (leads ? std::to_string(p->getFunctionScopeIndex() + 1) : f_.key(v));
            return (leads ? "R" : v->hasLocalStorage() && mine(v) ? "L" : "G") + f_.key(v);
        }
        return "";
    }

    using places = std::vector<place>;
    struct named_place { place p; QualType type; };
    place make(const std::string& key, const std::string& object = "") { return {f_.text(key), f_.text(object)}; }
    // Some container of this type.
    place some(QualType t) {
        t = t.getNonReferenceType();
        while (t->isPointerType()) t = t->getPointeeType();
        const auto* c = f_.container_in(t);
        if (!c) return {};
        const place p = make("t:" + f_.canon(c));
        f_.describe(p, "a container", t, {}, false);
        return p;
    }

    // A container inside something else: an element of a vector, a pair's half.
    places inside(const Expr* base, QualType t, SourceLocation l) {
        places r;
        if (t.getNonReferenceType()->isPointerType()) return {some(t)}; // It may point elsewhere.
        for (const auto& [p, type] : root(base)) {
            const std::string k = f_.out.text[p.key];
            if (k.starts_with("t:") || k.starts_with("i:") || !f_.contains(type, t)) return {some(t)};
            const place q = k.ends_with("[]") ? p : make(k + "[]");
            f_.describe(q, name(base) + "[]", t.getNonReferenceType(), l, false);
            f_.out.places[q.key].alias |= k.starts_with("r:") || k.starts_with("p:") || f_.out.places[p.key].alias;
            r.push_back(q);
        }
        if (r.empty()) r.push_back(some(t));
        return r;
    }
    std::string name(const Expr* e) {
        e = e->IgnoreParenCasts();
        if (const auto* d = dyn_cast<DeclRefExpr>(e)) return d->getDecl()->getNameAsString();
        if (const auto* m = dyn_cast<MemberExpr>(e)) return m->getMemberDecl()->getNameAsString();
        if (const auto* a = dyn_cast<ArraySubscriptExpr>(e)) return name(a->getBase()) + "[]";
        if (const auto* u = dyn_cast<UnaryOperator>(e)) return name(u->getSubExpr());
        if (const auto* c = dyn_cast<CXXMemberCallExpr>(e)) return name(c->getImplicitObjectArgument());
        if (const auto* c = dyn_cast<CXXOperatorCallExpr>(e)) return name(c->getArg(0)) + (c->getOperator() == OO_Subscript ? "[]" : "");
        return isa<CXXThisExpr>(e) ? "this" : "an object";
    }
    // Library functions that return something in, or an iterator to, their first argument.
    static bool leads_to_first(const FunctionDecl* d) {
        return d->getIdentifier() && in(d->getName(), {"begin", "cbegin", "rbegin", "crbegin", "end", "cend", "rend", "crend", "data", "get", "move", "forward", "as_const", "move_if_noexcept", "next", "prev", "back_inserter", "front_inserter", "inserter", "addressof",
                                                       "make_move_iterator", "make_reverse_iterator", "launder"});
    }
    // Whether e makes one kind of object out of another, such as out of a void*.
    static bool turned(const Expr* e) {
        while (true) {
            e = e->IgnoreParens();
            const auto* c = dyn_cast<CastExpr>(e);
            if (!c) return false;
            const auto k = c->getCastKind();
            if (k == CK_IntegralToPointer || k == CK_LValueBitCast || k == CK_LValueToRValueBitCast) return true;
            if (k == CK_BitCast) {
                const auto to = c->getType(), from = c->getSubExpr()->getType();
                if (!to->isPointerType() || !from->isPointerType() || !to->getPointeeType().getCanonicalType().getUnqualifiedType().getTypePtr()->isVoidType()) return true;
            }
            e = c->getSubExpr();
        }
    }
    // What an expression reaches into: the variable or member it starts from.
    // Empty if that is not known.
    std::vector<named_place> root(const Expr* e, int depth = 0) {
        if (depth > 12 || turned(e)) return {};
        e = e->IgnoreParenCasts();
        if (const auto* c = dyn_cast<FullExpr>(e)) return root(c->getSubExpr(), depth + 1);
        if (const auto* m = dyn_cast<MaterializeTemporaryExpr>(e)) return root(m->getSubExpr(), depth + 1);
        if (const auto* c = dyn_cast<CXXBindTemporaryExpr>(e)) return root(c->getSubExpr(), depth + 1);
        if (const auto* c = dyn_cast<CXXConstructExpr>(e)) return c->getNumArgs() == 1 ? root(c->getArg(0), depth + 1) : std::vector<named_place>{};
        if (const auto* d = dyn_cast<DeclRefExpr>(e)) {
            const auto* v = variable(d->getDecl());
            if (!v) return {};
            const auto t = v->getType();
            const bool view = t->isReferenceType() || t->isPointerType() || file::iterator_like(record(t)) || isa<DecompositionDecl>(v);
            if (view && !isa<ParmVarDecl>(v)) {
                if (!v->getInit() || (!t->isReferenceType() && (seen_.changed.count(v) || !mine(v)) && !t.isConstQualified())) return {};
                return root(v->getInit(), depth + 1);
            }
            if (view && !t->isReferenceType() && seen_.changed.count(v)) return {};
            return {{make(f_.key(v), "L" + f_.key(v)), t->isPointerType() ? t->getPointeeType() : t}};
        }
        if (const auto* m = dyn_cast<MemberExpr>(e)) {
            const auto* f = dyn_cast<FieldDecl>(m->getMemberDecl());
            if (!f) return {};
            if (f_.foreign(f)) return root(m->getBase(), depth + 1);
            if (f->getType()->isPointerType() || f->getType()->isReferenceType() || file::iterator_like(record(f->getType()))) return {};
            return {{make("f:" + f_.id(f), object(m->getBase())), f->getType()}};
        }
        if (const auto* u = dyn_cast<UnaryOperator>(e)) return root(u->getSubExpr(), depth + 1);
        if (const auto* a = dyn_cast<ArraySubscriptExpr>(e)) return root(a->getBase(), depth + 1);
        if (const auto* c = dyn_cast<CallExpr>(e)) {
            const auto* d = c->getDirectCallee();
            if (!d) return {};
            if (!f_.foreign(d)) return {{make("r:" + f_.id(d)), d->getReturnType()}};
            if (const auto* o = self(c)) return root(o, depth + 1);
            return c->getNumArgs() && leads_to_first(d) ? root(c->getArg(0), depth + 1) : std::vector<named_place>{};
        }
        return {};
    }
    // The containers that an expression of container (or pointer to container) type may be.
    places which(const Expr* e, int depth = 0) {
        const QualType t = e->getType();
        if (depth > 12 || turned(e)) return {some(t)};
        e = e->IgnoreParenCasts();
        if (const auto* c = dyn_cast<FullExpr>(e)) return which(c->getSubExpr(), depth + 1);
        if (const auto* c = dyn_cast<CXXBindTemporaryExpr>(e)) return which(c->getSubExpr(), depth + 1);
        if (const auto* c = dyn_cast<CXXDefaultInitExpr>(e)) return which(c->getExpr(), depth + 1);
        if (const auto* n = dyn_cast<CXXNewExpr>(e)) return n->getNumPlacementArgs() ? places{some(t)} : places{describe_new(n)};
        if (isa<MaterializeTemporaryExpr, CXXConstructExpr, InitListExpr, CXXNullPtrLiteralExpr, ImplicitValueInitExpr, IntegerLiteral, GNUNullExpr, CXXScalarValueInitExpr>(e)) return {}; // A new one, or none.
        if (isa<CXXThisExpr>(e)) return method() ? used({make("p:0:" + id_, "P0")}) : places{some(t)};
        if (e->getType()->isArrayType()) return used(inside(e, QualType(e->getType()->getArrayElementTypeNoTypeQual(), 0), e->getExprLoc()));
        if (const auto* d = dyn_cast<DeclRefExpr>(e)) {
            const auto* v = dyn_cast<VarDecl>(d->getDecl());
            if (const auto* b = dyn_cast<BindingDecl>(d->getDecl())) return used(inside(d, t, b->getLocation()));
            if (!v) return {some(t)};
            if (v->getType()->isReferenceType() && v->getInit() && !isa<ParmVarDecl>(v) && !temporary(v)) return which(v->getInit(), depth + 1);
            const auto k = f_.key(v);
            const place p = make(k, k.starts_with("p:") ? object(d) : "L" + k);
            f_.describe(p, v->getNameAsString(), v->getType(), v->getLocation(), false);
            return used({p});
        }
        if (const auto* m = dyn_cast<MemberExpr>(e)) {
            if (const auto* v = dyn_cast<VarDecl>(m->getMemberDecl())) {
                const place p = make(f_.key(v));
                f_.describe(p, v->getQualifiedNameAsString(), v->getType(), v->getLocation(), false);
                return used({p});
            }
            const auto* f = dyn_cast<FieldDecl>(m->getMemberDecl());
            if (!f) return {some(t)};
            if (f_.foreign(f)) return used(inside(m->getBase(), t, m->getExprLoc()));
            const place p = make("f:" + f_.id(f), object(m->getBase()));
            f_.describe(p, f->getQualifiedNameAsString(), f->getType(), f->getLocation(), false);
            return used({p});
        }
        if (const auto* u = dyn_cast<UnaryOperator>(e)) if (u->getOpcode() == UO_AddrOf || (u->getOpcode() == UO_Deref && u->getSubExpr()->getType()->isPointerType() && !t->isPointerType())) return which(u->getSubExpr(), depth + 1);
        if (const auto* c = dyn_cast<ConditionalOperator>(e)) {
            auto r = which(c->getTrueExpr(), depth + 1);
            const auto s = which(c->getFalseExpr(), depth + 1);
            r.insert(r.end(), s.begin(), s.end());
            return r;
        }
        if (const auto* b = dyn_cast<BinaryOperator>(e)) return b->getOpcode() == BO_Comma ? which(b->getRHS(), depth + 1) : b->isAssignmentOp() ? which(b->getLHS(), depth + 1) : places{some(t)};
        if (const auto* c = dyn_cast<CallExpr>(e)) {
            const auto* d = c->getDirectCallee();
            if (!d) return {some(t)};
            const QualType result = d->getReturnType();
            if (!result->isReferenceType() && !result->isPointerType()) return {}; // Returned by value: a new one.
            if (!f_.foreign(d)) {
                const place p = make("r:" + f_.id(d));
                f_.describe(p, d->getNameAsString(), result, d->getLocation(), false);
                return used({p});
            }
            if (d->getIdentifier() && in(d->getName(), {"move", "forward", "as_const", "addressof", "move_if_noexcept"}) && c->getNumArgs() == 1) return which(c->getArg(0), depth + 1);
            if (const auto* o = dyn_cast<CXXOperatorCallExpr>(c); o && o->getOperator() == OO_Equal) return which(o->getArg(0), depth + 1);
            return used(inside(e, t, e->getExprLoc()));
        }
        if (isa<ArraySubscriptExpr, UnaryOperator>(e)) return used(inside(e, t, e->getExprLoc()));
        return used({some(t)});
    }
    places used(places r) {
        if (writing_) for (const auto& p : r) to_.touches.insert(p.key);
        return r;
    }
    place describe_new(const CXXNewExpr* n) {
        const place p = make("n:" + f_.text_of(n->getBeginLoc()));
        f_.describe(p, "a new container", n->getAllocatedType(), n->getBeginLoc(), false);
        return p;
    }
    // x now refers to what e does.
    void name_for(const std::string& key, const Expr* e) {
        if (!writing_) return;
        for (const auto& p : which(e)) if (p.key) f_.out.names.emplace_back(f_.text(key), p);
    }
    // A pointer or reference to a container: its key, if it has one.
    std::string alias(const Expr* e) {
        e = bare(e);
        if (const auto* d = dyn_cast<DeclRefExpr>(e)) if (const auto* v = dyn_cast<VarDecl>(d->getDecl())) {
            // A reference to a pointer.
            if (v->getType()->isReferenceType() && v->getType()->getPointeeType()->isPointerType()) return v->getInit() && !isa<ParmVarDecl>(v) ? alias(v->getInit()) : "";
            return f_.key(v);
        }
        if (const auto* m = dyn_cast<MemberExpr>(e)) {
            if (const auto* v = dyn_cast<VarDecl>(m->getMemberDecl())) return f_.key(v);
            if (isa<FieldDecl>(m->getMemberDecl()) && !f_.foreign(m->getMemberDecl())) return "f:" + f_.id(m->getMemberDecl());
        }
        return "";
    }

    // --------------------------------------------------------------- loans

    // Whether v names a temporary object that lives as long as v.
    static bool temporary(const VarDecl* v) { return !isa<ParmVarDecl>(v) && v->getInit() && v->getType()->isReferenceType() && isa<MaterializeTemporaryExpr>(v->getInit()->IgnoreParenImpCasts()->IgnoreImplicit()); }

    // The local variable that holds what e names. Null if there may be another one.
    const VarDecl* owner(const Expr* e, int depth = 0) {
        if (depth > 12) return nullptr;
        e = e->IgnoreParenCasts();
        if (const auto* c = dyn_cast<FullExpr>(e)) return owner(c->getSubExpr(), depth + 1);
        if (const auto* d = dyn_cast<DeclRefExpr>(e)) {
            const auto* v = variable(d->getDecl());
            if (!v || !v->hasLocalStorage()) return nullptr;
            if (!v->getType()->isReferenceType() || temporary(v)) return v;
            return v->getInit() && !isa<ParmVarDecl>(v) ? owner(v->getInit(), depth + 1) : nullptr;
        }
        if (const auto* m = dyn_cast<MemberExpr>(e)) return m->isArrow() ? target(m->getBase(), depth + 1) : m->getMemberDecl()->getType()->isReferenceType() ? nullptr : owner(m->getBase(), depth + 1);
        if (const auto* a = dyn_cast<ArraySubscriptExpr>(e)) return target(a->getBase(), depth + 1);
        if (const auto* u = dyn_cast<UnaryOperator>(e)) return u->getOpcode() == UO_Deref ? target(u->getSubExpr(), depth + 1) : u->isIncrementDecrementOp() ? owner(u->getSubExpr(), depth + 1) : nullptr;
        if (const auto* c = dyn_cast<CallExpr>(e)) {
            const auto* d = c->getDirectCallee();
            if (!d || !f_.foreign(d) || !c->isGLValue()) return nullptr;
            if (const auto* o = self(c)) {
                const auto t = o->getType();
                if (t->isPointerType()) return target(o, depth + 1);
                const auto* r = record(t);
                if (file::iterator_like(r) && in_list(d->getOverloadedOperator(), {OO_Star, OO_Arrow, OO_Subscript})) return target(o, depth + 1);
                if (!r || !r->getIdentifier() || in(r->getName(), {"shared_ptr", "weak_ptr", "reference_wrapper", "span"})) return nullptr;
                return owner(o, depth + 1);
            }
            return c->getNumArgs() && leads_to_first(d) ? owner(c->getArg(0), depth + 1) : nullptr;
        }
        return nullptr;
    }
    // The same for what the pointer or iterator e points to.
    const VarDecl* target(const Expr* e, int depth = 0) {
        if (depth > 12) return nullptr;
        e = e->IgnoreParens();
        while (const auto* c = dyn_cast<CastExpr>(e)) {
            if (c->getCastKind() == CK_ArrayToPointerDecay) return owner(c->getSubExpr(), depth + 1);
            e = c->getSubExpr()->IgnoreParens();
        }
        if (const auto* c = dyn_cast<FullExpr>(e)) return target(c->getSubExpr(), depth + 1);
        if (const auto* c = dyn_cast<CXXBindTemporaryExpr>(e)) return target(c->getSubExpr(), depth + 1);
        if (const auto* m = dyn_cast<MaterializeTemporaryExpr>(e)) return target(m->getSubExpr(), depth + 1);
        if (const auto* c = dyn_cast<CXXConstructExpr>(e)) return c->getNumArgs() == 1 ? target(c->getArg(0), depth + 1) : nullptr;
        if (const auto* u = dyn_cast<UnaryOperator>(e)) return u->getOpcode() == UO_AddrOf ? owner(u->getSubExpr(), depth + 1) : u->isIncrementDecrementOp() ? target(u->getSubExpr(), depth + 1) : nullptr;
        if (const auto* b = dyn_cast<BinaryOperator>(e)) return b->isAdditiveOp() ? target(b->getLHS()->getType()->isPointerType() ? b->getLHS() : b->getRHS(), depth + 1) : nullptr;
        if (const auto* d = dyn_cast<DeclRefExpr>(e)) {
            const auto* v = dyn_cast<VarDecl>(d->getDecl());
            if (!v || isa<ParmVarDecl>(v) || !v->getInit() || !mine(v) || (seen_.changed.count(v) && !v->getType().isConstQualified())) return nullptr;
            return target(v->getInit(), depth + 1);
        }
        if (const auto* c = dyn_cast<CallExpr>(e)) {
            const auto* d = c->getDirectCallee();
            if (!d || !f_.foreign(d)) return nullptr;
            if (const auto* o = self(c)) {
                if (o->getType()->isPointerType()) return nullptr;
                return file::iterator_like(record(o->getType())) ? target(o, depth + 1) : owner(o, depth + 1);
            }
            if (!c->getNumArgs() || !leads_to_first(d)) return nullptr;
            return file::iterator_like(record(c->getArg(0)->getType())) || c->getArg(0)->getType()->isPointerType() ? target(c->getArg(0), depth + 1) : owner(c->getArg(0), depth + 1);
        }
        return nullptr;
    }
    const VarDecl* holder_of(const VarDecl* v, int depth) {
        if (v && v->getType()->isReferenceType() && v->getInit() && !isa<ParmVarDecl>(v)) if (const auto* w = holder(v->getInit(), depth + 1)) return w;
        return v;
    }
    // The local variable that an expression is, or is a part of.
    const VarDecl* holder(const Expr* e, int depth = 0) {
        if (depth > 8) return nullptr;
        e = e->IgnoreParenCasts();
        if (const auto* d = dyn_cast<DeclRefExpr>(e)) {
            if (const auto* b = dyn_cast<BindingDecl>(d->getDecl())) return holder_of(dyn_cast<VarDecl>(b->getDecomposedDecl()), depth);
            const auto* v = dyn_cast<VarDecl>(d->getDecl());
            if (!v || !v->hasLocalStorage()) return nullptr;
            return holder_of(v, depth);
        }
        if (const auto* m = dyn_cast<MemberExpr>(e)) return m->isArrow() && !isa<CXXOperatorCallExpr>(bare(m->getBase())) ? nullptr : holder(m->getBase(), depth + 1);
        if (const auto* a = dyn_cast<ArraySubscriptExpr>(e)) return holder(a->getBase(), depth + 1);
        if (const auto* m = dyn_cast<MaterializeTemporaryExpr>(e)) return holder(m->getSubExpr(), depth + 1);
        if (const auto* c = dyn_cast<CXXOperatorCallExpr>(e)) {
            const auto* d = c->getDirectCallee();
            if (d && f_.foreign(d) && in_list(c->getOperator(), {OO_Subscript, OO_Star, OO_Arrow, OO_Equal})) return holder(c->getArg(0), depth + 1);
        }
        if (const auto* c = dyn_cast<CXXMemberCallExpr>(e)) if (const auto* d = c->getMethodDecl(); d && f_.foreign(d) && d->getReturnType()->isReferenceType()) return holder(c->getImplicitObjectArgument(), depth + 1);
        return nullptr;
    }
    // Whether e gets to an object through an iterator of a set or map. Then what the
    // iterator points to is not what the object points to.
    bool in_element(const Expr* e, int depth = 0) {
        if (depth > 8) return false;
        e = e->IgnoreParenCasts();
        if (const auto* m = dyn_cast<MemberExpr>(e)) return in_element(m->getBase(), depth + 1);
        if (const auto* a = dyn_cast<ArraySubscriptExpr>(e)) return in_element(a->getBase(), depth + 1);
        if (const auto* c = dyn_cast<CXXOperatorCallExpr>(e)) return (in_list(c->getOperator(), {OO_Star, OO_Arrow}) && f_.following(c->getArg(0)->getType()) != file::followed::other) || in_element(c->getArg(0), depth + 1);
        if (const auto* c = dyn_cast<CXXMemberCallExpr>(e)) return in_element(c->getImplicitObjectArgument(), depth + 1);
        if (const auto* d = dyn_cast<DeclRefExpr>(e)) if (const auto* v = dyn_cast<VarDecl>(d->getDecl()); v && v->getType()->isReferenceType() && v->getInit() && !isa<ParmVarDecl>(v)) return in_element(v->getInit(), depth + 1);
        if (const auto* d = dyn_cast<DeclRefExpr>(e)) if (const auto* b = dyn_cast<BindingDecl>(d->getDecl())) if (const auto* v = dyn_cast<VarDecl>(b->getDecomposedDecl()); v && v->getInit() && v->getType()->isReferenceType()) return in_element(v->getInit(), depth + 1);
        return false;
    }
    static bool in_list(OverloadedOperatorKind k, std::initializer_list<OverloadedOperatorKind> l) { return llvm::is_contained(l, k); }

    loans of_variable(const VarDecl* v, const state& s) {
        loans r;
        if (const auto it = s.find(v); it != s.end()) r = it->second;
        // A lambda's own body sees what the outer function put in, and the outer
        // function sees what lambdas put in.
        if (!mine(v) || captured_.count(v)) if (v->hasLocalStorage() && (f_.carries(v->getType()) || halves(v)))
            add(r, {number({.from = loan::captured, .variable = f_.text((mine(v) ? "in " : "out ") + f_.key(v))})});
        if (v->isInitCapture() && f_.carries(v->getType())) add(r, {number({.from = loan::captured, .variable = f_.text("in " + f_.key(v))})});
        return r;
    }
    // The questions below ask each other about the parts of an expression, often more
    // than once. So answers are kept until the first question has its answer. Without
    // that, the time doubles with each call in a.add(1).add(2).add(3).
    enum class question { content, location, value, result };
    template<class F>
    loans answer(question q, const Expr* e, const state& s, F find) {
        if (!asking_) asking_ = &s;
        else if (asking_ != &s) return find();
        else if (const auto it = answers_.find({e, static_cast<unsigned>(q)}); it != answers_.end()) return it->second;
        const bool first = asked_++ == 0;
        auto r = find();
        --asked_;
        if (first) answers_.clear(), asking_ = nullptr;
        else answers_.try_emplace({e, static_cast<unsigned>(q)}, r);
        return r;
    }
    loans content(const Expr* e, const state& s) { return answer(question::content, e, s, [&] { return find_content(e, s); }); }
    loans location(const Expr* e, const state& s) { return answer(question::location, e, s, [&] { return find_location(e, s); }); }
    loans value(const Expr* e, const state& s) { return answer(question::value, e, s, [&] { return find_value(e, s); }); }
    loans result(const CallExpr* c, const state& s) { return answer(question::result, c, s, [&] { return find_result(c, s); }); }

    // What the object that e names points to, if it is a pointer, an iterator or holds some.
    // Objects that no variable here holds need no answer: whatever was put there was
    // written down as an escape.
    loans find_content(const Expr* e, const state& s) {
        e = e->IgnoreParens();
        if (e->isPRValue()) return value(e, s);
        if (const auto* c = dyn_cast<FullExpr>(e)) return content(c->getSubExpr(), s);
        if (const auto* m = dyn_cast<MaterializeTemporaryExpr>(e->IgnoreImpCasts())) return value(m->getSubExpr(), s);
        const auto* x = bare(e);
        if (const auto* c = dyn_cast<ConditionalOperator>(x)) {
            auto r = content(c->getTrueExpr(), s);
            add(r, content(c->getFalseExpr(), s));
            return r;
        }
        if (const auto* b = dyn_cast<BinaryOperator>(x)) return content(b->getOpcode() == BO_Comma ? b->getRHS() : b->getLHS(), s);
        if (const auto* i = dyn_cast<CXXDefaultInitExpr>(x)) return i->isGLValue() ? starts(i, i->getField()) : loans{};
        if (const auto* i = dyn_cast<CXXDefaultArgExpr>(x)) return starts(i, i->getParam());
        loans r;
        const auto* v = holder(e);
        if (v) {
            const auto l = of_variable(v, s);
            const bool other = v->getType()->isReferenceType() && !temporary(v);
            r = other || in_element(e) ? stored(l) : l;
        }
        if (const auto* w = owner(e); w && w != v) add(r, of_variable(w, s));
        if (const auto* c = dyn_cast<CallExpr>(x)) {
            const auto* d = c->getDirectCallee();
            if (d && f_.foreign(d)) {
                if (const auto* o = dyn_cast<CXXOperatorCallExpr>(c); o && in_list(o->getOperator(), {OO_PlusPlus, OO_MinusMinus, OO_PlusEqual, OO_MinusEqual, OO_Equal})) add(r, moved(content(c->getArg(0), s)));
                else if (!v) for (const auto* a : c->arguments()) if (f_.carries(a->getType().getNonReferenceType())) add(r, value_or_content(a, s));
            } else add(r, result(c, s));
            if (d && f_.foreign(d) && !v) add(r, stored(result(c, s)));
        } else if (const auto* m = dyn_cast<MemberExpr>(x)) {
            if (!v) add(r, m->isArrow() ? stored(value(m->getBase(), s)) : content(m->getBase(), s)); // s.insert(k).first
        } else if (const auto* u = dyn_cast<UnaryOperator>(x)) {
            if (u->getOpcode() == UO_Deref) add(r, stored(value(u->getSubExpr(), s)));
            else add(r, content(u->getSubExpr(), s));
        } else if (const auto* a = dyn_cast<ArraySubscriptExpr>(x)) add(r, stored(value(a->getBase(), s)));
        return r;
    }
    static bool same(QualType a, QualType b) { return a.getNonReferenceType().getCanonicalType().getUnqualifiedType() == b.getNonReferenceType().getCanonicalType().getUnqualifiedType(); }
    // The initialiser of a member or parameter, which is read as a function of its own.
    loans starts(const Expr* e, const Decl* of) { return call_result(e, of); }

    // The elements that a name for an object may refer to, or lie in.
    loans find_location(const Expr* e, const state& s) {
        e = e->IgnoreParens();
        if (e->isPRValue()) return value(e, s);
        if (const auto* c = dyn_cast<CastExpr>(e)) return location(c->getSubExpr(), s);
        if (const auto* c = dyn_cast<FullExpr>(e)) return location(c->getSubExpr(), s);
        if (const auto* m = dyn_cast<MaterializeTemporaryExpr>(e)) return value(m->getSubExpr(), s);
        if (const auto* i = dyn_cast<CXXDefaultInitExpr>(e)) return starts(i, i->getField());
        if (const auto* i = dyn_cast<CXXDefaultArgExpr>(e)) return starts(i, i->getParam());
        if (const auto* d = dyn_cast<DeclRefExpr>(e)) {
            const auto* v = variable(d->getDecl());
            if (!v) return {};
            return v->getType()->isReferenceType() || halves(v) ? itself(of_variable(v, s)) : loans{};
        }
        if (const auto* m = dyn_cast<MemberExpr>(e)) {
            const auto* f = dyn_cast<FieldDecl>(m->getMemberDecl());
            if (!f) return {};
            if (f->getType()->isReferenceType()) {
                auto r = content(m->getBase(), s);
                if (m->isArrow()) r = stored(value(m->getBase(), s));
                return r;
            }
            return m->isArrow() ? follow(itself(value(m->getBase(), s))) : location(m->getBase(), s);
        }
        if (const auto* u = dyn_cast<UnaryOperator>(e)) return u->getOpcode() == UO_Deref ? follow(itself(value(u->getSubExpr(), s))) : location(u->getSubExpr(), s);
        if (const auto* a = dyn_cast<ArraySubscriptExpr>(e)) return follow(itself(value(a->getBase(), s)));
        if (const auto* c = dyn_cast<ConditionalOperator>(e)) {
            auto r = location(c->getTrueExpr(), s);
            add(r, location(c->getFalseExpr(), s));
            return r;
        }
        if (const auto* b = dyn_cast<BinaryOperator>(e); b && (b->getOpcode() == BO_PtrMemD || b->getOpcode() == BO_PtrMemI)) return b->getOpcode() == BO_PtrMemD ? location(b->getLHS(), s) : follow(itself(value(b->getLHS(), s)));
        if (const auto* b = dyn_cast<BinaryOperator>(e)) return location(b->getOpcode() == BO_Comma ? b->getRHS() : b->getLHS(), s);
        if (const auto* c = dyn_cast<CallExpr>(e)) return result(c, s);
        if (isa<StringLiteral, PredefinedExpr>(e)) return {};
        return anything_in(e, s);
    }
    // For expressions that this file does not know: all that goes in may come out.
    loans anything_in(const Expr* e, const state& s) {
        loans r;
        for (const auto* c : e->children()) if (const auto* x = dyn_cast_or_null<Expr>(c)) add(r, both(passed(x, s)));
        return r;
    }
    // What a value (not a name) points to.
    loans find_value(const Expr* e, const state& s) {
        e = e->IgnoreParens();
        if (!e->isPRValue()) return location(e, s);
        if (isa<CXXThisExpr>(e)) {
            const auto it = s.find(&this_);
            return it == s.end() ? loans{} : it->second;
        }
        if (const auto* c = dyn_cast<CastExpr>(e)) {
            const auto* x = c->getSubExpr();
            if (c->getCastKind() == CK_LValueToRValue) return f_.carries(e->getType()) ? content(x, s) : loans{};
            if (c->getCastKind() == CK_ArrayToPointerDecay) {
                auto r = itself(location(x, s));
                if (f_.carries(x->getType())) add(r, both(content(x, s)));
                return r;
            }
            return value(x, s);
        }
        if (const auto* c = dyn_cast<FullExpr>(e)) return value(c->getSubExpr(), s);
        if (const auto* c = dyn_cast<CXXBindTemporaryExpr>(e)) return value(c->getSubExpr(), s);
        if (const auto* i = dyn_cast<CXXDefaultInitExpr>(e)) return f_.carries(e->getType()) ? starts(i, i->getField()) : loans{};
        if (const auto* i = dyn_cast<CXXDefaultArgExpr>(e)) return f_.carries(e->getType()) ? starts(i, i->getParam()) : loans{};
        if (const auto* u = dyn_cast<UnaryOperator>(e)) {
            if (u->getOpcode() == UO_AddrOf) return u->getType()->isMemberPointerType() ? loans{} : passed(u->getSubExpr(), s);
            return f_.carries(e->getType()) ? value_or_content(u->getSubExpr(), s) : loans{};
        }
        if (const auto* b = dyn_cast<BinaryOperator>(e)) {
            if (!f_.carries(e->getType())) return {};
            if (b->getOpcode() == BO_Comma) return value(b->getRHS(), s);
            auto r = value_or_content(b->getLHS(), s);
            if (b->getOpcode() != BO_Assign) add(r, value_or_content(b->getRHS(), s));
            return r;
        }
        if (const auto* c = dyn_cast<ConditionalOperator>(e)) {
            auto r = value(c->getTrueExpr(), s);
            add(r, value(c->getFalseExpr(), s));
            return r;
        }
        if (const auto* l = dyn_cast<LambdaExpr>(e)) {
            loans r;
            for (const auto& c : l->captures()) {
                if (c.capturesThis()) if (const auto it = s.find(&this_); it != s.end()) add(r, it->second);
                if (!c.capturesVariable()) continue;
                const auto* v = variable(c.getCapturedVar());
                if (!v) continue;
                if (const auto it = s.find(v); it != s.end()) add(r, it->second);
                if (v->isInitCapture() && v->getInit()) add(r, v->getType()->isReferenceType() ? passed(v->getInit(), s) : value_or_content(v->getInit(), s));
            }
            return r;
        }
        if (const auto* n = dyn_cast<CXXNewExpr>(e)) {
            loans r = n->getInitializer() ? value_or_content(n->getInitializer(), s) : loans{};
            for (const auto* a : n->placement_arguments()) add(r, value_or_content(a, s));
            return r;
        }
        if (const auto* i = dyn_cast<InitListExpr>(e)) {
            loans r;
            if (f_.carries(e->getType())) for (const auto* x : i->inits()) add(r, passed(x, s));
            return r;
        }
        if (const auto* i = dyn_cast<CXXStdInitializerListExpr>(e)) {
            const auto* x = i->getSubExpr()->IgnoreParenImpCasts();
            if (const auto* m = dyn_cast<MaterializeTemporaryExpr>(x)) x = m->getSubExpr();
            return value(x, s);
        }
        if (const auto* c = dyn_cast<CXXConstructExpr>(e)) {
            const auto* d = c->getConstructor();
            if (!f_.carries(e->getType())) return {};
            if (d->isCopyOrMoveConstructor() && c->getNumArgs() && (d->isImplicit() || d->isDefaulted() || f_.foreign(d))) return content(c->getArg(0), s);
            if (!f_.foreign(d)) return call_result(c);
            loans r;
            for (const auto* a : c->arguments()) {
                add(r, value_or_content(a, s));
                add(r, made_from(a, e->getType(), s));
                if (views(e->getType())) add(r, itself(location(a, s)));
            }
            add(r, from_constructors(c, d, {c->arg_begin(), c->arg_end()}, nullptr, e->getType(), s));
            return r;
        }
        if (const auto* c = dyn_cast<CallExpr>(e)) return f_.carries(e->getType()) ? result(c, s) : loans{};
        if (!f_.carries(e->getType()) || isa<CXXNullPtrLiteralExpr, ImplicitValueInitExpr, CXXScalarValueInitExpr, GNUNullExpr, IntegerLiteral, SourceLocExpr>(e)) return {};
        return anything_in(e, s);
    }
    // What an iterator points to. That of a std::set<int*> is an int*.
    QualType element(QualType iterator) { return f_.following(iterator) == file::followed::other ? file::pointee(iterator) : type_arg(record(iterator), 0); }
    // Pointers to the elements of the range e, or from the iterator e on, in an object of the
    // library that is made from them: std::vector<std::string_view>(s.begin(), s.end()).
    // Or to e itself, if it is a string and the object a std::optional<std::string_view>.
    loans made_from(const Expr* e, QualType to, const state& s) {
        const auto at = e->getType().getNonReferenceType();
        const auto* r = record(at);
        if (to.isNull() || !r || file::iterator_like(record(to)) || f_.contains(to, at)) return {};
        if (file::in_ranges(r) && !file::iterator_like(r)) return record(to) && file::in_ranges(record(to)) ? loans{} : follow(value_or_content(e, s));
        if (!e->isPRValue() && f_.carries(to) && !f_.carries(at) && !f_.container(r) && !file::iterator_like(r)) return itself(location(e, s));
        if (f_.container(r)) return f_.carries(at) && !views(to) ? loans{} : elements(which(e), false, false, name(e), e->getExprLoc());
        if (!file::iterator_like(r)) return {};
        const auto p = element(at);
        return !p.isNull() && f_.carries(p) && !views(to) ? loans{} : follow(value_or_content(e, s));
    }
    loans value_or_content(const Expr* e, const state& s) { return e->isPRValue() ? value(e, s) : content(e, s); }
    // Library types that keep a reference to what they are made from.
    static bool views(QualType t, int depth = 0) {
        const auto* r = record(t);
        if (!r || depth > 5) return false;
        if (file::in_ranges(r) || (r->getIdentifier() && in(r->getName(), {"reference_wrapper", "span", "basic_string_view", "_Bind", "function", "any", "shared_ptr", "thread", "jthread", "insert_iterator", "back_insert_iterator", "front_insert_iterator"}))) return true;
        if (r->isInStdNamespace() && !file::iterator_like(r) && !file::owner(r) && has_pointer(r)) return true; // atomic_ref, lock_guard.
        return file::any_type_arg(r, [&](QualType a) { return a->isReferenceType() || views(a, depth + 1); });
    }
    static bool has_pointer(const CXXRecordDecl* r, int depth = 0) {
        return depth < 6 && r->hasDefinition() && !(r->getIdentifier() && r->getName() == "initializer_list") && file::parts(r, [&](QualType t) {
            const auto* x = record(t);
            return t->isPointerType() || t->isReferenceType() || (x && !file::owner(x) && has_pointer(x, depth + 1));
        });
    }
    // What an argument can hand over, by pointing or by being pointed to.
    loans passed(const Expr* e, const state& s) {
        if (e->isPRValue()) return value(e, s);
        auto r = itself(location(e, s));
        if (f_.carries(e->getType().getNonReferenceType())) add(r, within(content(e, s)));
        return r;
    }

    // `auto [k, v] = *it` copies the element of a std::map. fastmap's iterators
    // return a pair of references, so there k and v point into the map.
    bool halves(const VarDecl* v) {
        const QualType t = v->getType();
        if (t->isReferenceType() || !v->getInit()) return false;
        const auto* a = v->getTypeSourceInfo() ? v->getTypeSourceInfo()->getType()->getContainedDeducedType() : nullptr;
        const auto* from = a ? copied(v->getInit()) : nullptr;
        return from && f_.following(from->getType()) == file::followed::references_to_parts;
    }
    // it, if e is a copy of *it.
    static const Expr* copied(const Expr* e) {
        e = e->IgnoreParenImpCasts();
        if (const auto* w = dyn_cast<FullExpr>(e)) e = w->getSubExpr()->IgnoreParenImpCasts();
        const auto* c = dyn_cast<CXXConstructExpr>(e);
        if (c && c->getNumArgs() == 1) e = c->getArg(0)->IgnoreParenImpCasts();
        return dereferenced(e);
    }
    static const Expr* dereferenced(const Expr* e) {
        const auto* o = dyn_cast<CXXOperatorCallExpr>(e->IgnoreParenImpCasts());
        return o && o->getOperator() == OO_Star && o->getNumArgs() == 1 ? o->getArg(0) : nullptr;
    }

    // ---------------------------------------------------------------- calls

    static const Expr* self(const CallExpr* c) {
        if (const auto* m = dyn_cast<CXXMemberCallExpr>(c)) return m->getImplicitObjectArgument();
        if (const auto* o = dyn_cast<CXXOperatorCallExpr>(c)) if (isa_and_nonnull<CXXMethodDecl>(o->getDirectCallee())) return o->getArg(0);
        return nullptr;
    }
    loans of_self(const Expr* o, const state& s) { return o->getType()->isPointerType() ? value(o, s) : location(o, s); }
    const CXXMethodDecl* container_method(const CallExpr* c) {
        const auto* m = dyn_cast_or_null<CXXMethodDecl>(c->getDirectCallee());
        return m && m->isInstance() && f_.container(record(f_.ast.getTypeDeclType(m->getParent()))) ? m : nullptr;
    }
    QualType record_type(const CXXMethodDecl* m) { return f_.ast.getTypeDeclType(m->getParent()); }
    static std::string spelled(const FunctionDecl* d) { return d->getNameAsString(); }

    loans elements(const places& of, bool iterator, bool end, const std::string& how, SourceLocation l) {
        loans r;
        for (const auto& p : of) r.push_back(number({.of = p, .iterator = iterator, .end = end, .how = f_.text(how), .loc = f_.where(l)}));
        std::sort(r.begin(), r.end());
        r.erase(std::unique(r.begin(), r.end()), r.end());
        return r;
    }

    // Whether a class keeps its elements on the heap, so that they stay when it moves.
    static bool heap(const CXXRecordDecl* r) {
        return r && r->getIdentifier() && in(r->getName(), {"vector", "deque", "list", "forward_list", "set", "map", "multiset", "multimap", "unordered_set", "unordered_map",
                                                             "unordered_multiset", "unordered_multimap", "unique_ptr", "shared_ptr", "weak_ptr", "queue", "stack", "priority_queue"});
    }
    // The end() of these is inside the object itself, and any iterator may be the end.
    // Those of the hash tables are not in std, but iterators of the fast types point to the object.
    static bool end_inside(const CXXRecordDecl* r) {
        return r && r->getIdentifier() && in(r->getName(), {"list", "forward_list", "set", "map", "multiset", "multimap", "unordered_set", "unordered_map", "unordered_multiset", "unordered_multimap"});
    }

    // What functions of the program, called by the library in c, may return.
    loans from_callbacks(const Expr* x, const FunctionDecl* d, const std::vector<const Expr*>& args, const Expr* me) {
        loans r;
        const auto& e = effect_of(x, d, args, me);
        for (const auto* g : e.calls) if (f_.carries(g->getReturnType())) add(r, call_result(x, g));
        if (e.indirect) add(r, call_result(x, any_function));
        if (e.overridden) add(r, call_result(x, any_override));
        return r;
    }
    // What the objects of the program keep that the library makes from its arguments, for
    // something of type `to`: v.emplace_back(name, 1), std::make_unique<token>(name, 1).
    loans from_constructors(const Expr* x, const FunctionDecl* d, const std::vector<const Expr*>& args, const Expr* me, QualType to, const state& s) {
        loans r;
        const bool own = isa<CallExpr>(x) && container_method(cast<CallExpr>(x)); // A set moves its own elements too.
        for (const auto* g : effect_of(x, d, args, me).calls) {
            const auto* c = dyn_cast<CXXConstructorDecl>(g);
            if (c && c->getNumParams() && !(own && c->isCopyOrMoveConstructor()) && f_.carries(f_.ast.getTypeDeclType(c->getParent()))) add(r, call_result(x, g));
        }
        // Without a constructor, the arguments go into the members.
        for (const auto* a : args) if (!a->isPRValue() && keeps(to, a->getType())) add(r, itself(location(a, s)));
        return r;
    }
    bool refers_to(const CXXRecordDecl* r, QualType of) {
        return r->getIdentifier() && in(r->getName(), {"reference_wrapper", "atomic_ref"}) && file::any_type_arg(r, [&](QualType a) { return f_.contains(of, a); });
    }
    // Whether t has an object without constructors in it that a reference or a view to an `of` can go into.
    bool keeps(QualType t, QualType of, int depth = 0) {
        const auto* r = record(t);
        if (!r || !r->hasDefinition() || depth > 5) return false;
        if (f_.foreign(r)) return file::any_type_arg(r, [&](QualType a) { return keeps(a, of, depth + 1); });
        if (!r->isAggregate()) return false;
        return file::parts(r, [&](QualType p) {
            if (p->isReferenceType()) return f_.contains(of, p->getPointeeType());
            const auto* m = record(p);
            return m && !same(p, of) && ((record(of) && f_.carries(p) && !f_.carries(of)) || refers_to(m, of) || keeps(p, of, depth + 1));
        });
    }

    loans find_result(const CallExpr* c, const state& s) {
        const auto* d = c->getDirectCallee();
        const QualType t = c->getType();
        const bool names = !c->isPRValue(); // Returns a reference.
        if (!names && !f_.carries(t)) return {};
        if (!d) return call_result(c);
        const Expr* me = self(c);
        if (const auto* m = container_method(c)) {
            const auto n = spelled(m);
            const auto* o = me->getType()->isPointerType() ? record(me->getType()->getPointeeType()) : record(me->getType());
            if (n == "swap" || in(n, {"key_comp", "value_comp", "hash_function", "key_eq", "get_allocator"})) return {};
            if (n == "operator=") return of_self(me, s);
            loans inside = f_.carries(record_type(m)) ? within(value_or_content(me, s)) : loans{}; // Pointers kept in the container.
            const auto with = [&](loans l) { add(l, inside); return l; };
            if (names) return with(elements(which(me), false, false, n, c->getExprLoc()));
            if (n == "extract") return with({});
            if (end_inside(o)) add(inside, itself(of_self(me, s)));
            return with(elements(which(me), true, in(n, {"end", "cend"}), n, c->getExprLoc()));
        }
        if (!f_.foreign(d)) return call_result(c);

        // The standard library, by what the types allow.
        const llvm::StringRef n = d->getIdentifier() ? d->getName() : "";
        const auto op = d->getOverloadedOperator();
        if (in(n, {"inserter", "back_inserter", "front_inserter"})) return c->getNumArgs() ? itself(location(c->getArg(0), s)) : loans{}; // They point to the container that they fill.
        if (!me && c->getNumArgs() == 1 && f_.container_in(c->getArg(0)->getType()) && in(n, {"begin", "cbegin", "rbegin", "crbegin", "end", "cend", "rend", "crend"})) {
            auto r = elements(which(c->getArg(0)), true, in(n, {"end", "cend"}), n.str(), c->getExprLoc());
            if (end_inside(record(c->getArg(0)->getType()))) add(r, itself(location(c->getArg(0), s)));
            return r;
        }
        std::vector<const Expr*> args;
        for (const auto* a : c->arguments()) if (a != me || !isa<CXXOperatorCallExpr>(c)) args.push_back(a);
        loans r = from_callbacks(c, d, args, me);
        const bool made = !r.empty(); // By a function of the program.
        if (!names) add(r, from_constructors(c, d, args, me, t, s));
        if (me) {
            const auto* o = record(me->getType()->isPointerType() ? me->getType()->getPointeeType() : me->getType());
            const bool returns_self = names && same(t, me->getType()) && op != OO_Star;
            if (f_.carries(me->getType().getNonReferenceType())) {
                const auto held = value_or_content(me, s);
                add(r, op == OO_Arrow || (names && !returns_self) ? follow(held) : op == OO_None ? held : moved(held));
            }
            const bool iterates = file::iterator_like(o);
            if (!heap(o) && !iterates) add(r, itself(of_self(me, s)));
            else if (returns_self) add(r, itself(location(me, s)));
            else if (!names && end_inside(o)) add(r, itself(of_self(me, s)));
        }
        if (me && (op == OO_LessLess || op == OO_GreaterGreater) && names) return r; // A stream.
        const bool copies = in(n, {"make_pair", "make_tuple", "make_shared", "make_unique", "make_any", "make_optional", "to_string"});
        for (const auto* a : c->arguments()) {
            if (a == me) continue;
            const auto at = a->getType().getNonReferenceType();
            if (names) {
                if (f_.contains(at, t)) add(r, itself(location(a, s)));
                if (f_.carries(at) && !in(n, {"move", "forward", "as_const", "get", "move_if_noexcept"})) {
                    const auto p = file::pointee(at);
                    if (p.isNull() || f_.contains(p, t)) add(r, follow(value_or_content(a, s)));
                } else if (f_.carries(at) && n == "get") add(r, content(a, s));
            } else {
                const bool by_reference = !a->isPRValue() && !copies && (t->isPointerType() ? f_.contains(at, t->getPointeeType()) || t->isVoidPointerType() : views(t) || file::iterator_like(record(t)));
                if (by_reference) add(r, itself(location(a, s)));
                if (!made && !copies) add(r, made_from(a, t, s));
                if (in(n, {"make_unique", "make_shared"})) if (const auto p = type_arg(record(t), 0); !p.isNull() && (!record(p) || f_.foreign(record(p)))) add(r, made_from(a, p, s));
                if (f_.carries(at)) {
                    const auto h = value_or_content(a, s);
                    add(r, in(n, {"prev", "next", "make_reverse_iterator"}) ? moved(h) : h);
                    if (!in(n, {"prev", "next", "move", "forward"}) && !copies && t->isPointerType()) add(r, follow(h));
                }
                if (f_.container_in(at) && !in(n, {"ref", "cref", "addressof", "tie", "forward_as_tuple"}) && !copies) add(r, elements(which(a), true, false, n.str(), c->getExprLoc())); // A range.
            }
        }
        return r;
    }

    // ----------------------------------------------------- state, both ways

    void step(const CFGElement& e, state& s) {
        if (const auto i = e.getAs<CFGInitializer>()) {
            const auto* c = i->getInitializer();
            if (!c->getInit()) return;
            const auto* f = c->getAnyMember();
            const Expr* x = c->getInit();
            if (const auto* d = dyn_cast<CXXDefaultInitExpr>(x)) x = d->getExpr();
            if (f && (f->getType()->isReferenceType() || f->getType()->isPointerType()) && f_.container_in(f->getType())) name_for("f:" + f_.id(f), x);
            if (!f || f_.carries(f->getType())) add(s[&this_], within(f && f->getType()->isReferenceType() ? passed(x, s) : value_or_content(x, s)));
            if (writing_ && (!f || f_.carries(f->getType()))) add(to_.returned, f && f->getType()->isReferenceType() ? passed(x, s) : value_or_content(x, s));
            return;
        }
        if (const auto d = e.getAs<CFGAutomaticObjDtor>()) {
            s.erase(d->getVarDecl());
            return;
        }
        if (const auto d = e.getAs<CFGTemporaryDtor>()) {
            s.erase(d->getBindTemporaryExpr());
            return;
        }
        const auto st = e.getAs<CFGStmt>();
        if (!st) return;
        const Stmt* x = st->getStmt();
        if (const auto* d = dyn_cast<DeclStmt>(x)) {
            for (const auto* one : d->decls()) if (const auto* v = dyn_cast<VarDecl>(one)) declare(v, s);
        } else if (const auto* r = dyn_cast<ReturnStmt>(x)) {
            if (r->getRetValue() && fn_) give_back(r->getRetValue(), fn_->getReturnType(), s);
        } else if (const auto* b = dyn_cast<BinaryOperator>(x); b && b->getOpcode() == BO_Assign) {
            assign(b->getLHS(), b->getRHS(), s);
        } else if (const auto* u = dyn_cast<UnaryOperator>(x); u && u->isIncrementDecrementOp()) {
            shift(u->getSubExpr(), s);
        } else if (const auto* t = dyn_cast<CXXBindTemporaryExpr>(x)) {
            if (pinned_.count(t)) s[t] = value(t->getSubExpr(), s);
        } else if (const auto* c = dyn_cast<CXXConstructExpr>(x)) {
            if (f_.foreign(c->getConstructor()) && !c->getConstructor()->isCopyOrMoveConstructor()) library_call(c, c->getConstructor(), nullptr, {c->getArgs(), c->getArgs() + c->getNumArgs()}, s);
        } else if (const auto* c = dyn_cast<CallExpr>(x)) {
            const auto* d = c->getDirectCallee();
            const auto* o = dyn_cast<CXXOperatorCallExpr>(c);
            if (!d) return;
            if (o && o->getOperator() == OO_Equal && o->getNumArgs() == 2 && (f_.foreign(d) || d->isImplicit() || d->isDefaulted())) assign(o->getArg(0), o->getArg(1), s);
            else if (o && in_list(o->getOperator(), {OO_PlusPlus, OO_MinusMinus, OO_PlusEqual, OO_MinusEqual})) shift(o->getArg(0), s);
            else if (f_.foreign(d)) {
                std::vector<const Expr*> args;
                const auto* me = self(c);
                for (const auto* a : c->arguments()) if (a != me) args.push_back(a);
                library_call(c, d, me, args, s);
            }
        }
    }
    // A value goes back to the caller, or into the variable or member of an initialiser.
    void give_back(const Expr* e, QualType t, state& s) {
        const auto l = t->isReferenceType() ? passed(e, s) : f_.carries(t) ? value_or_content(e, s) : loans{};
        add(s[&result_], l);
        if (!writing_) return;
        add(to_.returned, l);
        if (!l.empty()) to_.held.push_back({l, 0, f_.where(e->getExprLoc())});
        copy_taken(l, e, "returned");
        if (t->isReferenceType() || t->isPointerType()) {
            if (f_.container_in(t)) name_for(fn_ ? "r:" + id_ : id_, e);
            else if (f_.mentions_container(t)) for (const auto& [p, type] : root(e)) f_.out.names.emplace_back(f_.text("r:" + id_), p);
        }
    }
    void shift(const Expr* e, state& s) {
        const auto* d = dyn_cast<DeclRefExpr>(bare(e));
        if (d) if (const auto it = s.find(dyn_cast<VarDecl>(d->getDecl())); it != s.end()) it->second = moved(it->second);
    }
    void declare(const VarDecl* v, state& s) {
        const QualType t = v->getType();
        if (!v->getInit()) { s.erase(v); return; }
        if (f_.container_in(t) && t->isPointerType()) name_for(f_.key(v), v->getInit());
        if (!f_.carries(t) && !halves(v)) return;
        loans l;
        if (t->isReferenceType()) {
            l = temporary(v) ? value_or_content(v->getInit(), s) : passed(v->getInit(), s);
            // Where an iterator returns a copy of a key, this gives the copy a name.
            const auto* it = dereferenced(v->getInit());
            if (it && f_.following(it->getType()) == file::followed::copy && !is_map_pair(t.getNonReferenceType())) {
                s[v] = l;
                remember(v, l);
                return;
            }
            if (!v->isCXXForRangeDecl()) copy_taken(location(v->getInit(), s), v->getInit(), v->getNameAsString(), !uses_copy(v->getInit()));
        } else if (halves(v)) l = follow(value_or_content(copied(v->getInit()), s));
        else {
            l = value_or_content(v->getInit(), s);
            copy_taken(l, v->getInit(), v->getNameAsString(), !uses_copy(v->getInit()));
        }
        if (!v->hasLocalStorage()) escaped(l, "the static variable " + v->getNameAsString(), v->getLocation());
        else s[v] = l;
        if (writing_ && !l.empty()) to_.held.push_back({l, f_.text(v->getNameAsString()), f_.where(v->getLocation())});
        remember(v, l);
    }
    static bool is_map_pair(QualType t) { const auto* r = record(t); return r && r->getIdentifier() && r->getName() == "pair" && type_arg(r, 0).isConstQualified(); }
    // Whether e dereferences an iterator that may return a copy. That is gone after the statement.
    bool uses_copy(const Stmt* e) {
        if (!e || isa<LambdaExpr>(e)) return false;
        if (const auto* o = dyn_cast<CXXOperatorCallExpr>(e); o && in_list(o->getOperator(), {OO_Star, OO_Arrow, OO_Subscript}) && f_.following(o->getArg(0)->getType()) == file::followed::copy) return true;
        return llvm::any_of(e->children(), [&](const Stmt* x) { return uses_copy(x); });
    }
    // Something keeps what may be a copy. named: only names of copies, whose scope the new variable is in.
    void copy_taken(const loans& l, const Expr* e, const std::string& what, bool named = false) {
        if (!writing_ || l.empty()) return;
        to_.copies.push_back({l, f_.text(what), f_.where(e->getExprLoc()), named});
    }
    void remember(const VarDecl* v, const loans& l) {
        if (!writing_ || l.empty() || (mine(v) && !captured_.count(v))) return;
        f_.out.stored[f_.text((mine(v) ? "out " : "in ") + f_.key(v))].emplace_back(f_.text(id_), l);
        // What a lambda was given: each([&](int& x) { p = &x; }). Its caller has to know.
        if (!mine(v)) to_.escapes.push_back({l, f_.text("the variable " + v->getNameAsString()), f_.where(v->getLocation()), true});
    }
    void escaped(const loans& l, const std::string& where, SourceLocation at) {
        if (writing_ && !l.empty()) to_.escapes.push_back({l, f_.text(where), f_.where(at)});
    }
    void assign(const Expr* left, const Expr* right, state& s) {
        const QualType t = left->getType();
        if (f_.container_in(t) && t->isPointerType()) if (const auto k = alias(left); !k.empty()) name_for(k, right);
        if (!f_.carries(t)) return;
        auto l = value_or_content(right, s);
        if (const auto* r = record(t); r && f_.foreign(r) && !same(t, right->getType())) add(l, made_from(right, t, s));
        store(left, l, s, true);
    }
    // Something is put into the object that e names.
    void store(const Expr* e, const loans& l, state& s, bool replace) {
        if (l.empty() && !replace) return;
        const auto* d = dyn_cast<DeclRefExpr>(bare(e));
        const auto* v = owner(e);
        if (v) {
            const bool whole = replace && d && d->getDecl() == v && mine(v);
            if (whole) s[v] = l;
            else add(s[v], l);
            remember(v, l);
            if (writing_ && !l.empty()) to_.held.push_back({l, f_.text(v->getNameAsString()), f_.where(e->getExprLoc())});
            copy_taken(l, e, v->getNameAsString());
            if (const auto* m = dyn_cast<MemberExpr>(bare(e)); m && isa<FieldDecl>(m->getMemberDecl()) && cast<FieldDecl>(m->getMemberDecl())->getParent()->isUnion()) escaped(l, "a union", e->getExprLoc());
            return;
        }
        // A constructor filling in its own object: whoever holds the object holds these.
        if (isa_and_nonnull<CXXConstructorDecl>(fn_)) if (const auto* m = dyn_cast<MemberExpr>(bare(e)); m && isa<CXXThisExpr>(m->getBase()->IgnoreParenImpCasts())) {
            if (writing_) add(to_.returned, l);
            add(s[&this_], within(l));
            return;
        }
        if (isa<MaterializeTemporaryExpr>(e->IgnoreParenImpCasts())) return;
        escaped(l, name(e), e->getExprLoc());
    }

    // What a function of the library may put where: v.push_back(&m[k]), std::copy.
    void library_call(const Expr* call, const FunctionDecl* d, const Expr* me, const std::vector<const Expr*>& args, state& s) {
        const auto* m = dyn_cast<CXXMethodDecl>(d);
        const auto n = d->getNameAsString();
        const bool inserts = in(n, {"insert", "emplace_hint", "assign", "insert_after", "insert_range"}) && !args.empty() && file::iterator_like(record(args[0]->getType()));
        const auto give = [&](std::size_t i) {
            const auto* a = args[i];
            loans l;
            if (f_.carries(a->getType().getNonReferenceType())) l = value_or_content(a, s);
            return l;
        };
        if (me && m && !m->isConst()) {
            const auto t = me->getType()->isPointerType() ? me->getType()->getPointeeType() : me->getType().getNonReferenceType();
            if (f_.carries(t) && !in(n, {"begin", "end", "cbegin", "cend", "rbegin", "rend", "find", "at", "front", "back", "clear", "pop_back", "pop_front", "pop", "erase", "extract", "size", "empty", "lower_bound", "upper_bound", "equal_range",
                                         "reserve", "rehash", "data", "top", "get", "release", "value", "operator*", "operator->", "operator()", "shrink_to_fit", "remove", "remove_if", "sort", "unique", "reverse"})) {
                loans l;
                for (std::size_t i = 0; i < args.size(); ++i) {
                    if (inserts && file::iterator_like(record(args[i]->getType()))) { // Where to insert, or what to copy.
                        if (args.size() > 2 || i == 0) if (i == 0 && args.size() != 2) continue;
                        const auto p = element(args[i]->getType());
                        if (i == 0 && args.size() == 2 && !file::iterator_like(record(args[1]->getType()))) continue;
                        add(l, made_from(args[i], t, s));
                        if (!p.isNull() && !f_.carries(p)) continue;
                        if (f_.following(args[i]->getType()) != file::followed::other) { add(l, stored(give(i))); continue; }
                    }
                    add(l, give(i));
                    if (llvm::StringRef(n).ends_with("_range")) add(l, made_from(args[i], t, s));
                    // Something that keeps a reference: optional<reference_wrapper<T>>::emplace.
                    if (views(t) && !args[i]->isPRValue()) add(l, itself(location(args[i], s)));
                }
                add(l, from_constructors(call, d, args, me, t, s));
                if (!l.empty()) me->getType()->isPointerType() ? store_through(me, l, s, call) : store(me, l, s, false);
            }
        }
        // Where else it can write pointers to.
        const llvm::StringRef name = d->getIdentifier() ? d->getName() : "";
        static const std::set<std::string> reads{"find", "find_if", "find_if_not", "find_first_of", "find_end", "count", "count_if", "all_of", "any_of", "none_of", "lower_bound", "upper_bound", "equal_range", "binary_search", "distance", "advance", "next", "prev",
            "min_element", "max_element", "minmax_element", "equal", "mismatch", "search", "adjacent_find", "for_each", "for_each_n", "begin", "end", "cbegin", "cend", "rbegin", "rend", "get", "forward", "move_if_noexcept", "as_const", "accumulate", "includes",
            "lexicographical_compare", "is_sorted", "is_sorted_until", "ref", "cref", "addressof", "sort", "stable_sort", "partial_sort", "nth_element", "unique", "remove", "remove_if", "reverse", "rotate", "make_heap", "push_heap", "pop_heap", "sort_heap",
            "shuffle", "inplace_merge", "max", "min", "clamp", "is_permutation", "is_partitioned", "partition", "stable_partition", "partition_point", "back_inserter", "front_inserter", "inserter", "make_move_iterator", "make_reverse_iterator", "tie", "size", "data", "empty", "hash", "invoke"};
        if ((reads.count(n) && (d->isInStdNamespace() || true)) || (name == "move" && args.size() == 1) || in(n, {"operator==", "operator!=", "operator<", "operator>", "operator<=", "operator>=", "operator-", "operator<<", "operator>>"})) return;
        for (std::size_t i = 0; i < args.size(); ++i) {
            const auto* a = args[i];
            const QualType at = a->getType().getNonReferenceType();
            const QualType p = i < d->getNumParams() ? d->getParamDecl(static_cast<unsigned>(i))->getType() : QualType();
            const bool reference = !p.isNull() && p->isLValueReferenceType() && !p->getPointeeType().isConstQualified();
            bool pointer = at->isPointerType() || file::iterator_like(record(at));
            QualType to = reference && !pointer ? at : pointer ? (reference && !file::iterator_like(record(at)) ? at : file::pointee(at)) : QualType();
            if (reference && pointer && file::iterator_like(record(at))) to = at;
            if (!reference && !pointer) continue;
            if (!to.isNull() && (to.isConstQualified() || !f_.carries(to))) continue;
            if (!to.isNull() && !reference && f_.container(record(to))) continue; // An inserter: into a container, by elements.
            if (d->isExternC() && w_.others.known(d) && !to.isNull() && !to->isPointerType()) continue; // They keep nothing, but strtol writes to a char**.
            loans l = from_callbacks(call, d, args, me);
            const bool made = !l.empty(); // By a function of the program.
            for (std::size_t j = 0; j < args.size(); ++j) if (j != i) {
                add(l, give(j));
                if (!made) add(l, made_from(args[j], to, s));
            }
            if (me && f_.carries(me->getType().getNonReferenceType())) add(l, value_or_content(me, s));
            const auto old = reference ? content(a, s) : value_or_content(a, s);
            loans fresh;
            std::set_difference(l.begin(), l.end(), old.begin(), old.end(), std::back_inserter(fresh));
            if (fresh.empty()) continue;
            if (reference) store(a, fresh, s, false);
            else store_through(a, fresh, s, call);
        }
    }
    // Something is put where the pointer or iterator e points.
    void store_through(const Expr* e, const loans& l, state& s, const Expr* call) {
        if (const auto* v = target(e)) {
            add(s[v], l);
            remember(v, l);
            if (writing_) to_.held.push_back({l, f_.text(v->getNameAsString()), f_.where(e->getExprLoc())});
            copy_taken(l, e, v->getNameAsString());
        } else escaped(l, name(e), call->getExprLoc());
    }

    void unstep(const CFGElement& e, vars& v) {
        const auto st = e.getAs<CFGStmt>();
        if (!st) return; // The parts of an initialiser are statements of their own.
        const Stmt* x = st->getStmt();
        if (const auto* d = dyn_cast<DeclStmt>(x)) {
            for (const auto* one : d->decls()) if (const auto* w = dyn_cast<VarDecl>(one)) v.erase(w);
        } else if (const auto* w = replaced(x)) v.erase(w);
        if (const auto* l = dyn_cast<LambdaExpr>(x)) for (const auto& c : l->captures()) {
            if (c.capturesVariable()) v.insert(variable(c.getCapturedVar()));
            if (c.capturesThis()) v.insert(&this_);
        }
        if (const auto* w = used(x)) v.insert(w);
    }
    // Whether assigning to an object of this type gives it new pointers. Some write to
    // what they point to instead: std::tie(x), bitset::reference, or a class with its own operator=.
    static bool rebinds(QualType t, int depth = 0) {
        if (t->isReferenceType() || depth > 6) return false;
        while (t->isArrayType()) t = QualType(t->getArrayElementTypeNoTypeQual(), 0);
        const auto* r = record(t);
        if (!r) return true;
        if (!r->hasDefinition()) return false;
        const auto keeps = [&](QualType a) { return !rebinds(a, depth + 1); };
        if (r->isInStdNamespace()) return file::iterator_like(r) || (r->getIdentifier() && !in(r->getName(), {"reference", "_Bit_reference", "atomic_ref", "indirect_array", "slice_array", "gslice_array", "mask_array"}) && !file::any_type_arg(r, keeps));
        return !r->hasUserDeclaredCopyAssignment() && !r->hasUserDeclaredMoveAssignment() && !file::parts(r, keeps);
    }
    // The variable that x gives a new value to, forgetting the old one.
    static const VarDecl* replaced(const Stmt* x) {
        const Expr* left = nullptr;
        if (const auto* b = dyn_cast<BinaryOperator>(x); b && b->getOpcode() == BO_Assign) left = b->getLHS();
        if (const auto* o = dyn_cast<CXXOperatorCallExpr>(x); o && o->getOperator() == OO_Equal && rebinds(bare(o->getArg(0))->getType())) left = o->getArg(0);
        const auto* d = left ? dyn_cast<DeclRefExpr>(bare(left)) : nullptr;
        const auto* v = d ? dyn_cast<VarDecl>(d->getDecl()) : nullptr;
        return v && !v->getType()->isReferenceType() ? v : nullptr;
    }
    // The variable that x reads through.
    const void* used(const Stmt* x) {
        if (isa<CXXThisExpr>(x)) return &this_;
        const auto* d = dyn_cast<DeclRefExpr>(x);
        if (!d) return nullptr;
        const Stmt* up = parents_.getParentIgnoreParenImpCasts(const_cast<DeclRefExpr*>(d));
        if (up && replaced(up) == d->getDecl()) {
            const Expr* left = isa<BinaryOperator>(up) ? cast<BinaryOperator>(up)->getLHS() : cast<CXXOperatorCallExpr>(up)->getArg(0);
            if (bare(left) == d) return nullptr;
        }
        // p.second of a pair<iterator, bool> does not need the iterator.
        if (const auto* m = dyn_cast_or_null<MemberExpr>(up); m && !m->isArrow() && !d->getDecl()->getType()->isReferenceType() && m->getType()->isBooleanType()) return nullptr;
        if (const auto* b = dyn_cast<BindingDecl>(d->getDecl())) {
            const auto* v = dyn_cast<VarDecl>(b->getDecomposedDecl());
            if (!v->getType()->isReferenceType() && !halves(v) && !f_.carries(b->getType())) return nullptr;
            return v;
        }
        return dyn_cast<VarDecl>(d->getDecl());
    }

    // ------------------------------------------- what is needed at a change

    // The first use of v after element i of block b.
    sym first_use(const void* v, const CFGBlock* b, std::size_t i) {
        std::deque<std::pair<const CFGBlock*, std::size_t>> open{{b, i + 1}};
        std::set<const CFGBlock*> seen;
        while (!open.empty()) {
            const auto [at, from] = open.front();
            open.pop_front();
            bool stop = false;
            for (std::size_t j = from; j < at->size() && !stop; ++j) {
                const auto e = (*at)[static_cast<unsigned>(j)].getAs<CFGStmt>();
                if (!e) continue;
                if (used(e->getStmt()) == v) return f_.where(e->getStmt()->getBeginLoc());
                if (const auto* l = dyn_cast<LambdaExpr>(e->getStmt())) for (const auto& c : l->captures()) if (c.capturesVariable() && variable(c.getCapturedVar()) == v) return f_.where(l->getBeginLoc());
                stop = replaced(e->getStmt()) == v;
            }
            if (!stop) for (const auto& n : at->succs()) if (n && seen.insert(n).second) open.emplace_back(n, 0);
        }
        return 0;
    }
    void need(std::vector<live_loan>& to, const loans& l, const std::string& holder, sym use) {
        for (const int i : l) if (llvm::none_of(to, [&](const live_loan& o) { return o.which == i; })) to.push_back({i, f_.text(holder), use});
    }
    void variables_in(const Stmt* x, const state& s, std::vector<live_loan>& to) {
        if (!x || isa<LambdaExpr>(x)) return;
        if (const auto* d = dyn_cast<DeclRefExpr>(x)) {
            const auto* v = variable(d->getDecl());
            if (v && used(d)) need(to, of_variable(v, s), v->getNameAsString(), f_.where(d->getLocation()));
        }
        for (const auto* c : x->children()) variables_in(c, s, to);
    }
    // What the variables hold that are needed after element i of block b.
    void variables_after(const state& s, const vars& after, const CFGBlock* b, std::size_t i, std::vector<live_loan>& r) {
        // Several may hold the same pointer, and a note names one. So always in this order,
        // which begins with the last variable.
        const auto place = [&](const void* v) -> std::pair<int, unsigned> {
            if (v == &this_) return {1, 0};
            if (temporaries_.count(v)) return {2, static_cast<const Expr*>(v)->getBeginLoc().getRawEncoding()};
            return v == &result_ ? std::pair{3, 0u} : std::pair{0, ~static_cast<const VarDecl*>(v)->getLocation().getRawEncoding()};
        };
        std::map<std::pair<int, unsigned>, std::vector<const void*>> holders;
        for (const auto& [v, l] : s) if (after.count(v)) holders[place(v)].push_back(v);
        for (const auto& [p, same] : holders) for (const auto* v : same) {
            const auto& l = s.at(v);
            if (v == &result_) need(r, l, "the result", 0);
            else if (v == &this_) need(r, l, "this", first_use(v, b, i));
            else if (temporaries_.count(v)) need(r, l, "a temporary object", 0);
            else need(r, l, static_cast<const VarDecl*>(v)->getNameAsString(), first_use(v, b, i));
        }
        // Variables that lambdas fill in.
        holders.clear();
        for (const auto* v : captured_) if (f_.carries(v->getType())) holders[place(v)].push_back(v);
        for (const auto& [p, same] : holders) for (const auto* v : same) need(r, of_variable(static_cast<const VarDecl*>(v), s), static_cast<const VarDecl*>(v)->getNameAsString(), 0);
    }
    std::vector<live_loan> needed_at(const Expr* x, const state& s, const vars& after, const CFGBlock* b, std::size_t i) {
        std::vector<live_loan> r;
        // Parts of the same expression that are ready before x and read after it.
        const auto ready = [&](const Expr* e, bool unordered) {
            if (e == nullptr) return;
            loans l = passed(e, s);
            if (unordered) if (const auto* c = dyn_cast<ImplicitCastExpr>(e->IgnoreParens()); c && c->getCastKind() == CK_LValueToRValue) add(l, location(c->getSubExpr(), s));
            need(r, l, "", f_.where(e->getBeginLoc()));
        };
        const Stmt* child = x;
        for (const Stmt* up = parents_.getParent(x); up; child = up, up = parents_.getParent(up)) {
            if (!isa<Expr>(up)) break;
            if (const auto* a = dyn_cast<BinaryOperator>(up)) {
                const bool left = a->getLHS() == child;
                if (a->isLogicalOp() || a->getOpcode() == BO_Comma) continue;
                if (a->isAssignmentOp()) { // The right side first.
                    if (left) ready(a->getRHS(), false);
                    else variables_in(a->getLHS(), s, r);
                } else {
                    ready(left ? a->getRHS() : a->getLHS(), true);
                    variables_in(left ? a->getRHS() : a->getLHS(), s, r);
                }
            } else if (const auto* o = dyn_cast<CXXOperatorCallExpr>(up); o && o->getNumArgs() == 2 && o->getOperator() != OO_Call) {
                const bool left = o->getArg(0) == child;
                const Expr* other = o->getArg(left ? 1 : 0);
                if (o->isAssignmentOp()) {
                    if (left) ready(other, false);
                    else variables_in(other, s, r);
                } else if (in_list(o->getOperator(), {OO_LessLess, OO_GreaterGreater, OO_Subscript})) {
                    if (left) variables_in(other, s, r);
                    else ready(other, false);
                } else {
                    ready(other, false);
                    variables_in(other, s, r);
                }
            } else if (const auto* c = dyn_cast<CallExpr>(up)) {
                const auto* m = dyn_cast<CXXMemberCallExpr>(c);
                if (m && m->getCallee() == child) { // The object first, then the arguments.
                    for (const auto* a : c->arguments()) variables_in(a, s, r);
                    continue;
                }
                if (m) {
                    const auto* o = m->getImplicitObjectArgument();
                    if (o) need(r, passed(o, s), "", f_.where(o->getBeginLoc()));
                }
                for (const auto* a : c->arguments()) if (a != child) {
                    ready(a, false);
                    variables_in(a, s, r);
                }
            } else if (const auto* c = dyn_cast<CXXConstructExpr>(up)) {
                bool seen = false;
                for (const auto* a : c->arguments()) {
                    if (a == child) { seen = true; continue; }
                    if (!c->isListInitialization() || !seen) ready(a, false);
                    if (!c->isListInitialization() || seen) variables_in(a, s, r);
                }
            } else if (const auto* l = dyn_cast<InitListExpr>(up)) {
                bool seen = false;
                for (const auto* a : l->inits()) {
                    if (a == child) seen = true;
                    else if (!seen) ready(a, false);
                    else variables_in(a, s, r);
                }
            } else if (!isa<ConditionalOperator, CastExpr, ParenExpr, FullExpr, MaterializeTemporaryExpr, CXXBindTemporaryExpr, UnaryOperator, MemberExpr>(up)) {
                for (const auto* a : up->children()) if (const auto* y = dyn_cast_or_null<Expr>(a); y && y != child) {
                    ready(y, true);
                    variables_in(y, s, r);
                }
            }
        }
        variables_after(s, after, b, i, r);
        return r;
    }

    // ------------------------------------------------------------ writing down

    void changed(const places& of, const std::string& how, SourceLocation l, const std::vector<live_loan>& live, bool moves = false) {
        for (const auto& p : of) if (p.key) to_.changes.push_back({.of = p, .moves = moves, .how = f_.text(how), .loc = f_.where(l), .live = live});
    }
    // Whether no stream, error or such can be in something of type t, or where it leads.
    bool plain(QualType t, int depth = 0) {
        t = t.getNonReferenceType();
        while (t->isPointerType() || t->isArrayType()) t = t->isPointerType() ? t->getPointeeType() : QualType(t->getArrayElementTypeNoTypeQual(), 0);
        if (t->isArithmeticType() || t->isEnumeralType()) return true;
        const auto* r = record(t);
        if (!r || depth > 8 || !r->isInStdNamespace() || !r->getIdentifier()) return false;
        const bool known = f_.container(r) || f_.following(t) != file::followed::other || in(r->getName(), {"basic_string", "basic_string_view", "vector", "array", "deque", "list", "pair", "tuple", "optional", "allocator", "char_traits", "less", "greater", "equal_to", "hash", "__normal_iterator"});
        return known && !file::any_type_arg(r, [&](QualType a) { return !plain(a, depth + 1); });
    }
    // Calls that the source does not show: x may do e. The functions of the program
    // get something out of `during`, which is needed until the end. If only some of it
    // can be the object that a virtual function is called on, that is `selves`.
    void apply(const effects& e, const void* x, const std::string& how, SourceLocation l, const loans& during, const std::vector<live_loan>& live, const CXXRecordDecl* own, const std::vector<place>& busy = {}, const loans* selves = nullptr) {
        if (e.none()) return;
        const auto inside = [&] {
            auto r = live;
            need(r, during, "", f_.where(l));
            return r;
        }();
        const auto reached = [&](loans r) {
            add(r, follow(loans(r)));
            return both(r);
        };
        const auto handed = reached(during);
        const auto call = [&](const std::string& callee, const void* key, std::size_t args) {
            auto& c = to_.calls[static_cast<std::size_t>(site(x, key))];
            c.callee = f_.text(callee), c.loc = f_.where(l), c.outside = true, c.busy = busy;
            fill(c, std::vector<argument>(args, argument{handed, {}, {}, 0}), inside);
        };
        for (const auto* g : e.calls) {
            call(f_.id(g), g, g->getNumParams() + 1), body_needed(g);
            // An allocator of the program gets memory, not elements.
            if (own && allocates(own, g)) for (auto& a : to_.calls[static_cast<std::size_t>(site(x, g))].args) a.held.clear();
        }
        for (const auto* r : e.destroys) call(end_of(f_, r), r, 1);
        if (e.indirect) call(any_function, any_function, 9);
        if (e.cleans_up) call(any_cleanup, any_cleanup, 1);
        if (e.overridden) {
            call(any_override, any_override, 9);
            if (selves) to_.calls[static_cast<std::size_t>(site(x, any_override))].args[0].held = reached(*selves);
        }
        for (const auto& [r, moves] : e.changes) if (r != own) {
            const place p = make((moves ? "i:" : "t:") + f_.canon(r));
            f_.describe(p, "a container", f_.ast.getTypeDeclType(r), {}, false);
            changed({p}, how, l, inside, moves);
        }
        for (const auto* g : e.later) w_.kept(g, any_function);
        for (const auto* g : e.cleanup) w_.kept(g, any_cleanup);
    }
    static bool allocates(const CXXRecordDecl* container, const FunctionDecl* g) {
        const auto* m = dyn_cast<CXXMethodDecl>(g);
        const auto* args = template_args(container);
        if (!m || !args || !args->size() || args->get(args->size() - 1).getKind() != TemplateArgument::Type) return false;
        const auto* a = record(args->get(args->size() - 1).getAsType());
        const auto template_of = [](const CXXRecordDecl* r) -> const Decl* {
            const auto* s = dyn_cast_or_null<ClassTemplateSpecializationDecl>(r);
            return s ? static_cast<const Decl*>(s->getSpecializedTemplate()->getCanonicalDecl()) : r ? r->getCanonicalDecl() : nullptr;
        };
        return a && template_of(a) == template_of(m->getParent());
    }
    void body_needed(const FunctionDecl* d) {
        if (d->hasBody() || d->isDefaulted() || d->isImplicit() || d->isPureVirtual()) return;
        const sym id = f_.text(f_.id(d));
        if (!f_.out.called.emplace(id, f_.text(d->getQualifiedNameAsString())).second) return;
        std::set<const Type*> done;
        auto& to = f_.out.reach[id];
        for (const auto* p : d->parameters()) reaches(p->getType(), to, done);
        if (const auto* m = dyn_cast<CXXMethodDecl>(d); m) reaches(f_.ast.getTypeDeclType(m->getParent()), to, done);
    }
    // The members that code with a t can get at, or only those inside it.
    void reaches(QualType t, std::set<sym>& to, std::set<const Type*>& done, bool inside = false) {
        t = t.getNonReferenceType().getCanonicalType();
        while ((t->isPointerType() && !inside) || t->isArrayType()) t = t->isPointerType() ? t->getPointeeType() : QualType(t->getArrayElementTypeNoTypeQual(), 0);
        const auto* r = record(t);
        if (!r || !r->hasDefinition() || !done.insert(t.getTypePtr()).second) return;
        file::any_type_arg(r, [&](QualType a) { reaches(a, to, done, inside); return false; });
        if (f_.foreign(r) || (inside && r->isLambda())) return;
        for (const auto* x : r->fields()) {
            if (f_.mentions_container(x->getType()) && !(inside && (x->getType()->isPointerType() || x->getType()->isReferenceType()))) to.insert(f_.text("f:" + f_.id(x))), to.insert(f_.text("f:" + f_.id(x) + "[]"));
            if (!inside || !x->getType()->isReferenceType()) reaches(x->getType(), to, done, inside);
        }
        for (const auto& b : r->bases()) reaches(b.getType(), to, done, inside);
    }
    // The end of an object: of a variable, a temporary, or by delete.
    void ending(const CFGElement& e, const state& s, const vars& after, const CFGBlock* b, std::size_t i) {
        QualType t;
        loans held;
        std::string object_name;
        SourceLocation l;
        const void* key = nullptr;
        vars rest = after;
        if (const auto d = e.getAs<CFGAutomaticObjDtor>()) {
            const auto* v = d->getVarDecl();
            t = v->getType().getNonReferenceType(), key = v, l = v->getLocation(), object_name = "L" + f_.key(v);
            held = within(of_variable(v, s));
            rest.erase(v);
        } else if (const auto d = e.getAs<CFGTemporaryDtor>()) {
            const auto* x = d->getBindTemporaryExpr();
            t = x->getType(), key = x, l = x->getBeginLoc();
            held = within(value(x, s));
            rest.erase(x);
        } else if (const auto d = e.getAs<CFGDeleteDtor>()) {
            const auto* x = d->getDeleteExpr();
            t = x->getDestroyedType(), key = x, l = x->getBeginLoc();
            held = value(x->getArgument(), s);
            object_name = object(x->getArgument());
        } else return;
        if (t.isNull()) return;
        const auto& w = w_.others.death(t);
        if (w.none()) return;
        std::vector<live_loan> live;
        variables_after(s, rest, b, i, live);
        apply(w, key, "the end of an object", l, held, live, nullptr);
        for (const auto* r : w.destroys) {
            auto& c = to_.calls[static_cast<std::size_t>(site(key, r))];
            c.args[0].object = same(t, f_.ast.getTypeDeclType(r)) ? f_.text(object_name) : 0;
            if (f_.container_in(QualType(r->getTypeForDecl(), 0))) c.args[0].containers = {some(QualType(r->getTypeForDecl(), 0))};
        }
    }

    // Writes down what x does to containers, and calls.
    void note(const Expr* x, const state& s, const vars& after, const CFGBlock* b, std::size_t i) {
        strange(x, s);
        std::optional<std::vector<live_loan>> memo;
        const auto live = [&]() -> const std::vector<live_loan>& {
            if (!memo) memo = needed_at(x, s, after, b, i);
            return *memo;
        };
        const FunctionDecl* d = nullptr;
        const Expr* me = nullptr;
        std::vector<const Expr*> args;
        const CXXMethodDecl* own = nullptr;
        if (const auto* l = dyn_cast<LambdaExpr>(x)) {
            for (const auto& c : l->captures()) if (c.capturesVariable()) if (const auto* v = dyn_cast<VarDecl>(c.getCapturedVar()); v && v->isInitCapture() && v->getInit()) {
                if (f_.container_in(v->getType()) && v->getType()->isPointerType()) name_for(f_.key(v), v->getInit());
                if (f_.carries(v->getType())) f_.out.stored[f_.text("out " + f_.key(v))].emplace_back(f_.text(id_), v->getType()->isReferenceType() ? passed(v->getInit(), s) : value_or_content(v->getInit(), s));
            }
            for (const auto& c : l->captures()) if (c.capturesVariable()) if (const auto* v = variable(c.getCapturedVar()); v && !v->isInitCapture()) remember(v, all_[v]);
            return;
        }
        if (const auto* n = dyn_cast<InitListExpr>(x)) return fields(n);
        if (const auto* c = dyn_cast<CallExpr>(x)) {
            d = c->getDirectCallee();
            me = self(c);
            if (isa<CXXPseudoDestructorExpr>(c->getCallee()->IgnoreParenImpCasts())) return;
            for (const auto* a : c->arguments()) if (a != me || !isa<CXXOperatorCallExpr>(c)) args.push_back(a);
            if ((own = container_method(c))) {
                const auto n = spelled(own);
                if (in(n, {"insert", "emplace", "emplace_hint", "try_emplace", "insert_or_assign", "insert_range", "operator[]", "erase", "extract", "merge", "reserve", "rehash"})) changed(which(me), n, x->getExprLoc(), live());
                if (n == "swap") changed(which(me), n, x->getExprLoc(), live(), true);
                if (in(n, {"merge", "swap"}) && !args.empty()) changed(which(args[0]), n, x->getExprLoc(), live(), n == "swap");
                if (n == "operator=" && own->isMoveAssignmentOperator()) moved_from(args[0], x, live());
                if (in(n, {"extract", "merge"})) for (const auto& p : which(me)) f_.out.std_only.emplace_back(p, f_.text(n + " takes elements out of the container without moving them"), f_.where(x->getExprLoc()));
            }
        } else if (const auto* c = dyn_cast<CXXConstructExpr>(x)) {
            d = c->getConstructor();
            for (const auto* a : c->arguments()) args.push_back(a);
            if (c->getConstructor()->isMoveConstructor() && args.size()) moved_from(args[0], x, live());
        } else return;
        // Default arguments run here.
        for (const auto* a : args) if (const auto* p = dyn_cast<CXXDefaultArgExpr>(a)) starting(p, p->getParam(), live());

        if (d && (f_.foreign(d) || own)) {
            loans during, selves;
            for (const auto* a : args) {
                auto r = value_or_content(a, s);
                if (!a->isPRValue()) add(r, itself(location(a, s)));
                add(during, r);
                if (!plain(a->getType())) add(selves, r);
            }
            if (me) {
                auto r = itself(of_self(me, s)); // handlers[i](): the function that runs is an element.
                if (f_.carries(me->getType().getNonReferenceType())) add(r, value_or_content(me, s));
                add(during, r);
                if (!plain(me->getType())) add(selves, r);
            }
            const auto& e = w_.others.of(d);
            if (!e.calls.empty() || e.indirect || e.overridden) {
                if (own) add(during, elements(which(me), false, false, spelled(own), x->getExprLoc()));
                for (const auto* a : args) if (f_.container_in(a->getType()) && !a->getType()->isPointerType()) add(during, elements(which(a), false, false, d->getNameAsString(), x->getExprLoc()));
            }
            const auto n = d->getIdentifier() ? d->getName() : "";
            if (n == "register_callback") f_.out.overriders.emplace_back(f_.text(any_override), f_.text(any_function)); // Streams call it.
            if (!own) {
                for (std::size_t k = 0; k < args.size(); ++k) {
                    const QualType t = args[k]->getType();
                    if (!f_.container_in(t) || t->isPointerType()) continue;
                    const QualType p = k < d->getNumParams() ? d->getParamDecl(static_cast<unsigned>(k))->getType() : QualType();
                    if (p.isNull() || !p->isReferenceType() || p->getPointeeType().isConstQualified()) continue;
                    if (!isa<CXXConstructorDecl>(d) && !in(n, {"begin", "end", "rbegin", "rend", "cbegin", "cend", "size", "empty", "forward", "move", "move_if_noexcept", "as_const", "addressof", "ref", "cref", "get", "tie", "make_pair", "make_tuple", "make_unique", "make_shared", "inserter"}))
                        changed(which(args[k]), "std::" + n.str(), x->getExprLoc(), live(), n == "swap");
                    if (p->isRValueReferenceType() && (args[k]->isXValue() || args[k]->isPRValue()) && !in(n, {"forward", "move"})) moved_from(args[k], x, live());
                }
                for (std::size_t k = 0; k < args.size(); ++k) keep_alias(args[k], k < d->getNumParams() ? d->getParamDecl(static_cast<unsigned>(k))->getType() : QualType());
            }
            apply(effect_of(x, d, args, me), x, d->getNameAsString(), x->getExprLoc(), during, live(), own ? record(record_type(own)) : nullptr, own && !own->isConst() ? which(me) : std::vector<place>{}, &selves);
            if (e.opaque) {
                escaped(during, d->getQualifiedNameAsString() + ", whose source is not there,", x->getExprLoc());
                for (const auto* a : args) if (f_.container_in(a->getType())) for (const auto& p : which(a)) f_.out.doubts.emplace_back(p.key, f_.text("is passed to " + d->getQualifiedNameAsString() + ", whose source is not there"), f_.where(x->getExprLoc()));
            }
            if (e.threads || in(n, {"signal", "sigaction"}) || (e.opaque && llvm::any_of(args, [&](const Expr* a) { return a->getType()->isFunctionPointerType() || (record(a->getType()) && !f_.foreign(record(a->getType()))); }))) thread(e, args, n, x->getExprLoc());
            if (in(n, {"bit_cast", "__builtin_bit_cast", "memcpy", "memmove", "bcopy", "__builtin_memcpy", "__builtin_memmove"})) {
                loans bytes;
                for (const auto* a : args) add(bytes, a->isPRValue() ? stored(value(a, s)) : content(a, s));
                escaped(bytes, "a copy of its bytes", x->getExprLoc());
            }
            return;
        }
        if (d && isa<CXXConstructorDecl>(d) && cast<CXXConstructorDecl>(d)->isCopyOrMoveConstructor() && (d->isImplicit() || d->isDefaulted())) {
            apply(w_.others.of(d), x, "a copy", x->getExprLoc(), {}, live(), nullptr);
            return;
        }
        if (d && d->isDefaulted() && !d->hasBody()) return;
        const int n = site(x);
        std::vector<argument> list(1);
        if (me) list[0] = pass(me, me->getType(), s);
        else if (parts_.count(x)) { // A constructor for a base class or a member.
            if (const auto it = s.find(&this_); it != s.end()) list[0].held = it->second;
        } else if (const auto* m = dyn_cast<BinaryOperator>(isa<CallExpr>(x) ? cast<CallExpr>(x)->getCallee()->IgnoreParens() : x); m && m->isPtrMemOp()) list[0] = pass(m->getLHS(), m->getLHS()->getType(), s);
        for (std::size_t k = 0; k < args.size(); ++k) {
            const auto t = d && k < d->getNumParams() ? d->getParamDecl(static_cast<unsigned>(k))->getType() : args[k]->isPRValue() ? args[k]->getType() : f_.ast.getLValueReferenceType(args[k]->getType());
            list.push_back(pass(args[k], t, s));
            keep_alias(args[k], t);
        }
        auto l = live();
        auto& c = to_.calls[static_cast<std::size_t>(n)];
        if (d) c.callee = f_.text(f_.id(d));
        else {
            // Through a pointer.
            auto t = cast<CallExpr>(x)->getCallee()->getType();
            if (t->isPointerType()) t = t->getPointeeType();
            const auto* p = t->getAs<FunctionProtoType>();
            c.callee = f_.text(p ? any_of_type(f_, p) : any_function);
        }
        c.loc = f_.where(x->getExprLoc());
        fill(c, list, l);
        if (d) body_needed(d);
    }
    std::map<const Expr*, effects> effects_;
    const effects& effect_of(const Expr* x, const FunctionDecl* d, const std::vector<const Expr*>& args, const Expr* me) {
        const auto [it, added] = effects_.try_emplace(x);
        if (added) {
            it->second = w_.others.of(d);
            if (it->second.indirect && !it->second.opaque) direct(it->second, args, me);
        }
        return it->second;
    }
    // A thread or a signal handler may run something of the program from here on.
    void thread(const effects& e, const std::vector<const Expr*>& args, llvm::StringRef name, SourceLocation l) {
        const auto start = [&](const std::string& f) { f_.out.threads.emplace(f_.text(f), f_.where(l)); };
        effects all;
        all.indirect = e.later.empty() && !in(name, {"signal", "sigaction"});
        for (const auto* k : e.later) {
            const auto& o = w_.others.of(k);
            all.calls.insert(o.calls.begin(), o.calls.end());
            all.indirect |= o.indirect, all.overridden |= o.overridden;
        }
        direct(all, args, nullptr);
        for (const auto* g : all.calls) start(f_.id(g));
        if (all.indirect) start(any_function);
        if (all.overridden) start(any_override);
        if (in(name, {"signal", "sigaction"})) start("*:void(int,)"), start("*:void(int,siginfo_t *,void *,)");
    }
    // An unknown function that the library calls is often one of the arguments.
    void direct(effects& e, const std::vector<const Expr*>& args, const Expr* me) {
        std::vector<const FunctionDecl*> found;
        for (const auto* a : args) {
            const auto* y = a->IgnoreParenImpCasts();
            if (const auto* u = dyn_cast<UnaryOperator>(y); u && u->getOpcode() == UO_AddrOf) y = u->getSubExpr()->IgnoreParenImpCasts();
            const auto* r = dyn_cast<DeclRefExpr>(y);
            const auto* g = r ? dyn_cast<FunctionDecl>(r->getDecl()) : nullptr;
            if (g) found.push_back(g);
            else if (a->getType()->isFunctionPointerType() || a->getType()->isMemberPointerType()) return;
            else if (const auto* c = record(a->getType()); c && c->getIdentifier() && in(c->getName(), {"function", "move_only_function"})) return;
        }
        if (found.empty()) return;
        if (me) if (const auto* c = record(me->getType()); c && !(c->getIdentifier() && c->getName().starts_with("basic_"))) return;
        e.indirect = false;
        for (const auto* g : found) {
            if (!f_.foreign(g)) e.calls.insert(g);
            else {
                const auto& o = w_.others.of(g);
                e.calls.insert(o.calls.begin(), o.calls.end());
                e.changes.insert(o.changes.begin(), o.changes.end());
                e.indirect |= o.indirect, e.overridden |= o.overridden;
            }
        }
    }
    // Something that has containers in it is moved. Those are then somewhere else.
    void moved_from(const Expr* e, const Expr* x, const std::vector<live_loan>& live) {
        const auto* y = e->IgnoreParenImpCasts();
        if (e->isPRValue() || isa<MaterializeTemporaryExpr>(y)) return;
        if (f_.container_in(e->getType())) return changed(which(e), "move", x->getExprLoc(), live, true);
        if (!f_.mentions_container(e->getType()) && !has_container(e->getType())) return;
        for (const auto& [p, t] : root(e)) if (const auto k = f_.out.text[p.key]; f_.mentions_container(t) && !k.starts_with("t:")) changed({k.ends_with("[]") ? p : make(k + "[]")}, "move", x->getExprLoc(), live, true);
        std::set<const Type*> done;
        std::set<sym> all;
        reaches(e->getType(), all, done, true);
        for (const sym k : all) changed({{k, 0}}, "move", x->getExprLoc(), live, true);
    }
    bool has_container(QualType t) {
        std::set<const Type*> done;
        std::set<sym> all;
        reaches(t, all, done, true);
        return !all.empty();
    }
    // A default argument or a member's initialiser, as a call.
    void starting(const Expr* e, const Decl* of, const std::vector<live_loan>& live) {
        auto& c = to_.calls[static_cast<std::size_t>(site(e, of))];
        c.callee = f_.text(start_of(f_, of)), c.loc = f_.where(e->getExprLoc());
        fill(c, {{}}, live);
    }
    // Which containers the members of a new object refer to.
    void fields(const InitListExpr* n) {
        if (!n->isSemanticForm() && n->getSemanticForm()) n = n->getSemanticForm();
        const auto* r = record(n->getType());
        if (!r || f_.foreign(r) || !r->hasDefinition()) return;
        unsigned i = r->getNumBases();
        for (const auto* m : r->fields()) {
            if (m->isBitField() && !m->getIdentifier()) continue;
            if (r->isUnion() && n->getInitializedFieldInUnion() != m) continue;
            if (i >= n->getNumInits()) break;
            const auto* e = n->getInit(i++);
            if ((m->getType()->isPointerType() || m->getType()->isReferenceType()) && f_.container_in(m->getType())) name_for("f:" + f_.id(m), e);
            if (isa<CXXDefaultInitExpr>(e)) starting(e, m, {});
        }
    }
    // Whoever gets a reference to a pointer to a container can change what it means.
    void keep_alias(const Expr* a, QualType p) {
        const auto t = a->getType();
        const auto* u = dyn_cast<UnaryOperator>(a->IgnoreParenImpCasts());
        const Expr* e = nullptr;
        if (u && u->getOpcode() == UO_AddrOf && u->getSubExpr()->getType()->isPointerType()) e = u->getSubExpr();
        else if (!a->isPRValue() && t->isPointerType() && (p.isNull() || (p->isReferenceType() && !p->getPointeeType().isConstQualified()))) e = a;
        if (e && f_.container_in(e->getType())) anything(e);
    }
    void anything(const Expr* e) {
        if (const auto k = alias(e); !k.empty() && writing_) f_.out.names.emplace_back(f_.text(k), some(e->getType()));
    }
    // Ways to lose sight of a pointer.
    void strange(const Expr* x, const state& s) {
        if (const auto* c = dyn_cast<CastExpr>(x)) {
            if (c->getCastKind() == CK_PointerToIntegral) escaped(value(c->getSubExpr(), s), "a number", x->getExprLoc());
            if (c->getCastKind() == CK_LValueToRValueBitCast) escaped(content(c->getSubExpr(), s), "a copy of its bytes", x->getExprLoc());
        }
        if (const auto* t = dyn_cast<CXXThrowExpr>(x); t && t->getSubExpr()) escaped(value_or_content(t->getSubExpr(), s), "an exception", x->getExprLoc());
        if (isa<AtomicExpr, VAArgExpr>(x)) escaped(anything_in(x, s), "something atomic", x->getExprLoc());
        // A pointer to a pointer to a container.
        if (const auto* u = dyn_cast<UnaryOperator>(x); u && u->getOpcode() == UO_AddrOf && u->getSubExpr()->getType()->isPointerType() && f_.container_in(u->getSubExpr()->getType()) && !seen_.argument_of.count(u)) anything(u->getSubExpr());
        if (const auto* d = dyn_cast<DeclRefExpr>(x)) if (const auto* f = dyn_cast<FunctionDecl>(d->getDecl()); f && !called(d)) w_.given_away(f);
        if (const auto* c = dyn_cast<CXXMemberCallExpr>(x)) if (const auto* v = dyn_cast_or_null<CXXConversionDecl>(c->getMethodDecl()); v && v->getParent()->isLambda()) {
            w_.given_away(v->getParent()->getLambdaCallOperator());
            if (const auto* t = v->getParent()->getLambdaCallOperator()->getDescribedFunctionTemplate()) for (const auto* i : t->specializations()) w_.given_away(i);
        }
    }
    // Whether d is the function in a call, and nothing else.
    bool called(const DeclRefExpr* d) {
        const Stmt* child = d;
        for (const Stmt* up = parents_.getParent(d); up; child = up, up = parents_.getParent(up)) {
            if (const auto* c = dyn_cast<CallExpr>(up)) {
                if (c->getCallee() == child) return true;
                const auto* g = c->getDirectCallee();
                if (!g || !f_.foreign(g) || !w_.others.known(g) || (isa<CXXMethodDecl>(g) && !cast<CXXMethodDecl>(g)->isStatic())) return false;
                const auto& e = w_.others.of(g);
                return e.indirect && e.later.empty() && e.cleanup.empty() && !has_function(g->getReturnType()); // Calls it, but does not keep it. See direct().
            }
            if (!isa<CastExpr, ParenExpr>(up)) return false;
        }
        return false;
    }
    // Whether an object of type t may be or hold a pointer to a function.
    static bool has_function(QualType t, int depth = 0) {
        while (!t.isNull() && (t->isPointerType() || t->isReferenceType() || t->isMemberPointerType())) {
            if (t->isMemberFunctionPointerType()) return true;
            t = t->getPointeeType();
        }
        return !t.isNull() && (t->isFunctionType() || depth > 6 || file::any_type_arg(record(t), [&](QualType a) { return has_function(a, depth + 1); }));
    }
    argument pass(const Expr* e, QualType param, const state& s) {
        argument a;
        if (f_.carries(param) || e->isGLValue()) a.held = passed(e, s);
        if (f_.container_in(param)) a.containers = param->isReferenceType() || param->isPointerType() || e->getType()->isPointerType() || e->isGLValue() ? which(e) : places{};
        else if (f_.mentions_container(param)) for (const auto& [p, t] : root(e)) a.containers.push_back(p);
        a.object = f_.text(object(e));
        const auto* x = e->IgnoreParenImpCasts();
        if (const auto* u = dyn_cast<UnaryOperator>(x); u && u->getOpcode() == UO_AddrOf) x = u->getSubExpr();
        if (x->isGLValue()) if (const auto* v = owner(x)) if (const auto it = all_.find(v); it != all_.end()) a.later = it->second;
        return a;
    }
};

// ------------------------------------------------------------- whole files

class visitor : public RecursiveASTVisitor<visitor> {
    file& f_;
    world w_;
    order order_;
    std::set<sym> done_;

public:
    explicit visitor(file& f) : f_(f), w_(f), order_(f, w_.others) {}
    bool shouldVisitTemplateInstantiations() const { return true; }
    bool shouldVisitImplicitCode() const { return true; }
    bool shouldVisitLambdaBody() const { return true; }
    bool TraverseInitListExpr(InitListExpr* l) { return TraverseSynOrSemInitListExpr(converted(l)); }

    bool TraverseDecl(Decl* d) {
        if (d && !isa<TranslationUnitDecl, NamespaceDecl, LinkageSpecDecl>(d) && f_.foreign(d)) return true;
        return RecursiveASTVisitor::TraverseDecl(d);
    }
    bool VisitLambdaExpr(LambdaExpr* l) {
        VisitFunctionDecl(l->getCallOperator());
        if (auto* t = l->getCallOperator()->getDescribedFunctionTemplate()) for (auto* i : t->specializations()) VisitFunctionDecl(i);
        VisitCXXRecordDecl(l->getLambdaClass());
        return true;
    }
    bool VisitFunctionDecl(FunctionDecl* d) {
        if (d->isDependentContext() || d->isInvalidDecl() || f_.foreign(d)) return true;
        if (const auto* m = dyn_cast<CXXMethodDecl>(d)) overrides(m, f_.text(f_.id(d)));
        if (!d->doesThisDeclarationHaveABody() || !d->getBody()) return true;
        if (const auto* c = dyn_cast<CXXConstructorDecl>(d); d->isImplicit() && !(c && c->isDefaultConstructor())) return true;
        const sym id = f_.text(f_.id(d));
        if (!done_.insert(id).second) return true;
        auto& to = f_.out.functions[id];
        to.name = f_.text(isa<CXXMethodDecl>(d) && cast<CXXMethodDecl>(d)->getParent()->isLambda() ? "a lambda" : d->getQualifiedNameAsString());
        reader(w_, d, to).run();
        return true;
    }
    void overrides(const CXXMethodDecl* m, sym id) {
        for (const auto* o : m->overridden_methods()) {
            if (!f_.foreign(o)) f_.out.overriders.emplace_back(f_.text(f_.id(o)), id);
            else if (!o->getParent()->isInStdNamespace() || isa<CXXDestructorDecl>(o)) w_.given_away(m), f_.out.overriders.emplace_back(f_.text(any_override), id); // The library may call it at any time.
            else for (const char* to : {any_function, any_override}) f_.out.overriders.emplace_back(f_.text(to), id);
            overrides(o, id);
        }
    }
    bool VisitCXXThrowExpr(CXXThrowExpr* t) { // A std::exception_ptr may end it.
        if (const auto* r = t->getSubExpr() ? record(t->getSubExpr()->getType()) : nullptr; r && !f_.foreign(r)) f_.out.overriders.emplace_back(f_.text(any_cleanup), f_.text(end_of(f_, r)));
        return true;
    }
    bool replaces_std(const CXXMethodDecl* m) {
        return llvm::any_of(m->overridden_methods(), [&](const CXXMethodDecl* o) { return f_.foreign(o) || replaces_std(o); });
    }
    // What happens at the end of an object, whether or not its class has a destructor.
    bool VisitCXXRecordDecl(CXXRecordDecl* r) {
        if (!r->isThisDeclarationADefinition() || r->isDependentContext() || r->isInvalidDecl() || f_.foreign(r)) return true;
        const sym id = f_.text(end_of(f_, r));
        for (const auto& b : r->bases()) if (const auto* o = record(b.getType()); o && !f_.foreign(o)) f_.out.overriders.emplace_back(f_.text(end_of(f_, o)), id);
        if (const auto* d = r->getDestructor(); d && replaces_std(d)) f_.out.overriders.emplace_back(f_.text(any_override), id);
        if (r->hasTrivialDestructor() || !done_.insert(id).second) return true;
        auto& to = f_.out.functions[id];
        to.name = f_.text("the end of a " + r->getNameAsString());
        to.table = {{.from = loan::parameter, .index = 0}, {.from = loan::parameter, .index = 0, .within = true, .stored = true}};
        const auto call = [&](const std::string& callee, const std::string& path) {
            call_site c;
            c.callee = f_.text(callee), c.loc = f_.where(r->getLocation()), c.listed = true;
            c.args.push_back({{0, 1}, {}, {}, f_.text(path)});
            to.calls.push_back(std::move(c));
        };
        if (const auto* d = r->getDestructor(); d && d->isUserProvided()) call(f_.id(d), "P0");
        const auto part = [&](QualType t, const std::string& path) {
            const auto& e = w_.others.death(t);
            for (const auto* x : e.destroys) call(end_of(f_, x), record(t) == x ? path : "");
            for (const auto* g : e.calls) call(f_.id(g), "");
            if (e.indirect) call(any_function, "");
            if (e.cleans_up) call(any_cleanup, "");
            if (e.overridden) call(any_override, "");
        };
        for (const auto* x : r->fields()) part(x->getType(), std::string("P0") + member + x->getNameAsString());
        for (const auto& b : r->bases()) part(b.getType(), "P0");
        return true;
    }
    // An initialiser that is not part of a function.
    void initialiser(const Decl* d, Expr* e, QualType t, const std::string& id) {
        if (!e || e->isValueDependent() || e->isTypeDependent() || !done_.insert(f_.text(id)).second) return;
        auto& to = f_.out.functions[f_.text(id)];
        to.name = f_.text("the initialiser of " + (isa<NamedDecl>(d) ? cast<NamedDecl>(d)->getNameAsString() : ""));
        reader r(w_, d, nullptr, e, id, to);
        r.makes = t;
        r.run();
    }
    bool VisitVarDecl(VarDecl* v) {
        if (v->getDeclContext()->isDependentContext() || v->isInvalidDecl() || v->getType()->isDependentType()) return true;
        if (!v->isImplicit()) declared(f_.key(v), v->getNameAsString(), v->getType(), v);
        if (const auto* p = dyn_cast<ParmVarDecl>(v)) {
            if (p->hasDefaultArg() && !p->hasUninstantiatedDefaultArg() && !p->hasUnparsedDefaultArg()) initialiser(p, v->getInit(), p->getType(), start_of(f_, p));
        } else if (!v->isLocalVarDecl() && v->hasInit()) {
            const auto k = f_.key(v);
            initialiser(v, v->getInit(), v->getType(), k);
            auto& to = f_.out.functions[f_.text(k)];
            if (!to.returned.empty()) to.escapes.push_back({to.returned, f_.text("the variable " + v->getNameAsString()), f_.where(v->getLocation())});
            to.returned.clear();
        }
        return true;
    }
    bool VisitFieldDecl(FieldDecl* v) {
        if (v->getParent()->isDependentContext() || v->getType()->isDependentType()) return true;
        declared("f:" + f_.id(v), v->getQualifiedNameAsString(), v->getType(), v);
        if (v->hasInClassInitializer() && v->getInClassInitializer()) {
            initialiser(v, v->getInClassInitializer(), v->getType(), start_of(f_, v));
            if ((v->getType()->isPointerType() || v->getType()->isReferenceType()) && f_.container_in(v->getType())) f_.out.names.emplace_back(f_.text("f:" + f_.id(v)), place{f_.text("t:" + f_.canon(f_.container_in(v->getType()))), 0});
        }
        return true;
    }
    void declared(const std::string& key, const std::string& name, QualType t, const DeclaratorDecl* d) {
        if (t->isReferenceType() || t->isPointerType() || f_.foreign(d)) return;
        const auto* c = f_.container_in(t);
        if (c) {
            describe(key, name, t, d);
            if (!f_.container(record(t))) made_by(key, t, 0); // A class of the program that derives from one.
        }
        if (!c && f_.mentions_container(t)) inner(key + "[]", name + "[]", t, d, 0);
        if (const auto* args = template_args(c)) // map<K, set<...>>
            for (const auto& a : args->asArray()) if (a.getKind() == TemplateArgument::Type && f_.mentions_container(a.getAsType())) return inner(key + "[]", name + "[]", a.getAsType(), d, 0);
    }
    void describe(const std::string& key, const std::string& name, QualType t, const DeclaratorDecl* d) {
        const sym k = f_.text(key);
        f_.describe({k, 0}, name, t, d->getLocation(), true);
        f_.out.places[k].external = key.starts_with("g:") && d->isExternallyVisible();
        const auto* c = f_.container_in(t);
        if (const auto why = order_.other_than_keys(c); !why.empty()) f_.out.doubts.emplace_back(k, f_.text(why), f_.where(d->getLocation()));
        const auto* args = template_args(c);
        for (unsigned i = 0; args && i < args->size() && i < 2; ++i) if (args->get(i).getKind() == TemplateArgument::Type) made_by(key, args->get(i).getAsType(), 0);
    }
    // The constructors that run when an element is made. If one of them gives away
    // `this`, that is a pointer to the element.
    void made_by(const std::string& key, QualType t, int depth) {
        while (t->isArrayType()) t = QualType(t->getArrayElementTypeNoTypeQual(), 0);
        const auto* r = record(t);
        if (!r || depth > 6 || !r->hasDefinition()) return;
        const auto part = [&](QualType a) { made_by(key, a, depth + 1); return false; };
        if (f_.foreign(r)) {
            if (r->getIdentifier() && in(r->getName(), {"pair", "tuple", "optional", "variant", "array"})) file::any_type_arg(r, part);
            return;
        }
        for (const auto* c : r->ctors()) if (!c->isImplicit() && !c->isDeleted()) f_.out.makes.emplace(f_.text(key), f_.text(f_.id(c)));
        for (const auto* x : r->decls()) if (const auto* f = dyn_cast<FunctionTemplateDecl>(x)) for (const auto* i : f->specializations()) if (isa<CXXConstructorDecl>(i)) f_.out.makes.emplace(f_.text(key), f_.text(f_.id(i)));
        // long* p = &v;
        for (const auto* x : r->fields()) if (const Expr* i = x->hasInClassInitializer() ? x->getInClassInitializer() : nullptr; i && names_this(i) && (f_.carries(x->getType()) || calls(i)))
            f_.out.doubts.emplace_back(f_.text(key), f_.text("has elements that may keep their own address, in " + x->getQualifiedNameAsString()), f_.where(x->getLocation()));
        file::parts(r, part);
    }
    static bool names_this(const Stmt* e) { return e && (isa<CXXThisExpr>(e) || llvm::any_of(e->children(), names_this)); }
    static bool calls(const Stmt* e) { return e && (isa<CallExpr, CXXConstructExpr>(e) || llvm::any_of(e->children(), calls)); }
    // vector<map<...>> v: the maps inside are one entry, v[].
    void inner(const std::string& key, const std::string& name, QualType t, const DeclaratorDecl* d, int depth) {
        while (t->isArrayType()) t = QualType(t->getArrayElementTypeNoTypeQual(), 0);
        if (t->isPointerType() || t->isReferenceType() || file::iterator_like(record(t))) return; // Declared elsewhere.
        if (f_.container_in(t)) return describe(key, name, t, d);
        const auto* r = record(t);
        if (r && (file::in_ranges(r) || (r->getIdentifier() && in(r->getName(), {"reference_wrapper", "span", "weak_ptr", "function"})))) return;
        if (const auto* args = template_args(r); args && depth < 4)
            for (const auto& a : args->asArray()) {
                if (a.getKind() == TemplateArgument::Type && f_.mentions_container(a.getAsType())) return inner(key, name, a.getAsType(), d, depth + 1);
                if (a.getKind() == TemplateArgument::Pack) for (const auto& b : a.pack_elements()) if (b.getKind() == TemplateArgument::Type && f_.mentions_container(b.getAsType())) return inner(key, name, b.getAsType(), d, depth + 1);
            }
    }
};

class action : public ASTFrontendAction {
    facts& out_;
    const options& opts_;
    struct consumer : ASTConsumer {
        facts& out;
        const options& opts;
        consumer(facts& o, const options& p) : out(o), opts(p) {}
        void HandleTranslationUnit(ASTContext& a) override {
            file f(a, out, opts);
            visitor(f).TraverseDecl(a.getTranslationUnitDecl());
            collect_types(f);
        }
    };

public:
    action(facts& out, const options& opts) : out_(out), opts_(opts) {}
    std::unique_ptr<ASTConsumer> CreateASTConsumer(CompilerInstance&, llvm::StringRef) override { return std::make_unique<consumer>(out_, opts_); }
};

struct factory : tooling::FrontendActionFactory {
    facts& out;
    const options& opts;
    factory(facts& o, const options& p) : out(o), opts(p) {}
    std::unique_ptr<FrontendAction> create() override { return std::make_unique<action>(out, opts); }
};

} // namespace

std::unique_ptr<tooling::FrontendActionFactory> collector(facts& out, const options& opts) { return std::make_unique<factory>(out, opts); }
