#include "outside.hpp"

#include <clang/AST/RecursiveASTVisitor.h>

#include <deque>

namespace {

const FunctionDecl* body_of(const FunctionDecl* d) {
    const FunctionDecl* b = nullptr;
    return d->hasBody(b) ? b : nullptr;
}
llvm::StringRef class_of(const FunctionDecl* d) {
    const auto* m = dyn_cast<CXXMethodDecl>(d);
    return m && m->getParent()->getIdentifier() ? m->getParent()->getName() : "";
}
// Members of std::function, std::any and std::shared_ptr that call something only
// to copy or destroy what the object holds.
bool cleanup(const FunctionDecl* d) {
    const auto c = class_of(d);
    if (in(c, {"function", "move_only_function", "_Mofunc_base", "_Function_base", "any"})) return d->getOverloadedOperator() != OO_Call;
    return c.starts_with("__shared_") || c.starts_with("_Sp_") || c.starts_with("__weak_") || in(c, {"shared_ptr", "weak_ptr"});
}

// Whether a program can have its own version of the virtual functions of r. Classes
// such as _Sp_counted_base are only for the library, except for some with facets.
bool open(const CXXRecordDecl* r) {
    if (!r->hasDefinition() || !r->isPolymorphic() || r->isEffectivelyFinal() || !r->getIdentifier()) return false;
    const auto n = r->getName();
    return !n.starts_with("_") || n.starts_with("__codecvt") || n.starts_with("__ctype");
}

} // namespace

class outside::walker : public RecursiveASTVisitor<walker> {
    outside& o_;
    step& to_;
    const FunctionDecl* in_;
    std::set<const Expr*> callees_;
    std::set<const VarDecl*> tables_;

public:
    walker(outside& o, step& to, const FunctionDecl* in) : o_(o), to_(to), in_(in) {}
    bool shouldVisitImplicitCode() const { return true; }
    bool TraverseUnaryExprOrTypeTraitExpr(UnaryExprOrTypeTraitExpr*) { return true; }
    bool TraverseCXXNoexceptExpr(CXXNoexceptExpr*) { return true; }
    bool TraverseInitListExpr(InitListExpr* l) { return TraverseSynOrSemInitListExpr(converted(l)); }
    // As written, the body of a generic lambda does not say what it calls. Calls of
    // the lambda lead to a copy of it for their types, and that one does.
    bool TraverseLambdaExpr(LambdaExpr* l) {
        if (!l->isGenericLambda()) return RecursiveASTVisitor::TraverseLambdaExpr(l);
        for (auto* i : l->capture_inits()) if (i && !TraverseStmt(i)) return false;
        return true;
    }
    bool TraverseDecltypeTypeLoc(DecltypeTypeLoc) { return true; }

    void called(const FunctionDecl* d) {
        if (!o_.f_.foreign(d) && !d->isImplicit()) {
            to_.own.calls.insert(d);
            return;
        }
        to_.then.push_back(d);
    }
    void indirect() { (cleanup(in_) ? to_.own.cleans_up : to_.own.indirect) = true; }
    bool VisitCallExpr(CallExpr* c) {
        const auto* e = c->getCallee()->IgnoreParenImpCasts();
        callees_.insert(e);
        if (isa<CXXPseudoDestructorExpr>(e)) return true;
        const auto* d = c->getDirectCallee();
        if (!d) return indirect(), true;
        if (const auto* m = dyn_cast<CXXDestructorDecl>(d)) return o_.destroy(o_.f_.ast.getTypeDeclType(m->getParent()), to_), true;
        const auto* m = dyn_cast<CXXMethodDecl>(d);
        if (m && isa<CXXConversionDecl>(m) && m->getParent()->isGenericLambda()) indirect(); // To a function pointer.
        if (m && m->isInstance()) if (const auto* r = o_.f_.container(m->getParent()) ? m->getParent() : nullptr) {
            const auto n = m->getNameAsString();
            if (in(n, {"insert", "emplace", "emplace_hint", "try_emplace", "insert_or_assign", "insert_range", "operator[]", "erase", "extract", "merge", "reserve", "rehash"})) to_.own.changes.emplace(r, false);
            if (n == "swap" || (m->isMoveAssignmentOperator())) to_.own.changes.emplace(r, true);
        }
        if (m && m->isVirtual() && o_.f_.foreign(m) && !m->isPureVirtual()) called(d);
        else if (m && m->isVirtual() && o_.f_.foreign(m)) {
            if (cleanup(in_)) to_.own.cleans_up = true;
            else if (!m->getParent()->isInStdNamespace()) to_.own.indirect = true;
        } else called(d);
        if (m && m->isVirtual() && o_.f_.foreign(m) && open(m->getParent())) to_.own.overridden = true;
        return true;
    }
    bool VisitCXXConstructExpr(CXXConstructExpr* c) {
        const auto* d = c->getConstructor();
        const auto* r = d->getParent();
        if (d->isMoveConstructor() && o_.f_.container(r)) to_.own.changes.emplace(r, true);
        called(d);
        // Its virtual functions will be called by code that knows only the base class.
        if (o_.f_.foreign(r) && r->isPolymorphic() && template_args(r) && (o_.about_the_program(r) || (r->getIdentifier() && r->getName().contains("deleter"))))
            for (const auto* m : r->methods()) if (m->isVirtual() && body_of(m)) (cleanup(m) ? to_.own.cleanup : to_.own.later).insert(m);
        return true;
    }
    bool VisitCXXInheritedCtorInitExpr(CXXInheritedCtorInitExpr* c) { return called(c->getConstructor()), true; }
    bool VisitCXXDeleteExpr(CXXDeleteExpr* c) { return c->getDestroyedType().isNull() ? true : (o_.destroy(c->getDestroyedType(), to_), true); }
    bool VisitCXXBindTemporaryExpr(CXXBindTemporaryExpr* c) { return o_.destroy(c->getType(), to_), true; }
    bool VisitVarDecl(VarDecl* v) { return v->getType()->isReferenceType() || isa<ParmVarDecl>(v) ? true : (o_.destroy(v->getType(), to_), true); }
    bool VisitDeclRefExpr(DeclRefExpr* e) {
        // A table of functions, such as that of std::visit.
        if (const auto* v = dyn_cast<VarDecl>(e->getDecl()); v && v->hasGlobalStorage() && o_.f_.foreign(v) && tables_.insert(v->getCanonicalDecl()).second)
            if (const auto* i = v->getAnyInitializer()) return TraverseStmt(const_cast<Expr*>(i));
        const auto* d = dyn_cast<FunctionDecl>(e->getDecl());
        if (!d || callees_.count(e)) return true;
        if (o_.f_.foreign(d)) (d->getIdentifier() && in(d->getName(), {"_M_manager", "_S_manage", "_M_manage", "__dest_thunk"}) ? to_.own.cleanup : to_.own.later).insert(d);
        else to_.own.calls.insert(d);
        return true;
    }
};

