// First pass: reads one source file and writes down, for each function, which
// variables and temporaries may point into which container, and which of them are
// still needed when a container may change.
#include "collect.hpp"

#include <clang/AST/ASTConsumer.h>
#include <clang/AST/ParentMap.h>
#include <clang/AST/RecursiveASTVisitor.h>
#include <clang/Analysis/Analyses/PostOrderCFGView.h>
#include <clang/Analysis/CFG.h>
#include <clang/Frontend/CompilerInstance.h>
#include <clang/Index/USRGeneration.h>
#include <clang/Tooling/Tooling.h>

#include <algorithm>
#include <deque>
#include <optional>
#include <set>

using namespace clang;

namespace {

bool in(llvm::StringRef name, std::initializer_list<llvm::StringRef> list) { return llvm::is_contained(list, name); }

void add(loans& to, const loans& from) {
    if (from.empty()) return;
    loans both;
    std::set_union(to.begin(), to.end(), from.begin(), from.end(), std::back_inserter(both));
    to = std::move(both);
}

const CXXRecordDecl* record(QualType t) {
    if (t.isNull()) return nullptr;
    t = t.getNonReferenceType();
    const CXXRecordDecl* r = t->getAsCXXRecordDecl();
    return r && r->hasDefinition() ? r->getDefinition() : r;
}
const TemplateArgumentList* template_args(const CXXRecordDecl* r) {
    const auto* s = dyn_cast_or_null<ClassTemplateSpecializationDecl>(r);
    return s ? &s->getTemplateArgs() : nullptr;
}
QualType type_arg(const CXXRecordDecl* r, unsigned i) {
    const auto* a = template_args(r);
    return a && a->size() > i && a->get(i).getKind() == TemplateArgument::Type ? a->get(i).getAsType() : QualType();
}
std::string usr(const Decl* d) {
    llvm::SmallString<128> s;
    if (index::generateUSRForDecl(d->getCanonicalDecl(), s)) {
        s = "?";
        s += std::to_string(d->getLocation().getRawEncoding());
    }
    return s.str().str();
}

// Everything that depends on the file being read, but not on the function.
struct file {
    ASTContext& ast;
    facts& out;
    const options& opts;
    const SourceManager& sm = ast.getSourceManager();
    PrintingPolicy policy = ast.getPrintingPolicy();
    llvm::DenseMap<const CXXRecordDecl*, std::optional<family>> families;
    llvm::DenseMap<const Type*, bool> carrying;

    file(ASTContext& a, facts& o, const options& p) : ast(a), out(o), opts(p) {
        policy.SuppressInlineNamespace = true;
        policy.SuppressDefaultTemplateArgs = true;
        policy.SuppressTagKeyword = true;
    }

    sym text(const std::string& s) { return out.text(s); }
    sym where(SourceLocation l) {
        const PresumedLoc p = sm.getPresumedLoc(sm.getExpansionLoc(l));
        if (p.isInvalid()) return 0;
        llvm::SmallString<256> path(p.getFilename());
        sm.getFileManager().makeAbsolutePath(path);
        llvm::sys::path::remove_dots(path, true);
        llvm::StringRef name = path;
        if (!opts.root.empty() && name.starts_with(opts.root)) name = name.drop_front(opts.root.size());
        return text((name + ":" + std::to_string(p.getLine()) + ":" + std::to_string(p.getColumn())).str());
    }
    // Not part of the program: the standard library and other system headers.
    bool foreign(const Decl* d) const { return d->getLocation().isInvalid() || sm.isInSystemHeader(sm.getExpansionLoc(d->getLocation())); }

    // ---------------------------------------------------------------- types

    std::optional<family> container(const CXXRecordDecl* r) {
        if (!r || !isa<ClassTemplateSpecializationDecl>(r)) return {};
        const auto [it, added] = families.try_emplace(r);
        if (!added) return it->second;
        const llvm::StringRef n = r->getName();
        std::optional<family> f;
        if (in(n, {"set", "multiset"})) f = family::ordered_set;
        else if (in(n, {"map", "multimap"})) f = family::ordered_map;
        else if (in(n, {"unordered_set", "unordered_multiset"})) f = family::unordered_set;
        else if (in(n, {"unordered_map", "unordered_multimap"})) f = family::unordered_map;
        if (f && !r->isInStdNamespace() && !llvm::is_contained(opts.also, r->getQualifiedNameAsString())) f = {};
        return families[r] = f;
    }
    // The container that a class is or derives from.
    const CXXRecordDecl* container_in(const CXXRecordDecl* r) {
        if (!r) return nullptr;
        if (container(r)) return r;
        if (r->hasDefinition()) for (const auto& b : r->bases()) if (const auto* c = container_in(record(b.getType()))) return c;
        return nullptr;
    }
    const CXXRecordDecl* container_in(QualType t) {
        if (t.isNull()) return nullptr;
        t = t.getNonReferenceType();
        if (t->isPointerType()) t = t->getPointeeType();
        return container_in(record(t));
    }
    bool mentions_container(QualType t, int depth = 0) {
        if (t.isNull() || depth > 4) return false;
        t = t.getNonReferenceType();
        while (t->isPointerType() || t->isArrayType()) t = t->isPointerType() ? t->getPointeeType() : QualType(t->getArrayElementTypeNoTypeQual(), 0);
        const auto* r = record(t);
        if (container_in(r)) return true;
        if (const auto* args = template_args(r))
            for (const auto& a : args->asArray())
                if (a.getKind() == TemplateArgument::Type && mentions_container(a.getAsType(), depth + 1)) return true;
        return false;
    }
    static bool iterator_like(const CXXRecordDecl* r) {
        if (!r || !r->getIdentifier()) return false;
        const auto n = r->getName();
        return n.contains("iterator") && !in(n, {"istream_iterator", "ostream_iterator", "istreambuf_iterator", "ostreambuf_iterator"});
    }
    // Whether a value of this type can point to an element of a container.
    bool carries(QualType t, int depth = 0) {
        if (t.isNull()) return false;
        if (t->isReferenceType()) return true;
        t = t.getCanonicalType().getUnqualifiedType();
        if (t->isPointerType()) return !t->getPointeeType()->isFunctionType();
        if (t->isArrayType()) return carries(QualType(t->getArrayElementTypeNoTypeQual(), 0), depth);
        const auto* r = record(t);
        if (!r || depth > 5) return false;
        if (const auto it = carrying.find(t.getTypePtr()); it != carrying.end()) return it->second;
        carrying[t.getTypePtr()] = false;
        bool yes = r->isLambda();
        if (!yes && foreign(r)) {
            yes = iterator_like(r) || (r->getIdentifier() && in(r->getName(), {"reference_wrapper", "span", "basic_string_view", "initializer_list", "function"}));
            if (const auto* args = template_args(r); args && !yes)
                for (const auto& a : args->asArray()) {
                    if (a.getKind() == TemplateArgument::Type) yes |= carries(a.getAsType(), depth + 1);
                    if (a.getKind() == TemplateArgument::Pack)
                        for (const auto& b : a.pack_elements()) yes |= b.getKind() == TemplateArgument::Type && carries(b.getAsType(), depth + 1);
                }
        } else if (!yes && r->hasDefinition()) {
            for (const auto* f : r->fields()) yes |= carries(f->getType(), depth + 1);
            for (const auto& b : r->bases()) yes |= carries(b.getType(), depth + 1);
        }
        return carrying[t.getTypePtr()] = yes;
    }
    // What the fast types return when an iterator of this type is dereferenced.
    enum class followed { other, reference, references_to_parts, copy };
    followed following(QualType t) {
        const auto* r = record(t);
        if (!iterator_like(r)) return followed::other;
        const auto n = r->getName();
        const bool hashed = n.contains("Node") || n.contains("hash"), tree = n.contains("tree") || n.contains("map_");
        if (!hashed && !tree) return followed::other;
        if (hashed) return followed::copy;
        const auto* e = record(type_arg(r, 0));
        if (n.contains("map_") || (e && e->getIdentifier() && e->getName() == "pair" && type_arg(e, 0).isConstQualified())) return followed::references_to_parts;
        return remembered(type_arg(r, 0)) ? followed::copy : followed::reference;
    }
    // As detail::bminus::lazy_iterator::remembers. std::pair counts, although its assignment is not trivial.
    bool remembered(QualType key) {
        if (key.isNull() || key->isIncompleteType() || ast.getTypeSize(key) > 128) return false;
        const auto* r = key->getAsCXXRecordDecl();
        if (!r) return key->isScalarType();
        return r->hasTrivialCopyConstructor() && !r->hasNonTrivialCopyConstructor() && r->hasTrivialDestructor() && r->hasDefaultConstructor() && (r->hasSimpleCopyAssignment() ||
                (r->hasUserDeclaredCopyAssignment() && llvm::any_of(r->methods(), [](const CXXMethodDecl* m) { return m->isCopyAssignmentOperator() && !m->isDeleted(); })));
    }

