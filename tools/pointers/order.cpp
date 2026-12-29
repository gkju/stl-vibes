#include "order.hpp"

#include <clang/AST/RecursiveASTVisitor.h>

class order::walker : public RecursiveASTVisitor<walker> {
    order& o_;

public:
    std::string why;

    explicit walker(order& o) : o_(o) {}
    bool shouldVisitImplicitCode() const { return true; }
    bool shouldVisitTemplateInstantiations() const { return true; }
    bool TraverseUnaryExprOrTypeTraitExpr(UnaryExprOrTypeTraitExpr*) { return true; }
    bool TraverseCXXNoexceptExpr(CXXNoexceptExpr*) { return true; }
    bool TraverseInitListExpr(InitListExpr* l) { return TraverseSynOrSemInitListExpr(converted(l)); }
    bool TraverseTypeLoc(TypeLoc) { return true; }
    bool TraverseCXXDefaultArgExpr(CXXDefaultArgExpr* e) { return TraverseStmt(e->getExpr()); }
    bool TraverseCXXDefaultInitExpr(CXXDefaultInitExpr* e) { return TraverseStmt(e->getExpr()); }

    // Returns false at the first reason, which ends the walk.
    bool stop(std::string s) {
        why = std::move(s);
        return why.empty();
    }
    bool followed() { return !o_.pointing_ || stop("follows a pointer or reference"); }

    bool VisitDeclRefExpr(DeclRefExpr* e) { return names(e->getDecl()); }
    bool VisitMemberExpr(MemberExpr* e) {
        if (!names(e->getMemberDecl())) return false;
        if (!e->getMemberDecl()->isCXXInstanceMember()) return true;
        if (isa<FieldDecl>(e->getMemberDecl()) && e->getMemberDecl()->getType()->isReferenceType()) return followed();
        if (const auto* u = dyn_cast<CXXRecordDecl>(e->getMemberDecl()->getDeclContext()); u && u->isUnion() && file::parts(u, [&](QualType t) { return o_.f_.carries(t); })) return stop("reads a pointer from a union");
        return !e->isArrow() || isa<CXXThisExpr>(e->getBase()->IgnoreParenImpCasts()) || followed();
    }
    bool names(const ValueDecl* d) {
        const auto* v = dyn_cast<VarDecl>(d);
        if (!v || !v->hasGlobalStorage()) return true;
        const QualType t = o_.f_.ast.getBaseElementType(v->getType());
        const auto* r = record(t);
        const VarDecl* with = nullptr;
        const bool fixed = t.isConstQualified() && !t.isVolatileQualified() && !o_.f_.carries(t) && !(r && r->hasMutableFields()) && v->getAnyInitializer(with) && with
                           && !with->getInit()->isValueDependent() && (with->isConstexpr() || with->hasConstantInitialization());
        return fixed || stop("reads '" + v->getNameAsString() + "'");
    }
    bool VisitUnaryOperator(UnaryOperator* e) { return e->getOpcode() != UO_Deref || isa<CXXThisExpr>(e->getSubExpr()->IgnoreParenImpCasts()) || followed(); }
    bool VisitBinaryOperator(BinaryOperator* e) { return e->getOpcode() != BO_PtrMemI || followed(); }
    bool VisitArraySubscriptExpr(ArraySubscriptExpr* e) {
        const auto* c = dyn_cast<ImplicitCastExpr>(e->getBase()->IgnoreParens());
        return (c && c->getCastKind() == CK_ArrayToPointerDecay) || followed();
    }
    bool VisitCastExpr(CastExpr* e) {
        const QualType to = e->getType(), from = e->getSubExpr()->getType();
        const auto turns = [&](QualType a, QualType b) { return o_.f_.carries(b) && !o_.f_.carries(a); };
        const auto kind = e->getCastKind();
        const bool made = kind == CK_IntegralToPointer || (in({CK_LValueToRValueBitCast, CK_LValueBitCast}, kind) && turns(from, to)) ||
                          (kind == CK_BitCast && to->isPointerType() && from->isPointerType() && turns(from->getPointeeType(), to->getPointeeType()));
        if (made) return stop("makes a pointer from something else");
        // Where a virtual base is, and what the object really is, stands in the object.
        const bool looks = kind == CK_Dynamic || (in({CK_DerivedToBase, CK_UncheckedDerivedToBase}, kind) && to->isPointerType() && !isa<CXXThisExpr>(e->getSubExpr()->IgnoreParenImpCasts())
                                                  && llvm::any_of(e->path(), [](const CXXBaseSpecifier* b) { return b->isVirtual(); }));
        return !looks || followed();
    }
    static bool in(std::initializer_list<CastKind> list, CastKind k) { return llvm::is_contained(list, k); }
    bool VisitAsmStmt(AsmStmt*) { return stop("contains assembly"); }
    bool VisitCXXConstructExpr(CXXConstructExpr* e) { return called(e->getConstructor(), {e->arg_begin(), e->arg_end()}); }
    bool VisitCallExpr(CallExpr* e) {
        if (isa<CXXPseudoDestructorExpr>(e->getCallee()->IgnoreParenImpCasts())) return true;
        const auto* d = e->getDirectCallee();
        if (!d) return stop("calls something that is only known when it runs");
        std::vector<const Expr*> args(e->arg_begin(), e->arg_end());
        if (const auto* m = dyn_cast<CXXMemberCallExpr>(e)) args.push_back(m->getImplicitObjectArgument());
        return called(d, args);
    }
    bool called(const FunctionDecl* d, const std::vector<const Expr*>& args) {
        if (const auto* m = dyn_cast<CXXMethodDecl>(d); m && m->isVirtual()) return stop("calls the virtual function " + d->getNameAsString());
        if (!o_.f_.foreign(d)) return stop(o_.function(d));
        return stop(o_.library(d, args));
    }
};