bool outside::known(const FunctionDecl* d) const {
    // These keep what they are given.
    if (d->isExternC() && d->getIdentifier() && in(d->getName(), {"setvbuf", "setbuf", "setbuffer", "putenv", "strtok", "signal", "sigaction", "atexit", "at_quick_exit", "on_exit", "thrd_create", "tss_set", "sigaltstack", "hsearch", "tsearch", "tfind", "twalk",
              "aio_read", "aio_write", "lio_listio", "epoll_ctl", "timer_create", "mq_notify", "bsearch", "lsearch", "lfind", "fopencookie", "fmemopen", "open_memstream", "makecontext", "setjmp", "longjmp", "bindtextdomain"})) return false;
    if (d->getBuiltinID() || d->isNoReturn() || d->isReplaceableGlobalAllocationFunction()) return true;
    if (d->isImplicit() || d->isDefaulted() || d->isDeleted()) return true;
    const DeclContext* c = d->getDeclContext();
    while (c && !c->isTranslationUnit()) {
        if (const auto* n = dyn_cast<NamespaceDecl>(c); n && n->getParent()->getRedeclContext()->isTranslationUnit() && n->getIdentifier()) return in(n->getName(), {"std", "__gnu_cxx", "__cxxabiv1", "abi"});
        c = c->getParent();
    }
    if (!d->isExternC() || !d->getIdentifier()) return false;
    const auto n = d->getName();
    if (n.starts_with("__") || n.starts_with("_mm")) return !n.contains("thread");
    if (n.starts_with("pthread_") || n.starts_with("sem_")) return !in(n, {"pthread_create", "pthread_setspecific", "pthread_atfork", "pthread_cleanup_push"});
    // By header, since there are many.
    const auto path = f_.sm.getFilename(f_.sm.getExpansionLoc(d->getLocation()));
    for (const llvm::StringRef h : {"/string.h", "/strings.h", "/stdio.h", "/stdlib.h", "/math.h", "/ctype.h", "/wchar.h", "/wctype.h", "/time.h", "/unistd.h", "/fcntl.h", "/errno.h", "/assert.h", "/locale.h", "/inttypes.h",
                                    "/fenv.h", "/dirent.h", "/poll.h", "/spawn.h", "/sched.h", "/pwd.h", "/termios.h", "/getopt.h", "/fnmatch.h", "/glob.h", "/libgen.h", "/malloc.h", "/alloca.h", "/byteswap.h", "/endian.h", "/langinfo.h"})
        if (path.ends_with(h)) return true;
    return path.contains("/bits/") || path.contains("/sys/") || path.contains("intrin");
}