    // ----------------------------------------------------------- containers

    void describe(place p, const std::string& name, QualType t, SourceLocation l, bool declared) {
        const auto* c = container_in(t);
        if (!c) return;
        auto& i = out.places[p.key];
        if (i.declared || (i.name && !declared)) return; // The declaration describes it best.
        i.declared = declared;
        i.name = text(name);
        i.type = text(t.getNonReferenceType().getUnqualifiedType().getAsString(policy));
        i.loc = where(l);
        i.kind = *container(c);
        i.multi = c->getName().contains("multi");
        i.remembers = remembered(type_arg(c, 0));
    }
    std::string function_key(const DeclContext* c) {
        while (c && !isa<FunctionDecl>(c)) c = c->getParent();
        return c ? usr(cast<FunctionDecl>(c)) : "";
    }
    std::string key(const VarDecl* v) {
        if (const auto* p = dyn_cast<ParmVarDecl>(v); p && (v->getType()->isReferenceType() || v->getType()->isPointerType()))
            return "p:" + std::to_string(p->getFunctionScopeIndex() + 1) + ":" + function_key(v->getDeclContext());
        if (!v->isLocalVarDeclOrParm()) return "g:" + usr(v);
        return (v->hasLocalStorage() ? "v:" : "g:") + function_key(v->getDeclContext()) + "#" + v->getNameAsString() + "@" + text_of(v->getLocation());
    }
    std::string text_of(SourceLocation l) { return out.text[where(l)]; }
};

// ------------------------------------------------------------- one function

class reader {
    using vars = std::set<const void*>;
    using state = std::map<const void*, loans>;

    file& f_;
    const FunctionDecl* fn_;
    std::string id_;
    function& to_;
    ParentMap parents_;
    std::map<loan, int> numbers_;
    std::map<const Expr*, int> sites_;
    std::set<const VarDecl*> captured_;
    bool writing_ = false;
    static constexpr char this_ = 0;

public:
    reader(file& f, const FunctionDecl* fn, function& to) : f_(f), fn_(fn), id_(usr(fn)), to_(to), parents_(fn->getBody()) {
        if (const auto* c = dyn_cast<CXXConstructorDecl>(fn)) for (const auto* i : c->inits()) if (i->getInit()) parents_.addStmt(i->getInit());
    }

    void run() {
        CFG::BuildOptions o;
        o.setAllAlwaysAdd();
        o.AddInitializers = true;
        const auto cfg = CFG::buildCFG(fn_, fn_->getBody(), &f_.ast, o);
        if (!cfg) return f_.out.unread.push_back(to_.name);
        for (const auto* b : *cfg) for (const auto& e : *b) if (const auto s = e.getAs<CFGStmt>())
            if (const auto* l = dyn_cast<LambdaExpr>(s->getStmt())) for (const auto& c : l->captures()) if (c.capturesVariable()) if (const auto* v = dyn_cast<VarDecl>(c.getCapturedVar())) captured_.insert(v);

        std::map<const CFGBlock*, state> before;
        state& start = before[&cfg->getEntry()];
        if (method()) start[&this_] = {number({.from = loan::parameter, .index = 0})};
        for (const auto* p : fn_->parameters()) if (f_.carries(p->getType())) {
            const int i = static_cast<int>(p->getFunctionScopeIndex()) + 1;
            start[p] = {number({.from = loan::parameter, .index = i})};
            if (p->getType()->isReferenceType() && f_.carries(p->getType()->getPointeeType())) add(start[p], {number({.from = loan::parameter, .index = i, .within = true, .stored = true})});
        }

        for (const auto* b : *cfg) for (const auto& e : *b) if (const auto c = e.getAs<CFGStmt>()) if (const auto* d = dyn_cast<DeclRefExpr>(c->getStmt()))
            if (const auto* v = dyn_cast<VarDecl>(d->getDecl()); v && !mine(v) && v->hasLocalStorage() && f_.carries(v->getType())) start[v] = of_variable(v, {});

        // Forwards: what each variable may point to.
        const PostOrderCFGView view(cfg.get());
        const std::vector<const CFGBlock*> order(view.begin(), view.end()); // Each block after those before it, except in loops.
        for (bool again = true; again;) {
            again = false;
            for (const auto* b : order) {
                state s = before[b];
                for (const auto& e : *b) step(e, s);
                for (const auto& n : b->succs()) {
                    if (!n) continue;
                    auto& into = before[n];
                    for (const auto& [v, l] : s) {
                        auto& old = into[v];
                        const auto size = old.size();
                        add(old, l);
                        again |= old.size() != size;
                    }
                }
            }
        }
        // Backwards: which variables are still needed.
        std::map<const CFGBlock*, vars> needed;
        const auto at_end = [&](const CFGBlock* b) {
            vars v;
            for (const auto& n : b->succs()) if (n) if (const auto it = needed.find(n); it != needed.end()) v.insert(it->second.begin(), it->second.end());
            return v;
        };
        for (bool again = true; again;) {
            again = false;
            for (const auto* b : llvm::reverse(order)) {
                vars v = at_end(b);
                for (const auto& e : llvm::reverse(*b)) unstep(e, v);
                auto& old = needed[b];
                if (old != v) old = std::move(v), again = true;
            }
        }
        // Forwards once more, to write down what is needed at each change and call.
        writing_ = true;
        for (const auto* b : order) {
            std::vector<vars> after(b->size());
            vars v = at_end(b);
            for (std::size_t i = b->size(); i-- > 0;) {
                after[i] = v;
                unstep((*b)[static_cast<unsigned>(i)], v);
            }
            state s = before[b];
            for (std::size_t i = 0; i < b->size(); ++i) {
                const auto& e = (*b)[static_cast<unsigned>(i)];
                if (const auto c = e.getAs<CFGStmt>()) if (const auto* x = dyn_cast<Expr>(c->getStmt())) note(x, s, after[i], b, i);
                step(e, s);
            }
        }
    }

private:
    bool method() const { const auto* m = dyn_cast<CXXMethodDecl>(fn_); return m && m->isInstance() && !m->getParent()->isLambda(); }
    bool mine(const VarDecl* v) const { return v->getDeclContext() == fn_; }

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
    loans call_result(const Expr* e) { return {number({.from = loan::call, .index = site(e)})}; }
    int site(const Expr* e) {
        const auto [it, added] = sites_.try_emplace(e, static_cast<int>(to_.calls.size()));
        if (added) to_.calls.emplace_back();
        return it->second;
    }