// A function of the program.
std::string order::function(const FunctionDecl* d) {
    d = d->getCanonicalDecl();
    if (!seen_.insert(d).second) return ""; // A reason ends the search, so there was none, or it is still being read.
    const FunctionDecl* b = nullptr;
    if (!d->hasBody(b)) {
        // Copies of plain members. Instantiations without a body are not called in this file.
        const auto* from = d->getTemplateInstantiationPattern();
        return d->isImplicit() || d->isDefaulted() || (from && from->hasBody()) ? "" : "calls " + d->getNameAsString() + ", whose source is not there";
    }
    walker w(*this);
    if (const auto* c = dyn_cast<CXXConstructorDecl>(b))
        for (const auto* i : c->inits()) if (w.why.empty() && i->getInit()) w.TraverseStmt(const_cast<Expr*>(i->getInit()));
    if (w.why.empty()) w.TraverseStmt(b->getBody());
    return w.why;
}

// A function of the C or C++ library.
std::string order::library(const FunctionDecl* d, const std::vector<const Expr*>& args) {
    const auto name = d->getNameAsString();
    if (!d->isInStdNamespace() && (d->isExternC() || d->getBuiltinID())) {
        const llvm::StringRef path = f_.sm.getFilename(f_.sm.getExpansionLoc(d->getLocation()));
        const bool pure = llvm::StringRef(name).starts_with("__builtin_") || d->isNoReturn() || path.ends_with("/math.h") || path.contains("mathcalls") || path.ends_with("/ctype.h") || path.ends_with("/wctype.h")
                          || in(name, {"memcmp", "strcmp", "strncmp", "strcasecmp", "strncasecmp", "strlen", "strnlen", "memchr", "strchr", "strrchr", "strstr", "wcscmp", "wcsncmp", "wcslen", "wmemcmp", "abs", "labs", "llabs"});
        if (!pure) return "calls " + name;
    }
    if (args.empty() && !d->isConstexpr() && !isa<CXXConstructorDecl>(d)) return "calls " + name; // A clock, for example.
    if (llvm::StringRef(name).contains("locale") || llvm::StringRef(name).contains("facet")) return "calls " + name;
    if (name == "bit_cast" && f_.carries(d->getReturnType())) return "makes a pointer from something else";
    const auto& e = others_.of(d);
    if (e.opaque || e.indirect || e.overridden || e.threads) return "calls " + name + ", which may call anything";
    if (pointing_) {
        // These hand pointers on, or compare them, but don't look at what is there.
        const auto op = d->getOverloadedOperator();
        const auto* m = dyn_cast<CXXMethodDecl>(d);
        const auto of = m && m->getParent()->getIdentifier() ? m->getParent()->getName() : "";
        const bool compares = op == OO_Less || op == OO_Greater || op == OO_LessEqual || op == OO_GreaterEqual || op == OO_EqualEqual || op == OO_ExclaimEqual || op == OO_Spaceship;
        const bool hands_on = compares || (op == OO_Call && in(of, {"less", "greater", "less_equal", "greater_equal", "equal_to", "not_equal_to", "compare_three_way"})) || in(name, {"tie", "make_pair", "make_tuple", "get", "forward", "move", "addressof", "as_const", "min", "max"})
                              || (isa<CXXConstructorDecl>(d) && in(of, {"pair", "tuple", "shared_ptr"}));
        for (const auto* a : args) {
            if (a->isNullPointerConstant(f_.ast, Expr::NPC_ValueDependentIsNotNull)) continue; // The 0 in (a <=> b) < 0.
            const auto* whole = a->IgnoreParenImpCasts(); // shared_ptr gets * from a base without members.
            if ((f_.carries(a->getType().getNonReferenceType()) || f_.carries(whole->getType().getNonReferenceType()) || has_unique_ptr(whole->getType().getNonReferenceType()))
                && (!hands_on || follows(a->getType()) || follows(whole->getType()))) return "follows a pointer or reference";
        }
    }
    for (const auto* g : e.calls) if (auto why = function(g); !why.empty()) return why;
    return "";
}