// Whether a class of the library was made for something of the program.
bool outside::about_the_program(const CXXRecordDecl* r, int depth) {
    if (!r || depth > 6) return depth > 6;
    if (!f_.foreign(r) || open(r)) return true;
    return file::any_type_arg(r, [&](QualType a) {
        while (!a.isNull() && (a->isPointerType() || a->isReferenceType())) a = a->getPointeeType();
        return !a.isNull() && (a->isFunctionType() || a->isMemberPointerType() || about_the_program(record(a), depth + 1));
    });
}

void outside::destroy(QualType t, step& to, int depth) {
    if (t.isNull() || depth > 8 || t->isDependentType()) return;
    while (t->isArrayType()) t = QualType(t->getArrayElementTypeNoTypeQual(), 0);
    if (t->isReferenceType() || t->isPointerType()) return;
    const auto* r = record(t);
    if (!r || !r->hasDefinition() || r->hasTrivialDestructor()) return;
    if (!f_.foreign(r) || r->isLambda()) {
        to.own.destroys.insert(r);
        return;
    }
    if (const auto* d = r->getDestructor(); d && d->isVirtual() && open(r)) to.own.overridden = true;
    if (const auto* d = r->getDestructor(); d && body_of(d) && !d->isDefaulted()) to.then.push_back(d);
    const auto part = [&](QualType a) { destroy(a, to, depth + 1); return false; };
    file::parts(r, part);
    if (r->getIdentifier() && in(r->getName(), {"shared_ptr", "unique_ptr", "optional", "variant", "any", "pair", "tuple"})) file::any_type_arg(r, part);
}

const outside::step& outside::look(const FunctionDecl* d) {
    if (const auto it = steps_.find(d); it != steps_.end()) return it->second;
    step s;
    const auto* b = body_of(d);
    if (const auto* m = dyn_cast<CXXMethodDecl>(d); m && m->isVirtual() && f_.foreign(m) && open(m->getParent())) s.own.overridden = true;
    const auto name = d->getIdentifier() ? d->getName() : "";
    if (in(name, {"_M_start_thread", "pthread_create", "thrd_create"})) s.own.threads = s.own.indirect = true;
    if (!b) {
        if (!known(d)) s.own.opaque = s.own.indirect = true;
        for (const auto* p : d->parameters()) // qsort
            if (const auto t = p->getType(); t->isFunctionPointerType() && !name.starts_with("__builtin")) s.own.indirect = true;
        if (class_of(d) == "exception_ptr") s.own.cleans_up = true; // It may hold the last exception of its kind.
        // Compiled functions for streams, locales and errors call virtual functions of these.
        const auto calls = [&](const CXXRecordDecl* r) { return r && f_.foreign(r) && (open(r) || (r->getIdentifier() && in(r->getName(), {"locale", "error_code", "error_condition"}))); };
        const auto* m = dyn_cast<CXXMethodDecl>(d);
        s.own.overridden |= (m && calls(m->getParent())) || llvm::any_of(d->parameters(), [&](const ParmVarDecl* p) { return calls(record(p->getType()->isPointerType() ? p->getType()->getPointeeType() : p->getType())); });
    } else {
        walker w(*this, s, b);
        if (const auto* c = dyn_cast<CXXConstructorDecl>(b)) for (const auto* i : c->inits()) if (i->getInit()) w.TraverseStmt(const_cast<Expr*>(i->getInit()));
        w.TraverseStmt(b->getBody());
    }
    return steps_[d] = std::move(s);
}

effects outside::closure(step from) {
    effects r = std::move(from.own);
    std::set<const FunctionDecl*> seen;
    std::deque<const FunctionDecl*> open(from.then.begin(), from.then.end());
    while (!open.empty()) {
        const auto* d = open.front()->getCanonicalDecl();
        open.pop_front();
        if (!seen.insert(d).second) continue;
        const auto& s = look(d);
        r.calls.insert(s.own.calls.begin(), s.own.calls.end());
        r.destroys.insert(s.own.destroys.begin(), s.own.destroys.end());
        r.changes.insert(s.own.changes.begin(), s.own.changes.end());
        r.later.insert(s.own.later.begin(), s.own.later.end());
        r.cleanup.insert(s.own.cleanup.begin(), s.own.cleanup.end());
        r.indirect |= s.own.indirect, r.cleans_up |= s.own.cleans_up, r.overridden |= s.own.overridden, r.opaque |= s.own.opaque, r.threads |= s.own.threads;
        open.insert(open.end(), s.then.begin(), s.then.end());
    }
    return r;
}

const effects& outside::of(const FunctionDecl* d) {
    d = d->getCanonicalDecl();
    if (const auto it = all_.find(d); it != all_.end()) return it->second;
    step s;
    s.then.push_back(d);
    auto r = closure(std::move(s));
    return all_[d] = std::move(r);
}

const effects& outside::death(QualType t) {
    const auto* k = t.getCanonicalType().getTypePtr();
    if (const auto it = deaths_.find(k); it != deaths_.end()) return it->second;
    step s;
    destroy(t, s);
    auto r = closure(std::move(s));
    return deaths_[k] = std::move(r);
}