    // ----------------------------------------------------------- containers

    static const Expr* bare(const Expr* e) { return e->IgnoreParenImpCasts(); }

    // Names of objects, to tell a.m from b.m. See facts.hpp.
    std::string object(const Expr* e, int depth = 0) {
        e = e->IgnoreParenCasts();
        if (const auto* c = dyn_cast<ExprWithCleanups>(e)) e = c->getSubExpr()->IgnoreParenCasts();
        if (depth > 6) return "";
        if (isa<CXXThisExpr>(e)) return method() ? "P0" : "Lthis";
        if (const auto* u = dyn_cast<UnaryOperator>(e); u && (u->getOpcode() == UO_Deref || u->getOpcode() == UO_AddrOf)) return object(u->getSubExpr(), depth + 1);
        if (const auto* m = dyn_cast<MemberExpr>(e); m && isa<FieldDecl>(m->getMemberDecl())) {
            const auto b = object(m->getBase(), depth + 1);
            return b.empty() ? b : b + "." + m->getMemberDecl()->getNameAsString();
        }
        if (const auto* d = dyn_cast<DeclRefExpr>(e)) if (const auto* v = dyn_cast<VarDecl>(d->getDecl())) {
            if (const auto* p = dyn_cast<ParmVarDecl>(v); p && mine(v)) return "P" + std::to_string(p->getFunctionScopeIndex() + 1);
            if (v->getType()->isReferenceType()) return v->getInit() && !v->isCXXForRangeDecl() ? object(v->getInit(), depth + 1) : "L" + f_.key(v);
            return "L" + f_.key(v);
        }
        return "";
    }

    using places = std::vector<place>;
    place make(const std::string& key, const std::string& object = "") { return {f_.text(key), f_.text(object)}; }