// Whether comparing two of these with < looks at something that is not a part of
// them. What the program's own classes do is in their functions.
bool order::follows(QualType t, int depth) {
    if (t.isNull() || depth > 8) return !t.isNull();
    t = t.getNonReferenceType();
    while (t->isArrayType()) t = QualType(t->getArrayElementTypeNoTypeQual(), 0);
    const auto* r = record(t);
    if (!r || file::iterator_like(r)) return false;
    const auto part = [&](QualType a) { return follows(a, depth + 1); };
    if (!f_.foreign(r) || r->isLambda()) return r->hasDefinition() && llvm::any_of(r->bases(), [&](const CXXBaseSpecifier& b) { return part(b.getType()); });
    if (r->getIdentifier() && in(r->getName(), {"shared_ptr", "unique_ptr", "allocator", "char_traits", "less", "greater", "default_delete", "hash", "equal_to"})) return false;
    if (r->isInStdNamespace() && file::owner(r)) return file::any_type_arg(r, part);
    return f_.carries(t);
}
bool order::has_unique_ptr(QualType t, int depth) {
    while (t->isArrayType()) t = QualType(t->getArrayElementTypeNoTypeQual(), 0);
    const auto* r = record(t);
    if (!r || depth > 8) return false;
    const auto part = [&](QualType a) { return has_unique_ptr(a, depth + 1); };
    return (r->getIdentifier() && r->getName() == "unique_ptr") || file::any_type_arg(r, part) || (!r->isInStdNamespace() && r->hasDefinition() && file::parts(r, part));
}