    // A container inside something else: an element of a vector, a pair's half.
    places inside(const Expr* base, QualType t, SourceLocation l) {
        places r = root(base);
        if (r.empty()) r = {make("t:" + t.getNonReferenceType().getCanonicalType().getUnqualifiedType().getAsString(f_.policy))};
        for (auto& p : r) {
            const std::string k = f_.out.text[p.key];
            if (k.starts_with("t:") || k.ends_with("[]")) continue;
            p = make(k + "[]");
            f_.describe(p, name(base) + "[]", t, l, false);
        }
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
    // What an expression reaches into: the variable or member it starts from.
    places root(const Expr* e, int depth = 0) {
        if (depth > 8) return {};
        e = e->IgnoreParenCasts();
        if (const auto* c = dyn_cast<FullExpr>(e)) return root(c->getSubExpr(), depth + 1);
        if (const auto* m = dyn_cast<MaterializeTemporaryExpr>(e)) return root(m->getSubExpr(), depth + 1);
        if (const auto* c = dyn_cast<CXXConstructExpr>(e)) return c->getNumArgs() ? root(c->getArg(0), depth + 1) : places{};
        if (const auto* d = dyn_cast<DeclRefExpr>(e)) {
            const VarDecl* v = dyn_cast<VarDecl>(d->getDecl());
            if (const auto* b = dyn_cast<BindingDecl>(d->getDecl())) v = dyn_cast<VarDecl>(b->getDecomposedDecl());
            if (!v) return {};
            const bool view = v->getType()->isReferenceType() || v->getType()->isPointerType() || file::iterator_like(record(v->getType())) || isa<DecompositionDecl>(v);
            if (view && v->getInit() && !isa<ParmVarDecl>(v)) return root(v->getInit(), depth + 1);
            return {make(f_.key(v), "L" + f_.key(v))};
        }
        if (const auto* m = dyn_cast<MemberExpr>(e)) {
            const auto* f = dyn_cast<FieldDecl>(m->getMemberDecl());
            if (f && !f_.foreign(f)) return {make("f:" + usr(f), object(m->getBase()))};
            return f ? root(m->getBase(), depth + 1) : places{};
        }
        if (const auto* u = dyn_cast<UnaryOperator>(e)) return root(u->getSubExpr(), depth + 1);
        if (const auto* a = dyn_cast<ArraySubscriptExpr>(e)) return root(a->getBase(), depth + 1);
        if (const auto* c = dyn_cast<CXXMemberCallExpr>(e)) {
            if (const auto* m = c->getMethodDecl(); m && !f_.foreign(m)) return {make("r:" + usr(m))};
            return root(c->getImplicitObjectArgument(), depth + 1);
        }
        if (const auto* c = dyn_cast<CallExpr>(e)) {
            const auto* d = c->getDirectCallee();
            if (d && !f_.foreign(d)) return {make("r:" + usr(d))};
            return c->getNumArgs() ? root(c->getArg(0), depth + 1) : places{};
        }
        return {};
    }
    // The containers that an expression of container (or pointer to container) type may be.
    places which(const Expr* e, int depth = 0) {
        if (depth > 8) return {};
        const QualType t = e->getType();
        e = e->IgnoreParenCasts();
        if (const auto* c = dyn_cast<FullExpr>(e)) return which(c->getSubExpr(), depth + 1);
        if (isa<MaterializeTemporaryExpr, CXXConstructExpr, CXXNewExpr, InitListExpr>(e)) return {}; // A new one.
        if (isa<CXXThisExpr>(e)) return {make("p:0:" + id_, "P0")};
        if (const auto* d = dyn_cast<DeclRefExpr>(e)) {
            const auto* v = dyn_cast<VarDecl>(d->getDecl());
            if (const auto* b = dyn_cast<BindingDecl>(d->getDecl())) return inside(d, t, b->getLocation());
            if (!v) return {};
            if (v->getType()->isReferenceType() && v->getInit() && !isa<ParmVarDecl>(v)) return which(v->getInit(), depth + 1);
            const auto k = f_.key(v);
            const place p = make(k, k.starts_with("p:") ? object(d) : "L" + k);
            f_.describe(p, v->getNameAsString(), v->getType(), v->getLocation(), false);
            return {p};
        }
        if (const auto* m = dyn_cast<MemberExpr>(e)) {
            if (const auto* v = dyn_cast<VarDecl>(m->getMemberDecl())) return {make(f_.key(v))};
            const auto* f = dyn_cast<FieldDecl>(m->getMemberDecl());
            if (!f) return {};
            if (f_.foreign(f)) return inside(m->getBase(), t, m->getExprLoc());
            const place p = make("f:" + usr(f), object(m->getBase()));
            f_.describe(p, f->getQualifiedNameAsString(), f->getType(), f->getLocation(), false);
            return {p};
        }
        if (const auto* u = dyn_cast<UnaryOperator>(e)) if (u->getOpcode() == UO_AddrOf || (u->getOpcode() == UO_Deref && u->getSubExpr()->getType()->isPointerType())) return which(u->getSubExpr(), depth + 1);
        if (const auto* c = dyn_cast<ConditionalOperator>(e)) {
            auto r = which(c->getTrueExpr(), depth + 1);
            const auto s = which(c->getFalseExpr(), depth + 1);
            r.insert(r.end(), s.begin(), s.end());
            return r;
        }
        if (const auto* b = dyn_cast<BinaryOperator>(e)) return which(b->getOpcode() == BO_Comma ? b->getRHS() : b->getLHS(), depth + 1);
        if (const auto* c = dyn_cast<CallExpr>(e)) {
            const auto* d = c->getDirectCallee();
            if (!d) return {make("t:" + t.getNonReferenceType().getCanonicalType().getUnqualifiedType().getAsString(f_.policy))};
            const QualType result = d->getReturnType();
            if (!result->isReferenceType() && !result->isPointerType() && !isa<CXXOperatorCallExpr>(c)) return {}; // Returned by value: a new one.
            if (!f_.foreign(d)) return {make("r:" + usr(d))};
            if (d->getIdentifier() && in(d->getName(), {"move", "forward", "as_const", "addressof", "exchange"})) return which(c->getArg(0), depth + 1);
            if (const auto* o = dyn_cast<CXXOperatorCallExpr>(c); o && o->getOperator() == OO_Equal) return which(o->getArg(0), depth + 1);
        }
        return inside(e, t, e->getExprLoc());
    }
    // x now refers to what e does.
    void name_for(const std::string& key, const Expr* e) {
        if (!writing_) return;
        for (const auto& p : which(e)) f_.out.names.emplace_back(f_.text(key), p);
    }

    // --------------------------------------------------------------- loans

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
    // Whether v names a temporary object that lives as long as v.
    static bool temporary(const VarDecl* v) { return !isa<ParmVarDecl>(v) && v->getInit() && isa<MaterializeTemporaryExpr>(v->getInit()->IgnoreParenImpCasts()->IgnoreImplicit()); }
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
        if (!mine(v) || captured_.count(v)) if (v->hasLocalStorage() && f_.carries(v->getType()))
            add(r, {number({.from = loan::captured, .variable = f_.text((mine(v) ? "in " : "out ") + f_.key(v))})});
        return r;
    }
    // What the object that e names points to, if it is a pointer, an iterator or holds some.
    loans content(const Expr* e, const state& s) {
        e = e->IgnoreParens();
        if (e->isPRValue()) return value(e, s);
        if (const auto* m = dyn_cast<MaterializeTemporaryExpr>(e->IgnoreImpCasts())) return value(m->getSubExpr(), s);
        if (const auto* c = dyn_cast<ConditionalOperator>(bare(e))) {
            auto r = content(c->getTrueExpr(), s);
            add(r, content(c->getFalseExpr(), s));
            return r;
        }
        if (const auto* c = dyn_cast<CallExpr>(bare(e))) { // std::move(it), ++it
            const auto* d = c->getDirectCallee();
            if (d && f_.foreign(d) && c->getNumArgs() && f_.carries(e->getType().getNonReferenceType())) {
                if (d->getIdentifier() && in(d->getName(), {"move", "forward", "as_const"})) return content(c->getArg(0), s);
                if (const auto* o = dyn_cast<CXXOperatorCallExpr>(c); o && in_list(o->getOperator(), {OO_PlusPlus, OO_MinusMinus, OO_PlusEqual, OO_MinusEqual})) return moved(content(c->getArg(0), s));
            }
        }
        if (const auto* v = holder(e)) {
            const auto l = of_variable(v, s);
            const bool other = v->getType()->isReferenceType() && !temporary(v);
            return other || in_element(e) ? stored(l) : l;
        }
        if (const auto* m = dyn_cast<MemberExpr>(bare(e)); m && !m->isArrow()) return content(m->getBase(), s); // s.insert(k).first
        return {};
    }
    static bool same(QualType a, QualType b) { return a.getNonReferenceType().getCanonicalType().getUnqualifiedType() == b.getNonReferenceType().getCanonicalType().getUnqualifiedType(); }

    // The elements that a name for an object may refer to, or lie in.
    loans location(const Expr* e, const state& s) {
        e = e->IgnoreParens();
        if (e->isPRValue()) return value(e, s);
        if (const auto* c = dyn_cast<CastExpr>(e)) return location(c->getSubExpr(), s);
        if (const auto* c = dyn_cast<FullExpr>(e)) return location(c->getSubExpr(), s);
        if (const auto* m = dyn_cast<MaterializeTemporaryExpr>(e)) return value(m->getSubExpr(), s);
        if (const auto* d = dyn_cast<DeclRefExpr>(e)) {
            const auto* v = dyn_cast<VarDecl>(d->getDecl());
            if (const auto* b = dyn_cast<BindingDecl>(d->getDecl())) v = dyn_cast<VarDecl>(b->getDecomposedDecl());
            if (!v) return {};
            return v->getType()->isReferenceType() || halves(v) ? itself(of_variable(v, s)) : loans{};
        }
        if (const auto* m = dyn_cast<MemberExpr>(e)) {
            const auto* f = dyn_cast<FieldDecl>(m->getMemberDecl());
            if (!f) return {};
            if (f->getType()->isReferenceType()) return content(m->getBase(), s);
            return m->isArrow() ? follow(value(m->getBase(), s)) : location(m->getBase(), s);
        }
        if (const auto* u = dyn_cast<UnaryOperator>(e)) return u->getOpcode() == UO_Deref ? follow(value(u->getSubExpr(), s)) : location(u->getSubExpr(), s);
        if (const auto* a = dyn_cast<ArraySubscriptExpr>(e)) return follow(value(a->getBase(), s));
        if (const auto* c = dyn_cast<ConditionalOperator>(e)) {
            auto r = location(c->getTrueExpr(), s);
            add(r, location(c->getFalseExpr(), s));
            return r;
        }
        if (const auto* b = dyn_cast<BinaryOperator>(e)) return location(b->getOpcode() == BO_Comma ? b->getRHS() : b->getLHS(), s);
        if (const auto* c = dyn_cast<CallExpr>(e)) return result(c, s);
        return {};
    }
    // What a value (not a name) points to.
    loans value(const Expr* e, const state& s) {
        e = e->IgnoreParens();
        if (!e->isPRValue()) return location(e, s);
        if (const auto* c = dyn_cast<CastExpr>(e)) {
            const auto* x = c->getSubExpr();
            if (c->getCastKind() == CK_LValueToRValue) return f_.carries(e->getType()) ? content(x, s) : loans{};
            if (c->getCastKind() == CK_ArrayToPointerDecay) return location(x, s);
            return value(x, s);
        }
        if (const auto* c = dyn_cast<FullExpr>(e)) return value(c->getSubExpr(), s);
        if (const auto* c = dyn_cast<CXXBindTemporaryExpr>(e)) return value(c->getSubExpr(), s);
        if (const auto* u = dyn_cast<UnaryOperator>(e)) {
            if (u->getOpcode() == UO_AddrOf) return location(u->getSubExpr(), s);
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
            for (const auto& c : l->captures()) if (c.capturesVariable()) if (const auto* v = dyn_cast<VarDecl>(c.getCapturedVar())) {
                if (const auto it = s.find(v); it != s.end()) add(r, it->second);
                if (v->isInitCapture() && v->getInit()) add(r, value(v->getInit(), s));
            }
            return r;
        }
        if (const auto* n = dyn_cast<CXXNewExpr>(e)) return n->getConstructExpr() ? value(n->getConstructExpr(), s) : n->getInitializer() ? value(n->getInitializer(), s) : loans{};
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
            if (!f_.carries(e->getType()) || !c->getNumArgs()) return {};
            if (d->isCopyOrMoveConstructor()) return content(c->getArg(0), s);
            if (!f_.foreign(d)) return call_result(c);
            loans r;
            for (const auto* a : c->arguments()) {
                add(r, value_or_content(a, s));
                if (views(e->getType())) add(r, itself(location(a, s)));
            }
            return r;
        }
        if (const auto* c = dyn_cast<CallExpr>(e)) return f_.carries(e->getType()) ? result(c, s) : loans{};
        return {};
    }
    loans value_or_content(const Expr* e, const state& s) { return e->isPRValue() ? value(e, s) : content(e, s); }
    // Library types that keep a reference to what they are made from.
    static bool views(QualType t, int depth = 0) {
        const auto* r = record(t);
        if (!r || depth > 3) return false;
        if (r->getIdentifier() && in(r->getName(), {"reference_wrapper", "span", "basic_string_view"})) return true;
        if (const auto* args = template_args(r))
            for (const auto& a : args->asArray()) {
                if (a.getKind() == TemplateArgument::Type && (a.getAsType()->isReferenceType() || views(a.getAsType(), depth + 1))) return true;
                if (a.getKind() == TemplateArgument::Pack)
                    for (const auto& b : a.pack_elements()) if (b.getKind() == TemplateArgument::Type && b.getAsType()->isReferenceType()) return true;
            }
        return false;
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

    loans result(const CallExpr* c, const state& s) {
        const auto* d = c->getDirectCallee();
        const QualType t = c->getType();
        const bool names = !c->isPRValue(); // Returns a reference.
        if (!d) return {};
        const Expr* me = self(c);
        if (const auto* m = container_method(c)) {
            const auto n = spelled(m);
            if (n == "operator=" || n == "swap") return {};
            const auto inside = f_.carries(record_type(m)) ? within(value_or_content(me, s)) : loans{}; // Pointers kept in the container.
            const auto with = [&](loans l) { add(l, inside); return l; };
            if (names) return with(elements(which(me), false, false, n, c->getExprLoc()));
            if (file::iterator_like(record(t)) || t->isRecordType()) {
                if (in(n, {"key_comp", "value_comp", "hash_function", "key_eq", "get_allocator", "extract"})) return {};
                return with(elements(which(me), true, in(n, {"end", "cend"}), n, c->getExprLoc()));
            }
            return {};
        }
        if (!f_.foreign(d)) return names || f_.carries(t) ? call_result(c) : loans{};

        // The standard library, by what the types allow.
        const llvm::StringRef n = d->getIdentifier() ? d->getName() : "";
        if (n == "inserter") return {};
        if (!me && c->getNumArgs() == 1 && f_.container_in(c->getArg(0)->getType()) && in(n, {"begin", "cbegin", "rbegin", "crbegin", "end", "cend", "rend", "crend"}))
            return elements(which(c->getArg(0)), true, in(n, {"end", "cend"}), n.str(), c->getExprLoc());
        loans r;
        if (me) {
            const auto* owner = record(me->getType()->isPointerType() ? me->getType()->getPointeeType() : me->getType());
            if (isa<CXXConversionDecl>(d) || names || f_.carries(t)) {
                const auto op = d->getOverloadedOperator();
                const llvm::StringRef o = owner && owner->getIdentifier() ? owner->getName() : "";
                const bool heap = in(o, {"vector", "deque", "list", "forward_list", "set", "map", "multiset", "multimap", "unordered_set", "unordered_map",
                                         "unordered_multiset", "unordered_multimap", "unique_ptr", "shared_ptr", "weak_ptr", "queue", "stack", "priority_queue", "function"});
                const bool returns_self = names && same(t, me->getType());
                if (f_.carries(me->getType().getNonReferenceType())) {
                    const auto held = value_or_content(me, s);
                    r = op == OO_Arrow || (names && !returns_self) ? follow(held) : op == OO_None ? held : moved(held);
                }
                if (!heap && !file::iterator_like(owner)) add(r, of_self(me, s));
                else if (returns_self) add(r, location(me, s));
            }
            if (!file::iterator_like(owner)) return r;
        }
        for (const auto* a : c->arguments()) {
            if (a == me) continue;
            if (names) {
                if (same(a->getType(), t) || n == "get") add(r, location(a, s));
            } else if (f_.carries(t)) {
                const auto h = in(n, {"ref", "cref", "addressof", "tie", "forward_as_tuple"}) ? location(a, s) : value_or_content(a, s);
                add(r, in(n, {"prev", "next", "make_reverse_iterator"}) ? moved(h) : h);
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
            if (f && (f->getType()->isReferenceType() || f->getType()->isPointerType()) && f_.container_in(f->getType())) name_for("f:" + usr(f), c->getInit());
            if (writing_ && (!f || f_.carries(f->getType()))) add(to_.returned, f && f->getType()->isReferenceType() ? location(c->getInit(), s) : value_or_content(c->getInit(), s));
            return;
        }
        const auto st = e.getAs<CFGStmt>();
        if (!st) return;
        const Stmt* x = st->getStmt();
        if (const auto* d = dyn_cast<DeclStmt>(x)) {
            for (const auto* one : d->decls()) if (const auto* v = dyn_cast<VarDecl>(one)) declare(v, s);
        } else if (const auto* r = dyn_cast<ReturnStmt>(x)) {
            if (!writing_ || !r->getRetValue()) return;
            const QualType t = fn_->getReturnType();
            const auto l = t->isReferenceType() ? location(r->getRetValue(), s) : f_.carries(t) ? value_or_content(r->getRetValue(), s) : loans{};
            add(to_.returned, l);
            if (t->isReferenceType() || t->isPointerType()) {
                if (f_.container_in(t)) name_for("r:" + id_, r->getRetValue());
                copy_taken(l, r->getRetValue(), "returned");
            }
        } else if (const auto* b = dyn_cast<BinaryOperator>(x); b && b->getOpcode() == BO_Assign) {
            assign(b->getLHS(), b->getRHS(), s);
        } else if (const auto* o = dyn_cast<CXXOperatorCallExpr>(x); o && o->getOperator() == OO_Equal && o->getNumArgs() == 2) {
            const auto* c = o->getDirectCallee();
            if (c && (f_.foreign(c) || c->isImplicit() || c->isDefaulted())) assign(o->getArg(0), o->getArg(1), s);
        } else if (const auto* c = dyn_cast<CXXMemberCallExpr>(x)) {
            store_in(c->getMethodDecl(), c->getImplicitObjectArgument(), {c->getArgs(), c->getNumArgs()}, s);
        } else if (const auto* u = dyn_cast<UnaryOperator>(x); u && u->isIncrementDecrementOp()) {
            shift(u->getSubExpr(), s);
        } else if (const auto* o = dyn_cast<CXXOperatorCallExpr>(x); o && in_list(o->getOperator(), {OO_PlusPlus, OO_MinusMinus})) {
            shift(o->getArg(0), s);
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
            // The fast sets' iterators return small keys by value, so this is a copy there.
            const auto* it = dereferenced(v->getInit());
            if (it && f_.following(it->getType()) == file::followed::copy && !is_pair(t)) return;
            l = temporary(v) ? value_or_content(v->getInit(), s) : passed(v->getInit(), s);
            if (!v->isCXXForRangeDecl()) copy_taken(location(v->getInit(), s), v->getInit(), v->getNameAsString());
        } else if (halves(v)) l = follow(value_or_content(copied(v->getInit()), s));
        else {
            l = value_or_content(v->getInit(), s);
            if (t->isPointerType()) copy_taken(l, v->getInit(), v->getNameAsString());
        }
        if (!v->hasLocalStorage()) escaped(l, "the static variable " + v->getNameAsString(), v->getLocation());
        else s[v] = l;
        remember(v, l);
    }
    static bool is_pair(QualType t) { const auto* r = record(t); return r && r->getIdentifier() && r->getName() == "pair"; }
    void copy_taken(const loans& l, const Expr* e, const std::string& what) {
        if (!writing_ || l.empty()) return;
        const bool any = llvm::any_of(l, [&](int i) { return to_.table[static_cast<std::size_t>(i)].through_iterator; });
        if (any) to_.copies.push_back({l, f_.text(what), f_.where(e->getExprLoc())});
    }
    void remember(const VarDecl* v, const loans& l) {
        if (!writing_ || l.empty() || (mine(v) && !captured_.count(v))) return;
        f_.out.stored[f_.text((mine(v) ? "out " : "in ") + f_.key(v))].emplace_back(f_.text(id_), l);
    }
    void escaped(const loans& l, const std::string& where, SourceLocation at) {
        if (writing_ && !l.empty()) to_.escapes.push_back({l, f_.text(where), f_.where(at)});
    }
    void assign(const Expr* left, const Expr* right, state& s) {
        const QualType t = left->getType();
        if (f_.container_in(t) && t->isPointerType()) {
            const auto* x = bare(left);
            if (const auto* d = dyn_cast<DeclRefExpr>(x)) { if (const auto* v = dyn_cast<VarDecl>(d->getDecl())) name_for(f_.key(v), right); }
            else if (const auto* m = dyn_cast<MemberExpr>(x)) name_for("f:" + usr(m->getMemberDecl()), right);
        }
        if (!f_.carries(t)) return;
        store(left, value_or_content(right, s), s, true);
    }
    // Something is put into the object that e names.
    void store(const Expr* e, const loans& l, state& s, bool replace) {
        const auto* d = dyn_cast<DeclRefExpr>(bare(e));
        const auto* v = holder(e);
        if (v && !(isa<ParmVarDecl>(v) && v->getType()->isReferenceType())) {
            const bool whole = replace && d && d->getDecl() == v && mine(v);
            if (whole) s[v] = l;
            else add(s[v], l);
            remember(v, l);
            return;
        }
        // A constructor filling in its own object: whoever holds the object holds these.
        if (isa<CXXConstructorDecl>(fn_)) if (const auto* m = dyn_cast<MemberExpr>(bare(e)); m && isa<CXXThisExpr>(m->getBase()->IgnoreParenImpCasts())) {
            if (writing_) add(to_.returned, l);
            return;
        }
        escaped(l, name(e), e->getExprLoc());
    }
    // v.push_back(&m[k]) and the like.
    void store_in(const CXXMethodDecl* m, const Expr* object, llvm::ArrayRef<const Expr*> args, state& s) {
        if (!m || !f_.foreign(m) || m->isConst() || !object || object->getType()->isPointerType() || !f_.carries(object->getType().getNonReferenceType())) return;
        if (!m->getIdentifier() || !in(m->getName(), {"push_back", "emplace_back", "push_front", "emplace_front", "push", "emplace", "insert", "insert_or_assign", "try_emplace", "emplace_hint", "assign", "reset", "operator="})) return;
        loans l;
        for (const auto* a : args) if (f_.carries(a->getType().getNonReferenceType())) add(l, value_or_content(a, s));
        // Iterators only say where to insert, or what to copy.
        if (in(m->getName(), {"insert", "emplace_hint", "assign"}) && !args.empty() && file::iterator_like(record(args[0]->getType()))) {
            l.clear();
            if (args.size() == 2 && !file::iterator_like(record(args[1]->getType()))) l = value_or_content(args[1], s);
        }
        if (!l.empty()) store(object, l, s, false);
    }

    void unstep(const CFGElement& e, vars& v) {
        const auto st = e.getAs<CFGStmt>();
        if (!st) return;
        const Stmt* x = st->getStmt();
        if (const auto* d = dyn_cast<DeclStmt>(x)) {
            for (const auto* one : d->decls()) if (const auto* w = dyn_cast<VarDecl>(one)) v.erase(w);
        } else if (const auto* w = replaced(x)) v.erase(w);
        if (const auto* l = dyn_cast<LambdaExpr>(x)) for (const auto& c : l->captures()) if (c.capturesVariable()) v.insert(c.getCapturedVar());
        if (const auto* w = used(x)) v.insert(w);
    }
    // The variable that x gives a new value to, forgetting the old one.
    static const VarDecl* replaced(const Stmt* x) {
        const Expr* left = nullptr;
        if (const auto* b = dyn_cast<BinaryOperator>(x); b && b->getOpcode() == BO_Assign) left = b->getLHS();
        if (const auto* o = dyn_cast<CXXOperatorCallExpr>(x); o && o->getOperator() == OO_Equal) left = o->getArg(0);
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
                if (const auto* l = dyn_cast<LambdaExpr>(e->getStmt())) for (const auto& c : l->captures()) if (c.capturesVariable() && c.getCapturedVar() == v) return f_.where(l->getBeginLoc());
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
            const auto* v = dyn_cast<VarDecl>(d->getDecl());
            if (const auto* b = dyn_cast<BindingDecl>(d->getDecl())) v = dyn_cast<VarDecl>(b->getDecomposedDecl());
            if (v && used(d)) need(to, of_variable(v, s), v->getNameAsString(), f_.where(d->getLocation()));
        }
        for (const auto* c : x->children()) variables_in(c, s, to);
    }
    std::vector<live_loan> needed_at(const Expr* x, const state& s, const vars& after, const CFGBlock* b, std::size_t i) {
        std::vector<live_loan> r;
        // Parts of the same expression that are ready before x and read after it.
        const auto ready = [&](const Expr* e, bool unordered) {
            if (e == nullptr) return;
            const auto* it = dereferenced(e);
            if (it && f_.following(it->getType()) == file::followed::copy) return;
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
                if (m && !container_method(c)) {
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
            }
        }
        for (const auto& [v, l] : s) if (after.count(v)) {
            // The parts above did not see variables that are used again later.
            const sym use = first_use(v, b, i);
            need(r, l, v == &this_ ? "this" : static_cast<const VarDecl*>(v)->getNameAsString(), use);
        }
        return r;
    }

    // Writes down what x does to containers, and calls.
    void note(const Expr* x, const state& s, const vars& after, const CFGBlock* b, std::size_t i) {
        const auto changes = [&](const Expr* container, const std::string& how) {
            for (const auto& p : which(container)) to_.changes.push_back({p, f_.text(how), f_.where(x->getExprLoc()), needed_at(x, s, after, b, i)});
        };
        const FunctionDecl* d = nullptr;
        const Expr* me = nullptr;
        std::vector<const Expr*> args;
        if (const auto* c = dyn_cast<CallExpr>(x)) {
            d = c->getDirectCallee();
            me = self(c);
            for (const auto* a : c->arguments()) if (a != me || !isa<CXXOperatorCallExpr>(c)) args.push_back(a);
            if (const auto* m = container_method(c)) {
                const auto n = spelled(m);
                if (in(n, {"insert", "emplace", "emplace_hint", "try_emplace", "insert_or_assign", "insert_range", "operator[]", "erase", "extract", "merge", "swap", "reserve", "rehash"})) changes(me, n);
                if (in(n, {"merge", "swap"}) && !args.empty()) changes(args[0], n);
                if (in(n, {"extract", "merge"})) for (const auto& p : which(me)) f_.out.std_only.emplace_back(p, f_.text(n), f_.where(x->getExprLoc()));
                return;
            }
        } else if (const auto* c = dyn_cast<CXXConstructExpr>(x)) {
            d = c->getConstructor();
            for (const auto* a : c->arguments()) args.push_back(a);
        } else return;

        loans during; // Of the arguments of a library function that calls back.
        if (!d || f_.foreign(d)) {
            const llvm::StringRef n = d && d->getIdentifier() ? d->getName() : "";
            const bool plain = d && !isa<CXXConstructorDecl>(d);
            for (std::size_t k = 0; k < args.size(); ++k) {
                const QualType t = args[k]->getType();
                if (!f_.container_in(t) || t->isPointerType()) continue;
                const QualType p = d && k < d->getNumParams() ? d->getParamDecl(static_cast<unsigned>(k))->getType() : QualType();
                if (p.isNull() || !p->isReferenceType() || p->getPointeeType().isConstQualified()) continue;
                if (plain && !in(n, {"begin", "end", "rbegin", "rend", "cbegin", "cend", "size", "empty", "forward", "as_const", "addressof", "ref", "cref", "get", "tie", "make_pair", "make_tuple", "make_unique", "make_shared", "emplace_back", "push_back"}))
                    changes(args[k], "std::" + n.str());
            }
            for (const auto* a : args) add(during, value_or_content(a, s));
            for (const auto* a : args) if (const auto* l = lambda(a)) call_lambda(x, l, during, needed_at(x, s, after, b, i));
            return;
        }
        if (isa<CXXConstructorDecl>(d) && cast<CXXConstructorDecl>(d)->isCopyOrMoveConstructor() && d->isImplicit()) return;
        const int n = site(x);
        auto live = needed_at(x, s, after, b, i);
        std::vector<argument> list(1);
        if (me) list[0] = pass(me, me->getType(), s);
        for (std::size_t k = 0; k < args.size(); ++k) {
            const auto t = k < d->getNumParams() ? d->getParamDecl(static_cast<unsigned>(k))->getType() : args[k]->getType();
            list.push_back(pass(args[k], t, s));
            if (k < d->getNumParams() && (t->isReferenceType() || t->isPointerType()) && f_.container_in(t) && !d->hasBody() && !t->getPointeeType().isConstQualified())
                for (const auto& p : which(args[k])) f_.out.handed_out.emplace_back(p, f_.text(usr(d)), f_.where(args[k]->getExprLoc()));
        }
        auto& c = to_.calls[static_cast<std::size_t>(n)];
        c.callee = f_.text(usr(d));
        c.loc = f_.where(x->getExprLoc());
        c.args = std::move(list);
        c.live = live;
        c.listed = true;
        for (const auto* a : args) if (const auto* l = lambda(a)) call_lambda(x, l, {}, live); // This adds to calls, which may move c.
    }
    argument pass(const Expr* e, QualType param, const state& s) {
        argument a;
        if (f_.carries(param) || e->isGLValue()) a.held = passed(e, s);
        if (f_.container_in(param)) a.containers = param->isReferenceType() || param->isPointerType() || e->getType()->isPointerType() || e->isGLValue() ? which(e) : places{};
        else if (f_.mentions_container(param)) a.containers = root(e);
        a.object = f_.text(object(e));
        return a;
    }
    static const CXXMethodDecl* lambda(const Expr* e) {
        for (int i = 0; i < 6; ++i) {
            e = e->IgnoreParenCasts();
            if (const auto* m = dyn_cast<MaterializeTemporaryExpr>(e)) e = m->getSubExpr();
            else if (const auto* c = dyn_cast<FullExpr>(e)) e = c->getSubExpr();
            else if (const auto* t = dyn_cast<CXXBindTemporaryExpr>(e)) e = t->getSubExpr();
            else if (const auto* c = dyn_cast<CXXConstructExpr>(e); c && c->getNumArgs() == 1) e = c->getArg(0);
            else if (const auto* l = dyn_cast<LambdaExpr>(e)) return l->getCallOperator();
            else break;
        }
        const auto* r = record(e->getType());
        return r && r->isLambda() ? r->getLambdaCallOperator() : nullptr;
    }
    // A function that got a lambda may call it with what its other arguments point to.
    void call_lambda(const Expr* x, const CXXMethodDecl* l, const loans& during, std::vector<live_loan> live) {
        call_site c;
        c.loc = f_.where(x->getExprLoc());
        c.live = std::move(live);
        need(c.live, during, "", f_.where(x->getBeginLoc()));
        c.args.resize(1 + l->getNumParams());
        const auto out = follow(during);
        for (std::size_t k = 1; k < c.args.size(); ++k) {
            c.args[k].held = out;
            // The elements of other containers may be pointers themselves.
            for (const int i : out) if (!to_.table[static_cast<std::size_t>(i)].through_iterator) add(c.args[k].held, within({i}));
        }
        c.listed = true;
        // Every instance of a generic lambda.
        std::vector<const FunctionDecl*> bodies{l};
        if (const auto* t = l->getDescribedFunctionTemplate()) for (const auto* i : t->specializations()) bodies.push_back(i);
        for (const auto* i : bodies) {
            c.callee = f_.text(usr(i));
            to_.calls.push_back(c);
        }
    }
};

// ------------------------------------------------------------- whole files

class visitor : public RecursiveASTVisitor<visitor> {
    file& f_;
    std::set<sym> done_;

public:
    explicit visitor(file& f) : f_(f) {}
    bool shouldVisitTemplateInstantiations() const { return true; }
    bool shouldVisitImplicitCode() const { return false; }
    bool shouldVisitLambdaBody() const { return true; }