std::string order::comparison(const CXXRecordDecl* r, QualType key, int depth) {
    if (!r || depth > 8) return "is a function that is only known when it runs";
    const bool standard = f_.foreign(r);
    if (standard && (!(r->isInStdNamespace() || file::in_ranges(r)) || !r->getIdentifier() || !in(r->getName(), {"less", "greater"}))) return "is " + r->getQualifiedNameAsString();
    if (!r->hasDefinition()) return "";
    if (!r->isEmpty()) return "has members of its own";
    if (standard && follows(key)) return "follows a pointer or reference";
    std::vector<const FunctionDecl*> all;
    for (const auto* d : r->decls()) {
        if (const auto* t = dyn_cast<FunctionTemplateDecl>(d)) {
            if (t->getTemplatedDecl()->getOverloadedOperator() != OO_Call) continue;
            const auto* from = t;
            while (from->getInstantiatedFromMemberTemplate()) from = from->getInstantiatedFromMemberTemplate();
            if (!standard && !from->getTemplatedDecl()->hasBody()) return "calls operator(), whose source is not there";
            all.insert(all.end(), t->spec_begin(), t->spec_end());
        } else if (const auto* m = dyn_cast<CXXMethodDecl>(d); m && m->getOverloadedOperator() == OO_Call) all.push_back(m);
    }
    if (!standard && !r->isLambda() && r->getVisibleConversionFunctions().begin() != r->getVisibleConversionFunctions().end()) return "may be called through a conversion";
    // The library makes the call, so a conversion there is in no function of the
    // program. std::less<> takes any type as it is.
    const auto as_is = [&](const ParmVarDecl* p) {
        const auto t = p->getType().getNonReferenceType();
        const auto *from = record(key), *to = record(t);
        const auto *points = record(key->getPointeeType()), *at = record(t->getPointeeType());
        const bool plain = t->isScalarType() && key->isScalarType() && !(points && at && points->hasDefinition() && points->getNumVBases() && !declaresSameEntity(points, at));
        if (all.size() > 1 && p->getType()->isReferenceType() && (p->getType()->isRValueReferenceType() || !t.isConstQualified())) return false; // Another one is called for constant keys.
        if (!f_.ast.hasSameUnqualifiedType(t, key) && !plain && !(from && to && from->hasDefinition() && to->hasDefinition() && from->isDerivedFrom(to))) return false;
        return p->getType()->isReferenceType() || !to || f_.foreign(to) || !to->hasDefinition() || to->hasTrivialCopyConstructor();
    };
    const auto takes_any = [&] {
        const auto t = type_arg(r, 0);
        return standard && (t.isNull() || t->isVoidType());
    };
    const auto callable = [&](const FunctionDecl* d) {
        const auto* m = dyn_cast<CXXMethodDecl>(d);
        return all.size() == 1 || !m || m->isStatic() || (m->isConst() && m->getRefQualifier() != RQ_RValue);
    };
    if (!all.empty() && !takes_any() && llvm::none_of(all, [&](const FunctionDecl* d) { return d->getNumParams() == 2 && callable(d) && llvm::all_of(d->parameters(), as_is); })) return "converts or copies the keys first";
    for (const auto* d : all) {
        if (!standard) {
            if (auto why = function(d); !why.empty()) return why;
            continue;
        }
        // std::less<> is shared by containers with different keys.
        if (takes_any() && llvm::none_of(d->parameters(), [&](const ParmVarDecl* p) { return f_.ast.hasSameUnqualifiedType(p->getType().getNonReferenceType(), key); })) continue;
        const auto& e = others_.of(d);
        if (e.opaque || e.indirect || e.overridden || e.threads) return "may call anything";
        for (const auto* g : e.calls) if (auto why = function(g); !why.empty()) return why;
    }
    for (const auto& b : r->bases()) {
        const auto* x = record(b.getType());
        if (x && f_.foreign(x) && x->getIdentifier() && in(x->getName(), {"binary_function", "__binary_function"})) continue;
        if (auto why = !x || (f_.foreign(x) && !in(x->getIdentifier() ? x->getName() : "", {"less", "greater"})) ? std::string() : comparison(x, key, depth + 1); !why.empty()) return why;
    }
    return "";
}

std::string order::other_than_keys(const CXXRecordDecl* container) {
    const auto kind = f_.container(container);
    if (kind != family::ordered_set && kind != family::ordered_map) return "";
    const QualType key = type_arg(container, 0), by = type_arg(container, kind == family::ordered_map ? 2 : 1);
    if (key.isNull() || by.isNull()) return "";
    pointing_ = f_.carries(key) || has_unique_ptr(key);
    seen_.clear();
    auto why = comparison(record(by), key, 0);
    return why.empty() ? why : "is in an order that may depend on more than the keys: the comparison " + why;
}