    bool TraverseDecl(Decl* d) {
        if (d && !isa<TranslationUnitDecl, NamespaceDecl, LinkageSpecDecl>(d) && f_.foreign(d)) return true;
        return RecursiveASTVisitor::TraverseDecl(d);
    }
    bool VisitLambdaExpr(LambdaExpr* l) {
        VisitFunctionDecl(l->getCallOperator());
        if (auto* t = l->getCallOperator()->getDescribedFunctionTemplate()) for (auto* i : t->specializations()) VisitFunctionDecl(i);
        return true;
    }
    bool VisitFunctionDecl(FunctionDecl* d) {
        if (!d->doesThisDeclarationHaveABody() || d->isDependentContext() || d->isInvalidDecl() || f_.foreign(d)) return true;
        const sym id = f_.text(usr(d));
        if (!done_.insert(id).second) return true;
        auto& to = f_.out.functions[id];
        to.name = f_.text(isa<CXXMethodDecl>(d) && cast<CXXMethodDecl>(d)->getParent()->isLambda() ? "a lambda" : d->getQualifiedNameAsString());
        if (const auto* m = dyn_cast<CXXMethodDecl>(d)) overrides(m, id);
        reader(f_, d, to).run();
        return true;
    }
    void overrides(const CXXMethodDecl* m, sym id) {
        for (const auto* o : m->overridden_methods()) {
            f_.out.overriders.emplace_back(f_.text(usr(o)), id);
            overrides(o, id);
        }
    }
    bool VisitVarDecl(VarDecl* v) {
        if (!v->getDeclContext()->isDependentContext() && !v->isInvalidDecl() && !v->isImplicit()) {
            const auto t = v->getType();
            if (!t->isDependentType()) declared(f_.key(v), v->getNameAsString(), t, v);
        }
        return true;
    }
    bool VisitFieldDecl(FieldDecl* v) {
        if (!v->getParent()->isDependentContext() && !v->getType()->isDependentType()) declared("f:" + usr(v), v->getQualifiedNameAsString(), v->getType(), v);
        return true;
    }
    void declared(const std::string& key, const std::string& name, QualType t, const DeclaratorDecl* d) {
        if (t->isReferenceType() || t->isPointerType() || f_.foreign(d)) return;
        const auto* c = f_.container_in(t);
        if (c) f_.describe({f_.text(key), 0}, name, t, d->getLocation(), true);
        if (!c && f_.mentions_container(t)) inner(key + "[]", name + "[]", t, d, 0);
        if (const auto* args = template_args(c)) // map<K, set<...>>
            for (const auto& a : args->asArray()) if (a.getKind() == TemplateArgument::Type && f_.mentions_container(a.getAsType())) return inner(key + "[]", name + "[]", a.getAsType(), d, 0);
    }
    // vector<map<...>> v: the maps inside are one entry, v[].
    void inner(const std::string& key, const std::string& name, QualType t, const DeclaratorDecl* d, int depth) {
        while (t->isArrayType()) t = QualType(t->getArrayElementTypeNoTypeQual(), 0);
        if (t->isPointerType() || t->isReferenceType() || file::iterator_like(record(t))) return; // Declared elsewhere.
        if (f_.container_in(t)) return f_.describe({f_.text(key), 0}, name, t, d->getLocation(), true);
        if (const auto* args = template_args(record(t)); args && depth < 4)
            for (const auto& a : args->asArray()) if (a.getKind() == TemplateArgument::Type && f_.mentions_container(a.getAsType())) return inner(key, name, a.getAsType(), d, depth + 1);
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
