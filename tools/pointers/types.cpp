// Reads what rewrite.cpp needs: every place where the type of a set or map is
// spelled out, and which of them must stay the same type because values pass from
// one to the other.
#include "types.hpp"
#include "source.hpp"

#include <clang/AST/ParentMapContext.h>
#include <clang/AST/RecursiveASTVisitor.h>
#include <clang/Lex/Lexer.h>

#include <set>

namespace {

// Sites, each with a key that says which container type it is there. Iterators have
// the key of their container.
using found = std::set<std::pair<sym, sym>>;

class typist : public RecursiveASTVisitor<typist> {
    using base = RecursiveASTVisitor<typist>;

    file& f_;
    facts& out_;
    llvm::DenseMap<const Type*, std::set<sym>> keys_;
    llvm::DenseMap<const Decl*, found> decls_;
    std::set<const Decl*> open_; // Being looked up, in case a declaration refers to itself.
    struct wrapped { std::array<edit, 2> edits; sym key, why, at; };
    std::vector<wrapped> wrapped_; // For every container with this key.
    std::map<const VarDecl*, const Expr*> each_; // The variables of range-based for loops, and the ranges.
    found all_;                  // Every site in this file.
    std::set<const CastExpr*> raw_;
    std::set<std::tuple<sym, against, sym, sym>> keyed_; // Obstacles for all containers with a key.
    std::set<std::tuple<sym, sym, sym>> iterates_;       // The same for uses that need iterators.
    std::set<std::pair<sym, sym>> order_of_;             // Keys of containers whose order is used, but which ones is not clear.

public:
    explicit typist(file& f) : f_(f), out_(f.out) {}
    bool shouldVisitTemplateInstantiations() const { return true; }
    bool shouldVisitImplicitCode() const { return false; }

    bool TraverseDecl(Decl* d) {
        if (d && !isa<TranslationUnitDecl, NamespaceDecl, LinkageSpecDecl>(d) && f_.foreign(d)) return true;
        return base::TraverseDecl(d);
    }
    void finish() {
        compared();
        for (const auto& [k, types, why, l] : keyed_) {
            if (types == against::all) out_.keyed.emplace(k, why, l);
            else for (const auto& [s, x] : all_) if (x == k) out_.obstacles.insert({s, types, why, l});
        }
        out_.keys.insert(all_.begin(), all_.end());
        for (const auto& w : wrapped_) for (const auto& [s, key] : all_) if (key == w.key) {
            for (const auto& x : w.edits) out_.references.insert({x, s});
            out_.copied.insert({s, against::fast, w.why, w.at});
        }
        for (const auto& [k, what, l] : iterates_) for (const auto& [s, x] : all_) if (x == k) out_.iterates.emplace(s, what, l);
        for (const auto& [k, l] : order_of_) for (const auto& [s, x] : all_) if (x == k) out_.uses_order.emplace(s, l);
    }

    // ---------------------------------------------------------------- hooks

    bool VisitVarDecl(VarDecl* v) {
        if (v->isInvalidDecl() || v->getType()->isDependentType()) return true;
        hold(v, f_.key(v));
        if (!copies(v)) copied(v->getType(), v->getLocation());
        if (v->getInit() && v->getType()->getContainedDeducedType() && isa<DeducedTemplateSpecializationType>(v->getType()->getContainedDeducedType())) deduces(v->getInit());
        for (const auto* o : v->redecls()) if (o != v) tie({{of(v), v->getType()}, {of(o), o->getType()}});
        const Expr* init = v->getInit();
        if (!init || isa<ParmVarDecl>(v)) return true;
        tie({{of(v), v->getType()}, {in(init), init->getType()}});
        const auto* it = dereferenced(init);
        if (!it) return true;
        const auto how = f_.following(it->getType());
        const auto* written = v->getTypeSourceInfo();
        if (how == file::followed::other || !written) return true;
        if (const auto r = written->getTypeLoc().getAs<ReferenceTypeLoc>()) {
            const QualType to = r.getPointeeLoc().getType();
            if (r.getTypePtr()->isLValueReferenceType() && to->getContainedAutoType() && !to.isConstQualified()) {
                const auto at = f_.sm.getDecomposedLoc(r.getSigilLoc());
                if (r.getSigilLoc().isFileID()) for (const auto& [s, k] : of(v)) out_.references.insert({{file_name(at.first), at.second, at.second + 1, f_.text("&&")}, s});
            }
        }
        return true;
    }
    // auto x = *it; and for (auto x : m), which copy an element of a map. With the fast types
    // they become value_of(*it) and values_of(m). Whether that is written down.
    bool copies(const VarDecl* v) {
        if (!v->getInit() || isa<ParmVarDecl>(v) || v->isInitCapture() || v->getType()->isReferenceType() || !is_element(v->getType())) return false;
        const auto* written = v->getTypeSourceInfo();
        if (!written || !isa_and_nonnull<AutoType>(written->getType()->getContainedDeducedType())) return false;
        const auto* it = dereferenced(v->getInit());
        if (!it || !is_map(it->getType()) || f_.following(it->getType()) == file::followed::copy) return false;
        if (v->isCXXForRangeDecl()) return each_.count(v) && wrap(each_.at(v), "vibes::values_of(", it, pair_of(v->getType()));
        return wrap(star(v->getInit()), "vibes::value_of(", it, pair_of(v->getType()));
    }
    // Writes call before e and ) after it.
    bool wrap(const Expr* e, const char* call, const Expr* iterator, const std::vector<sym>& element) {
        const auto range = e->getSourceRange();
        if (!range.getBegin().isFileID() || !range.getEnd().isFileID() || isa<InitListExpr>(e->IgnoreImplicit())) return false;
        const auto from = f_.sm.getDecomposedLoc(range.getBegin()), to = f_.sm.getDecomposedLoc(Lexer::getLocForEndOfToken(range.getEnd(), 0, f_.sm, f_.ast.getLangOpts()));
        if (from.first != to.first || from.second >= to.second) return false;
        const std::array edits{edit{file_name(from.first), from.second, from.second, f_.text(call)}, edit{file_name(to.first), to.second, to.second, f_.text(")")}};
        const sym why = f_.text(std::string("copies an element, which takes ") + call + "...)"), at = f_.where(e->getExprLoc());
        const auto k = keys(iterator->getType());
        bool any = false;
        for (const auto& [s, key] : in(iterator)) if (k.count(key)) {
            for (const auto& x : edits) out_.references.insert({x, s});
            out_.copied.insert({s, against::fast, why, at});
            any = true;
        }
        if (!any) for (const sym k : element) wrapped_.push_back({edits, k, why, at}); // Such as a parameter of a template.
        return true;
    }
    bool VisitDecltypeTypeLoc(DecltypeTypeLoc l) { // Also in std::vector<std::decay_t<decltype(*it)>>.
        const QualType t = l.getTypePtr()->getUnderlyingType();
        if (!t->isDependentType()) halved(t, "uses the type of *it, which would be a pair of references", l.getBeginLoc());
        return true;
    }
    bool VisitReferenceTypeLoc(ReferenceTypeLoc l) {
        const QualType to = l.getPointeeLoc().getType();
        if (!to->isDependentType() && is_element(to) && spelled(to)) halved(to, "refers to a std::pair, which would be a copy of the element", l.getBeginLoc());
        return true;
    }
    bool VisitFieldDecl(FieldDecl* v) {
        if (v->getType()->isDependentType() || v->getParent()->isDependentContext()) return true;
        hold(v, "f:" + f_.id(v));
        copied(v->getType(), v->getLocation());
        if (const auto* i = v->getInClassInitializer()) tie({{of(v), v->getType()}, {in(i), i->getType()}});
        return true;
    }
    bool VisitFunctionDecl(FunctionDecl* d) {
        if (d->isDependentContext() || d->isInvalidDecl()) return true;
        copied(d->getReturnType(), d->getLocation());
        for (const auto* o : d->redecls()) if (o != d) alike(d, o);
        if (const auto* m = dyn_cast<CXXMethodDecl>(d)) for (const auto* o : m->overridden_methods()) alike(d, o);
        if (const auto* c = dyn_cast<CXXConstructorDecl>(d); c && c->doesThisDeclarationHaveABody())
            for (const auto* i : c->inits()) if (i->getInit() && i->getAnyMember()) tie({{of(i->getAnyMember()), i->getAnyMember()->getType()}, {in(i->getInit()), i->getInit()->getType()}});
        if (d->doesThisDeclarationHaveABody()) returns(d, d->getBody());
        return true;
    }
    bool VisitLambdaExpr(LambdaExpr* l) {
        if (const auto* t = l->getCallOperator()->getDescribedFunctionTemplate()) for (auto* i : t->specializations()) TraverseDecl(i);
        return VisitFunctionDecl(l->getCallOperator());
    }
    bool VisitCXXRecordDecl(CXXRecordDecl* r) {
        if (r->isThisDeclarationADefinition() && !r->isDependentContext())
            for (const auto& b : r->bases()) for (const auto& [s, k] : written(b.getTypeSourceInfo()->getTypeLoc())) out_.sites[s].fixed = true;
        return true;
    }
    // Code that is chosen by the name std::map, such as is_map<std::map<K, V>>.
    bool VisitClassTemplateSpecializationDecl(ClassTemplateSpecializationDecl* r) {
        if (const auto from = r->getSpecializedTemplateOrPartial().dyn_cast<ClassTemplatePartialSpecializationDecl*>()) chosen(r->getTemplateArgs(), from->getLocation());
        else if (r->isExplicitSpecialization()) chosen(r->getTemplateArgs(), r->getLocation());
        return true;
    }
    bool VisitVarTemplateSpecializationDecl(VarTemplateSpecializationDecl* r) {
        if (const auto from = r->getSpecializedTemplateOrPartial().dyn_cast<VarTemplatePartialSpecializationDecl*>()) chosen(r->getTemplateArgs(), from->getLocation());
        else if (r->isExplicitSpecialization()) chosen(r->getTemplateArgs(), r->getLocation());
        return true;
    }
    // Memory without a type yet or any more, for operator delete and new (p) T.
    void raw(const Expr* e) {
        while (const auto* c = dyn_cast<CastExpr>(e->IgnoreParens())) raw_.insert(c), e = c->getSubExpr();
    }
    // A container that something else than its type names: void*, an integer, std::any.
    bool VisitCastExpr(CastExpr* c) {
        const auto k = c->getCastKind();
        if (raw_.contains(c)) return true;
        if (const auto* from = dyn_cast<CallExpr>(c->getSubExpr()->IgnoreParenImpCasts()); from && from->getDirectCallee() && from->getDirectCallee()->getOverloadedOperator() == OO_New) return true;
        if (k != CK_BitCast && k != CK_LValueBitCast && k != CK_LValueToRValueBitCast && k != CK_PointerToIntegral && k != CK_IntegralToPointer && k != CK_ReinterpretMemberPointer) return true;
        const auto a = keys(c->getSubExpr()->getType()), b = keys(c->getType());
        if (a != b) for (const auto& some : {a, b}) for (const sym x : some) keyed(x, against::all, "is reached through another type, such as void*", c->getExprLoc());
        return true;
    }
    bool VisitCXXTypeidExpr(CXXTypeidExpr* t) {
        const QualType q = t->isTypeOperand() ? t->getTypeOperand(f_.ast) : t->getExprOperand()->getType();
        for (const sym k : keys(q)) keyed(k, against::all, "is looked up by its type", t->getExprLoc());
        return true;
    }
    bool VisitCXXThrowExpr(CXXThrowExpr* t) {
        if (t->getSubExpr()) for (const sym k : keys(t->getSubExpr()->getType())) keyed(k, against::all, "is thrown, and caught by its type", t->getExprLoc());
        return true;
    }
    bool VisitBinaryOperator(BinaryOperator* b) {
        tie({{in(b->getLHS()), b->getLHS()->getType()}, {in(b->getRHS()), b->getRHS()->getType()}});
        return true;
    }
    bool VisitConditionalOperator(ConditionalOperator* c) {
        tie({{in(c->getTrueExpr()), c->getTrueExpr()->getType()}, {in(c->getFalseExpr()), c->getFalseExpr()->getType()}});
        return true;
    }
    bool VisitCallExpr(CallExpr* c) {
        const auto* d = c->getDirectCallee();
        std::vector<operand> all;
        std::vector<const Expr*> args(c->arg_begin(), c->arg_end());
        if (d && d->getOverloadedOperator() == OO_Delete) for (const auto* a : args) raw(a);
        if (const auto* m = dyn_cast_or_null<CXXMethodDecl>(d); m && m->getIdentifier() && m->getParent()->isInStdNamespace() && m->getParent()->getIdentifier()
            && (::in(m->getName(), {"use_count", "unique", "expired"}) || (m->getName() == "lock" && m->getParent()->getName() == "weak_ptr"))) out_.counts.insert(f_.where(c->getExprLoc()));
        const Expr* me = nullptr;
        if (const auto* m = dyn_cast<CXXMemberCallExpr>(c)) me = m->getImplicitObjectArgument();
        else if (isa<CXXOperatorCallExpr>(c) && isa_and_nonnull<CXXMethodDecl>(d)) me = args[0], args.erase(args.begin());
        if (!d || f_.foreign(d)) {
            if (me) all.push_back({in(me), me->getType()});
            for (const auto* a : args) all.push_back({in(a), a->getType()});
            tie(all);
            order(d, me, args, c, c->getExprLoc());
            if (d) handed_over(d, me, args);
            if (d) algorithm(c, d);
            if (const auto* o = dyn_cast<CXXOperatorCallExpr>(c); o && o->getOperator() == OO_Call) range_algorithm(o);
        } else overloaded(d, c->getExprLoc()), given(d, me, args, c->getExprLoc());
        if (d && !f_.foreign(d)) for (std::size_t i = 0; i < args.size() && i < d->getNumParams(); ++i) tie({{of(d->getParamDecl(static_cast<unsigned>(i))), d->getParamDecl(static_cast<unsigned>(i))->getType()}, {in(args[i]), args[i]->getType()}});
        return true;
    }
    bool VisitCXXConstructExpr(CXXConstructExpr* c) {
        const auto* d = c->getConstructor();
        std::vector<operand> all;
        if (const auto* from = c->getNumArgs() ? record(c->getArg(0)->getType()) : nullptr; from && from->getIdentifier() && from->getName() == "weak_ptr" && d->getParent()->getIdentifier() && d->getParent()->getName() == "shared_ptr") out_.counts.insert(f_.where(c->getExprLoc()));
        for (unsigned i = 0; i < c->getNumArgs(); ++i) {
            if (f_.foreign(d)) all.push_back({in(c->getArg(i)), c->getArg(i)->getType()});
            else if (i < d->getNumParams()) tie({{of(d->getParamDecl(i)), d->getParamDecl(i)->getType()}, {in(c->getArg(i)), c->getArg(i)->getType()}});
        }
        if (f_.foreign(d) && c->getNumArgs() > 1) order(d, nullptr, {c->getArgs(), c->getArgs() + c->getNumArgs()}, nullptr, c->getExprLoc());
        if (f_.foreign(d) && c->getNumArgs() && d->getParent()->getIdentifier() && d->getParent()->getName() == "any") handed_over(d, nullptr, {c->getArgs(), c->getArgs() + c->getNumArgs()});
        if (!f_.foreign(d)) overloaded(d, c->getExprLoc()), given(d, nullptr, {c->getArgs(), c->getArgs() + c->getNumArgs()}, c->getExprLoc());
        if (const auto* t = dyn_cast<CXXTemporaryObjectExpr>(c)) all.push_back({written(t->getTypeSourceInfo()->getTypeLoc()), c->getType()});
        if (const auto* a = c->getType()->getContainedDeducedType(); a && isa<DeducedTemplateSpecializationType>(a)) deduces(c);
        tie(all);
        return true;
    }
    bool VisitCXXNewExpr(CXXNewExpr* n) {
        for (unsigned i = 0; i < n->getNumPlacementArgs(); ++i) raw(n->getPlacementArg(i));
        if (n->getAllocatedTypeSourceInfo() && n->getAllocatedTypeSourceInfo()->getType()->getContainedDeducedType()) halved(n->getAllocatedType(), "copies an element, which would copy references to its two halves", n->getExprLoc());
        else copied(n->getAllocatedType(), n->getExprLoc());
        if (const auto* c = f_.container(record(n->getAllocatedType())) ? record(n->getAllocatedType()) : nullptr; c && n->getAllocatedTypeSourceInfo())
            for (const auto& [s, k] : written(n->getAllocatedTypeSourceInfo()->getTypeLoc())) if (k == key(c)) out_.obstacles.insert({s, against::fast, f_.text("makes one with new, which the check does not follow"), f_.where(n->getExprLoc())});
        return true;
    }
    bool VisitInitListExpr(InitListExpr* l) {
        const auto* r = l->getType()->getAsRecordDecl();
        if (!r) return true;
        unsigned i = 0;
        for (const auto* f : r->fields()) {
            if (i >= l->getNumInits()) break;
            tie({{of(f), f->getType()}, {in(l->getInit(i)), l->getInit(i)->getType()}});
            ++i;
        }
        return true;
    }
    bool VisitCXXForRangeStmt(CXXForRangeStmt* s) {
        if (const auto* v = s->getLoopVariable(); v && s->getRangeInit()) each_[v] = s->getRangeInit();
        const auto* c = s->getRangeInit();
        if (c && f_.container(record(c->getType()))) seen(c, s->getForLoc()), iterates(c, "loop", s->getForLoc());
        return true;
    }
    bool VisitDeclRefExpr(DeclRefExpr* d) {
        near(d->getLocation(), of(d->getDecl()));
        return true;
    }
    bool VisitMemberExpr(MemberExpr* m) {
        near(m->getMemberLoc(), of(m->getMemberDecl()));
        return true;
    }
    bool VisitTemplateSpecializationTypeLoc(TemplateSpecializationTypeLoc t) { return VisitTypedefTypeLoc(t); }
    bool VisitTypedefTypeLoc(TypeLoc t) {
        if (!t.getType()->isDependentType()) near(t.getBeginLoc(), written(t));
        // The program may choose what to do by the kind of iterator.
        if (const auto* a = t.getType()->getAs<TypedefType>(); a && a->getDecl()->getIdentifier() && a->getDecl()->getName() == "iterator_category")
            if (const auto* c = dyn_cast<ClassTemplateSpecializationDecl>(a->getDecl()->getDeclContext()); c && f_.foreign(c))
                for (const sym k : walks(file::iterator_like(c) ? QualType(c->getTypeForDecl(), 0) : type_arg(c, 0))) keyed(k, against::fast, "asks for the kind of its iterators, which is another one for the fast type", t.getBeginLoc());
        return true;
    }

private:
    // ---------------------------------------------------------------- types

    static bool is_map(QualType iterator) {
        const auto* e = record(type_arg(record(iterator), 0));
        return e && e->getIdentifier() && e->getName() == "pair" && type_arg(e, 0).isConstQualified();
    }
    std::string spell(QualType t) { return t.getCanonicalType().getUnqualifiedType().getAsString(f_.policy); }
    sym key(const CXXRecordDecl* r) {
        if (const auto kind = f_.container(r)) {
            if (*kind == family::priority_queue) return f_.text("q " + spell(type_arg(r, 0)));
            const bool hashed = *kind == family::unordered_map || *kind == family::unordered_set, map = *kind == family::ordered_map || *kind == family::unordered_map;
            return f_.text((hashed ? "h " : "t ") + spell(type_arg(r, 0)) + (map ? ", " + spell(type_arg(r, 1)) : ""));
        }
        if (!file::iterator_like(r) || f_.following(QualType(r->getTypeForDecl(), 0)) == file::followed::other) return 0;
        const QualType e = type_arg(r, 0);
        const std::string start = r->getName().contains("Node") ? "h " : "t ";
        const auto* p = record(e);
        if (p && p->getIdentifier() && p->getName() == "pair" && type_arg(p, 0).isConstQualified()) return f_.text(start + spell(type_arg(p, 0)) + ", " + spell(type_arg(p, 1)));
        return f_.text(start + spell(e));
    }
    std::set<sym> keys(QualType t, int depth = 0) {
        if (t.isNull() || depth > 5) return {};
        t = t.getNonReferenceType();
        while (t->isPointerType() || t->isArrayType()) t = t->isPointerType() ? t->getPointeeType() : QualType(t->getArrayElementTypeNoTypeQual(), 0);
        const auto* r = record(t);
        if (!r) return {};
        const Type* id = t.getCanonicalType().getTypePtr();
        if (const auto it = keys_.find(id); it != keys_.end()) return it->second;
        std::set<sym> all;
        if (const sym k = key(r)) all.insert(k);
        if (const auto* args = template_args(r))
            for (const auto& a : args->asArray()) if (a.getKind() == TemplateArgument::Type) all.merge(keys(a.getAsType(), depth + 1));
        return keys_[id] = all;
    }

    // ---------------------------------------------------------------- sites

    sym file_name(FileID id) {
        const auto e = f_.sm.getFileEntryRefForID(id);
        if (!e) return 0;
        llvm::SmallString<256> path(e->getName());
        f_.sm.getFileManager().makeAbsolutePath(path);
        llvm::sys::path::remove_dots(path, true);
        return f_.text(path.str().str());
    }
    // Where a name starts, counting the std:: in front of it.
    static unsigned with_scope(llvm::StringRef text, unsigned at) {
        const auto word = [](char c) { return isalnum(static_cast<unsigned char>(c)) || c == '_'; };
        const auto skip = [&](unsigned p) { while (p && isspace(static_cast<unsigned char>(text[p - 1]))) --p; return p; };
        for (;;) {
            unsigned p = skip(at);
            if (p < 2 || text.substr(p - 2, 2) != "::") return at;
            at = p - 2;
            p = skip(at);
            unsigned q = p;
            while (q && word(text[q - 1])) --q;
            if (q == p || text.substr(q, p - q) != "std") return at; // ::std::map, also after `return`
            at = q;
        }
    }
    sym site(TemplateSpecializationTypeLoc t, const CXXRecordDecl* r) {
        const SourceLocation l = t.getTemplateNameLoc();
        const auto at = f_.sm.getDecomposedLoc(f_.sm.getExpansionLoc(l));
        const sym name = file_name(at.first);
        if (!name || f_.in_system_header(l)) return 0;
        const sym id = f_.text(out_.text[name] + ":" + std::to_string(at.second));
        const auto [it, added] = out_.sites.try_emplace(id);
        auto& s = it->second;
        const QualType k = type_arg(r, 0);
        const auto* args = template_args(r);
        const auto kind = f_.container(r);
        const unsigned order = *kind == family::ordered_set || *kind == family::unordered_set ? 1 : 2;
        const QualType by = args->size() > order ? type_arg(r, order) : QualType();
        const auto* b = record(by);
        const bool plain = k->isIntegerType() || k->isPointerType() || k->isEnumeralType();
        const bool ordered = b && b->isInStdNamespace() && b->getIdentifier() && b->getName() == "less";
        const auto* text = record(k);
        const bool is_text = text && text->isInStdNamespace() && text->getIdentifier() && text->getName() == "basic_string";
        if (added) s.default_order = s.hashable = s.number = true;
        s.default_order &= ordered;
        s.hashable &= plain || is_text;
        s.number &= (k->isArithmeticType() && f_.ast.getTypeSize(k) >= 32 && f_.ast.getTypeSize(k) <= 64) || numbers(text);
        if (!added) return id;
        s.file = name, s.loc = f_.where(l), s.was = f_.text(r->getName().str());
        s.end = at.second + static_cast<unsigned>(r->getName().size());
        s.begin = with_scope(f_.sm.getBufferData(at.first), at.second);
        s.arguments = f_.sm.getFileOffset(f_.sm.getExpansionLoc(t.getLAngleLoc())) + 1;
        s.written = static_cast<int>(t.getNumArgs());
        s.fixed = l.isMacroID() || f_.sm.getBufferData(at.first).substr(at.second, r->getName().size()) != r->getName();
        return id;
    }
    static bool numbers(const CXXRecordDecl* pair) {
        if (!pair || !pair->getIdentifier() || pair->getName() != "pair") return false;
        const auto small = [](QualType t) { return !t.isNull() && (t->isSpecificBuiltinType(BuiltinType::Int) || t->isSpecificBuiltinType(BuiltinType::UInt) || t->isSpecificBuiltinType(BuiltinType::Float)); };
        return small(type_arg(pair, 0)) && small(type_arg(pair, 1));
    }

    // The sites in a type as it is written, also through typedefs.
    struct walker : RecursiveASTVisitor<walker> {
        typist& t;
        found all;
        explicit walker(typist& x) : t(x) {}
        bool VisitTemplateSpecializationTypeLoc(TemplateSpecializationTypeLoc l) {
            const auto* r = l.getType()->isDependentType() ? nullptr : record(l.getType());
            if (!r || !t.f_.container(r)) return true;
            if (l.getTypePtr()->isTypeAlias()) return true; // template<class T> using m = std::map<int, T>: the compiler will complain.
            if (const sym s = t.site(l, r)) all.emplace(s, t.key(r));
            return true;
        }
        bool VisitTypedefTypeLoc(TypedefTypeLoc l) {
            const auto* d = l.getTypedefNameDecl();
            if (!t.f_.foreign(d) && d->getTypeSourceInfo()) TraverseTypeLoc(d->getTypeSourceInfo()->getTypeLoc());
            return true;
        }
    };
    found written(TypeLoc l) {
        walker w(*this);
        w.TraverseTypeLoc(l);
        all_.insert(w.all.begin(), w.all.end());
        return w.all;
    }
    found of(const Decl* d) {
        if (!d || f_.foreign(d)) return {};
        if (const auto it = decls_.find(d); it != decls_.end()) return it->second;
        if (!open_.insert(d).second) return {};
        found r;
        if (const auto* b = dyn_cast<BindingDecl>(d)) r = of(b->getDecomposedDecl());
        else if (const auto* f = dyn_cast<FunctionDecl>(d)) {
            if (const auto l = f->getFunctionTypeLoc(); l && !f->getReturnType()->isDependentType()) r = written(l.getReturnLoc());
        } else if (const auto* v = dyn_cast<DeclaratorDecl>(d)) {
            const auto* t = v->getTypeSourceInfo();
            const auto* w = dyn_cast<VarDecl>(v);
            if (t && !t->getType()->getContainedDeducedType()) r = written(t->getTypeLoc());
            else if (w && w->getInit()) r = in(w->getInit());
        }
        open_.erase(d);
        return decls_[d] = r;
    }
    // The sites that decide the types in an expression.
    found in(const Stmt* e) {
        found r;
        const auto put = [&](const found& x) { r.insert(x.begin(), x.end()); };
        if (!e || isa<LambdaExpr>(e)) return r;
        if (const auto* d = dyn_cast<DeclRefExpr>(e)) return of(d->getDecl());
        if (const auto* m = dyn_cast<MemberExpr>(e)) put(of(m->getMemberDecl()));
        if (const auto* c = dyn_cast<ExplicitCastExpr>(e)) put(written(c->getTypeInfoAsWritten()->getTypeLoc()));
        if (const auto* c = dyn_cast<CXXTemporaryObjectExpr>(e)) put(written(c->getTypeSourceInfo()->getTypeLoc()));
        if (const auto* c = dyn_cast<CXXNewExpr>(e); c && c->getAllocatedTypeSourceInfo()) put(written(c->getAllocatedTypeSourceInfo()->getTypeLoc()));
        for (const auto* c : e->children()) put(in(c));
        return r;
    }

    struct operand { found sites; QualType type; };
    // Values pass between these, so container types that they share are the same type.
    void tie(const std::vector<operand>& all) {
        std::map<sym, sym> first;
        for (const auto& o : all) {
            if (o.sites.empty()) continue;
            const auto k = keys(o.type);
            for (const auto& [s, key] : o.sites) if (k.count(key)) {
                const auto [it, added] = first.try_emplace(key, s);
                if (!added && it->second != s) out_.same.emplace(std::min(it->second, s), std::max(it->second, s));
            }
        }
    }
    void alike(const FunctionDecl* a, const FunctionDecl* b) {
        tie({{of(a), a->getReturnType()}, {of(b), b->getReturnType()}});
        for (unsigned i = 0; i < a->getNumParams() && i < b->getNumParams(); ++i) tie({{of(a->getParamDecl(i)), a->getParamDecl(i)->getType()}, {of(b->getParamDecl(i)), b->getParamDecl(i)->getType()}});
    }
    void returns(const FunctionDecl* d, const Stmt* s) {
        if (!s || isa<LambdaExpr>(s)) return;
        if (const auto* r = dyn_cast<ReturnStmt>(s); r && r->getRetValue()) tie({{of(d), d->getReturnType()}, {in(r->getRetValue()), r->getRetValue()->getType()}});
        for (const auto* c : s->children()) returns(d, c);
    }
    void hold(const ValueDecl* d, const std::string& place) {
        const QualType t = d->getType();
        if (t->isReferenceType() || t->isPointerType()) return;
        const auto* outer = f_.container_in(t);
        const sym k = outer ? key(outer) : 0;
        for (const auto& [s, x] : of(d)) out_.holds.emplace(s, f_.text(x == k ? place : place + "[]"));
        // fastset returns small keys as copies, so changes to a mutable member are lost.
        const auto shared = [](const CXXRecordDecl* r) { return r->getIdentifier() && ::in(r->getName(), {"shared_ptr", "weak_ptr"}); };
        if (outer && inside(type_arg(outer, 0), shared))
            for (const auto& [s, x] : of(d)) if (x == k) out_.shares.insert(s);
        if (outer && inside(type_arg(outer, 0), [](const CXXRecordDecl* r) { return llvm::any_of(r->fields(), [](const FieldDecl* m) { return m->isMutable(); }); }))
            for (const auto& [s, x] : of(d)) if (x == k) out_.obstacles.insert({s, against::fast, f_.text("has a key with a mutable member, and the iterators may return copies"), f_.where(d->getLocation())});
    }
    // Whether an object of type t is a class that f is true for, or has one inside.
    template<class F>
    bool inside(QualType t, F f, int depth = 0) {
        if (t.isNull() || depth > 9) return false;
        while (t->isArrayType()) t = QualType(t->getArrayElementTypeNoTypeQual(), 0);
        const auto* r = record(t);
        if (!r || !r->hasDefinition()) return false;
        const auto part = [&](QualType x) { return inside(x, f, depth + 1); };
        if (f_.foreign(r)) return f(r) || (r->getIdentifier() && ::in(r->getName(), {"pair", "tuple", "optional", "variant", "array", "vector", "deque", "list"}) && file::any_type_arg(r, part));
        return f(r) || file::parts(r, part);
    }
    void near(SourceLocation l, const found& sites) {
        if (sites.empty() || l.isInvalid()) return;
        const auto at = f_.sm.getDecomposedLoc(f_.sm.getExpansionLoc(l));
        const sym line = f_.text(out_.text[file_name(at.first)] + ":" + std::to_string(f_.sm.getLineNumber(at.first, at.second)));
        for (const auto& [s, k] : sites) out_.near[line].insert(s);
    }

    // ------------------------------------------- what changes its meaning

    static const Expr* dereferenced(const Expr* e) {
        const auto* o = star(e);
        return o ? o->getArg(0) : nullptr;
    }
    // e, if it is *it.
    static const CXXOperatorCallExpr* star(const Expr* e) {
        for (int i = 0; i < 4; ++i) {
            e = e->IgnoreParenImpCasts();
            if (const auto* w = dyn_cast<FullExpr>(e)) e = w->getSubExpr();
            else if (const auto* c = dyn_cast<CXXConstructExpr>(e); c && c->getNumArgs() == 1) e = c->getArg(0);
        }
        const auto* o = dyn_cast<CXXOperatorCallExpr>(e);
        return o && o->getOperator() == OO_Star && o->getNumArgs() == 1 ? o : nullptr;
    }
    // e may show the order of the containers in it.
    void seen(const Expr* e, SourceLocation l) {
        const auto sites = in(e);
        if (const auto* d = dyn_cast<DeclRefExpr>(e->IgnoreParenImpCasts())) if (const auto* a = d->getDecl()->getType()->getContainedDeducedType(); a && isa<DeducedTemplateSpecializationType>(a)) return; // std::set s{1, 2} stays in std.
        for (const sym k : keys(e->getType())) {
            bool known = false;
            for (const auto& [s, key] : sites) if (key == k) out_.uses_order.emplace(s, f_.where(l)), known = true;
            if (!known) order_of_.emplace(k, f_.where(l)); // Such as a parameter of a template.
        }
    }
    // A use that the fastfast types don't have, or that means something else there.
    void iterates(const Expr* e, const std::string& what, SourceLocation l) {
        const auto sites = in(e);
        const sym w = f_.text(what), at = f_.where(l);
        for (const sym k : keys(e->getType())) {
            bool known = false;
            for (const auto& [s, key] : sites) if (key == k) out_.iterates.emplace(s, w, at), known = true;
            if (!known) iterates_.emplace(k, w, at);
        }
    }
    void lookups(const Expr* me, const std::string& n, const std::vector<const Expr*>& args, const CallExpr* call, SourceLocation l) {
        const bool hint = llvm::any_of(args, [](const Expr* a) { return file::iterator_like(record(a->getType())); });
        if (::in(n, {"insert", "emplace", "insert_or_assign", "try_emplace"})) {
            if (hint && args.size() != 2) iterates(me, n + " at a hint", l);
            else if (hint && n != "insert") iterates(me, n + " at a hint", l);
            else if (hint && !file::iterator_like(record(args[1]->getType()))) iterates(me, n + " at a hint", l);
            else if (call && !unused(call)) iterates(me, "result of " + n, l);
        } else if (n == "erase") {
            if (hint) iterates(me, "erase by iterator", l);
        } else if (!::in(n, {"contains", "count", "size", "empty", "clear", "operator[]", "at", "reserve", "swap", "operator=", "operator==", "operator!="})) iterates(me, n, l);
    }
    // The iterators of fastset and fastmap can go back, but return copies, so the functions
    // of C++17 take them for input iterators. With those, std::prev(s.end()) compiles, and
    // then runs off the end. find_end and sample also do something else for them.
    void goes_back(const FunctionDecl* d, const std::vector<const Expr*>& args, SourceLocation l) {
        if (!d || !d->getIdentifier() || isa<CXXMethodDecl>(d) || file::in_ranges(d->getDeclContext()) || args.empty()) return;
        const auto n = d->getName();
        const bool steps = ::in(n, {"advance", "next"});
        if (!steps && !::in(n, {"prev", "prior", "find_end", "sample"})) return;
        if (steps && (args.size() < 2 || isa<CXXDefaultArgExpr>(args[1]) || never_negative(args[1]))) return;
        for (std::size_t i = 0; i < args.size(); ++i) if (i == 0 || !steps)
            for (const sym k : walks(args[i]->getType())) {
                if (llvm::StringRef(out_.text[k]).starts_with("h ") && !::in(n, {"find_end", "sample"})) continue; // Hash tables only go forward.
                const char* why = steps ? "may go back with std::advance or std::next, which only works with iterators that follow the standard" : "goes back with std::prev or a function like it, which only works with iterators that follow the standard";
                std::set<const Decl*> open;
                if (known(args[i], k, open)) { for (const auto& [s, key] : in(args[i])) if (key == k) out_.obstacles.insert({s, against::fast, f_.text(why), f_.where(l)}); }
                else keyed(k, against::fast, why, l);
            }
    }
    // The containers that an iterator walks through, also inside another iterator.
    std::set<sym> walks(QualType t, int depth = 0) {
        const auto* r = t.isNull() || depth > 5 ? nullptr : record(t.getNonReferenceType());
        if (!r || !r->hasDefinition()) return {};
        std::set<sym> all;
        const auto add = [&](const std::set<sym>& x) { all.insert(x.begin(), x.end()); };
        if (file::in_ranges(r)) { // The iterator of a view, which is a class inside it.
            for (const DeclContext* c = r; c; c = c->getParent()) if (const auto* x = dyn_cast<CXXRecordDecl>(c)) add(keys(QualType(x->getTypeForDecl(), 0)));
        } else if (const sym k = file::iterator_like(r) ? key(r) : 0) add({k});
        else if (f_.foreign(r) && r->isInStdNamespace()) {
            if (file::iterator_like(r) && !r->getName().contains("normal_iterator") && !r->getName().contains("Deque")) add(walks(type_arg(r, 0), depth + 1)); // reverse_iterator
        } else {
            file::any_type_arg(r, [&](QualType a) { return add(walks(a, depth + 1)), false; });
            file::parts(r, [&](QualType a) { return add(walks(a, depth + 1)), false; });
        }
        return all;
    }
    // Whether in(e) has every container with this key that e can come from. A parameter of
    // a template has none, for example.
    bool known(const Stmt* e, sym k, std::set<const Decl*>& open) {
        if (!e) return true;
        const auto decided = [&](const Decl* d, QualType t) {
            if (d && !open.insert(d).second) return true;
            if (!keys(t).count(k) || (d && f_.foreign(d))) return true;
            const auto* v = dyn_cast_or_null<VarDecl>(d);
            if (v && v->getInit() && v->getType()->getContainedDeducedType()) return known(v->getInit(), k, open);
            return llvm::any_of(of(d), [&](const auto& s) { return s.second == k; });
        };
        if (const auto* d = dyn_cast<DeclRefExpr>(e)) return isa<FunctionDecl>(d->getDecl()) || decided(d->getDecl(), d->getType());
        if (const auto* m = dyn_cast<MemberExpr>(e); m && !isa<CXXMethodDecl>(m->getMemberDecl())) return decided(m->getMemberDecl(), m->getType());
        if (const auto* c = dyn_cast<CallExpr>(e)) {
            const auto* d = c->getDirectCallee();
            if (!d || isa<LambdaExpr>(e)) return !keys(c->getType()).count(k);
            if (!f_.foreign(d)) return decided(d, c->getType());
        }
        return llvm::all_of(e->children(), [&](const Stmt* c) { return known(c, k, open); });
    }
    // Whether a count can't be below zero.
    bool never_negative(const Expr* e) {
        e = e->IgnoreParenImpCasts();
        if (e->isValueDependent()) return false;
        if (Expr::EvalResult r; e->EvaluateAsInt(r, f_.ast)) return r.Val.getInt().isNonNegative() && !(e->getType()->isUnsignedIntegerType() && r.Val.getInt().getActiveBits() > 62);
        if (const auto* o = dyn_cast<BinaryOperator>(e); o && (o->isAdditiveOp() || o->isMultiplicativeOp() || o->isShiftOp())) return o->getOpcode() != BO_Sub && never_negative(o->getLHS()) && never_negative(o->getRHS());
        if (isa<UnaryOperator>(e)) return false;
        return e->getType()->isUnsignedIntegerType();
    }
    // Whether a call shows the order of a container.
    void order(const FunctionDecl* d, const Expr* me, const std::vector<const Expr*>& args, const CallExpr* call, SourceLocation l) {
        if (!me) goes_back(d, args, l);
        const std::string n = d ? d->getNameAsString() : "";
        const auto* own = me ? f_.container_in(me->getType()) : nullptr;
        if (own && ::in(n, {"begin", "cbegin", "rbegin", "crbegin", "lower_bound", "upper_bound", "equal_range", "key_comp", "value_comp"})) seen(me, l);
        // The element after the one that was erased.
        if (own && n == "erase" && call && !call->getType()->isIntegerType() && !unused(call)) seen(me, l);
        if (own) lookups(me, n, args, call, l);
        const bool passes = ::in(n, {"move", "forward", "swap", "operator=", "size", "empty", "push_back", "emplace_back"});
        if (!passes) for (const auto* a : args) if (f_.container(record(a->getType()))) {
            seen(a, l);
            if (!own && !::in(n, {"operator==", "operator!="})) iterates(a, "std::" + n, l);
        }
        if (me && f_.following(me->getType()) != file::followed::other && ::in(n, {"operator++", "operator--"})) seen(me, l);
        // A range, or a step from one element to another: s.erase(s.find(a), s.end()), std::next(i).
        std::vector<const Expr*> iterators;
        for (const auto* a : args) if (file::iterator_like(record(a->getType()))) iterators.push_back(a);
        if (::in(n, {"operator==", "operator!=", "swap", "operator=", "make_pair", "make_tuple", "tie", "move", "forward", "addressof"})) return;
        const bool steps = !me && d && !isa<CXXMethodDecl>(d) && !iterators.empty(); // std::next, std::ranges::next, std::advance
        const bool object = d && isa<CXXMethodDecl>(d) && d->getOverloadedOperator() == OO_Call && file::in_ranges(cast<CXXMethodDecl>(d)->getParent());
        if (iterators.size() > 1 || steps || object) for (const auto* a : iterators) seen(a, l);
    }
    bool unused(const Expr* e) {
        const Stmt* child = e;
        for (int i = 0; i < 5; ++i) {
            const auto up = f_.ast.getParents(*child);
            if (up.empty()) return false;
            const auto* s = up[0].get<Stmt>();
            if (!s) return false;
            if (!isa<Expr>(s)) return isa<CompoundStmt>(s) || (isa<IfStmt>(s) && cast<IfStmt>(s)->getCond() != child) || (isa<ForStmt>(s) && cast<ForStmt>(s)->getCond() != child);
            if (!isa<FullExpr, ParenExpr, CXXBindTemporaryExpr>(s) && !(isa<CastExpr>(s) && cast<CastExpr>(s)->getCastKind() == CK_ToVoid)) return false;
            child = s;
        }
        return false;
    }

    // ------------------------------------- what else the types take part in

    void keyed(sym k, against types, const char* why, SourceLocation l) { if (k) keyed_.emplace(k, types, f_.text(why), f_.where(l)); }
    // std::pair<const K, V>, which *it refers to if it is an iterator of a std::map.
    static bool is_element(QualType t) {
        const auto* p = t.isNull() ? nullptr : record(t.getNonReferenceType());
        return p && p->isInStdNamespace() && p->getIdentifier() && p->getName() == "pair" && type_arg(p, 0).isConstQualified();
    }
    // The keys of the maps that it can be from, sorted and unordered.
    std::vector<sym> pair_of(QualType t) {
        if (!is_element(t)) return {};
        const auto* p = record(t.getNonReferenceType());
        const std::string parts = spell(type_arg(p, 0)) + ", " + spell(type_arg(p, 1));
        return {f_.text("t " + parts), f_.text("h " + parts)};
    }
    void halved(QualType element, const char* why, SourceLocation l) { for (const sym k : pair_of(element)) keyed(k, against::fast, why, l); }
    // Whether t was written in the source, or is what a library type calls it, and not deduced.
    bool spelled(QualType t) {
        for (int i = 0; i < 20; ++i) {
            const Type* x = t.getTypePtr();
            if (isa<AutoType, DeducedTemplateSpecializationType, SubstTemplateTypeParmType, DecltypeType, TypeOfType, TypeOfExprType>(x)) return false;
            if (const auto* s = dyn_cast<TemplateSpecializationType>(x)) return !s->isTypeAlias();
            if (const auto* d = dyn_cast<TypedefType>(x); d && f_.foreign(d->getDecl())) return true;
            const QualType next = t.getSingleStepDesugaredType(f_.ast);
            if (next == t) return true;
            t = next;
        }
        return false;
    }
    // Something of type t takes a copy of an element. If the type was deduced from
    // what the fast types' iterators return, it would hold references instead.
    void copied(QualType t, SourceLocation l) {
        if (f_.following(t) != file::followed::other) return; // An iterator names the element's type, but holds none.
        // std::vector<std::decay_t<...>>
        if (const auto* s = t->getAs<TemplateSpecializationType>()) for (const auto& a : s->template_arguments()) if (a.getKind() == TemplateArgument::Type && !a.getAsType()->isDependentType()) copied(a.getAsType(), l);
        if (t->isReferenceType() || !is_element(t) || spelled(t)) return;
        halved(t, "copies an element, which would copy references to its two halves", l);
    }
    // A type is deduced from these: std::optional x = *it, std::make_pair(*it, 1).
    void deduces(const Expr* e) {
        if (const auto* w = dyn_cast<FullExpr>(e)) return deduces(w->getSubExpr());
        if (const auto* i = dyn_cast<ImplicitCastExpr>(e)) return deduces(i->getSubExpr());
        if (const auto* i = dyn_cast<InitListExpr>(e)) for (const auto* x : i->inits()) deduces(x);
        if (const auto* i = dyn_cast<CXXStdInitializerListExpr>(e)) return deduces(i->getSubExpr());
        if (const auto* m = dyn_cast<MaterializeTemporaryExpr>(e)) return deduces(m->getSubExpr());
        if (const auto* c = dyn_cast<CXXConstructExpr>(e)) for (const auto* a : c->arguments()) deduces(a);
        if (const auto* c = dyn_cast<CXXFunctionalCastExpr>(e)) return deduces(c->getSubExpr());
        halved(e->getType(), "copies an element, which would copy references to its two halves", e->getExprLoc());
    }
    // What the library gets. Its functions deduce types too, and std::any remembers them.
    void handed_over(const FunctionDecl* d, const Expr* me, const std::vector<const Expr*>& args) {
        const auto n = d->getNameAsString();
        const auto* m = dyn_cast<CXXMethodDecl>(d);
        const bool any = (m && m->getParent()->getIdentifier() && m->getParent()->getName() == "any") || n == "make_any" || n == "any_cast";
        for (const auto* a : args) {
            if (any) for (const sym k : keys(a->getType())) keyed(k, against::all, "is put into a std::any, which is read by type", a->getExprLoc());
            if (any || (!m && !::in(n, {"get", "forward", "move", "as_const", "invoke", "apply", "swap"}))) halved(a->getType(), "copies an element, which would copy references to its two halves", a->getExprLoc());
        }
        if (n == "any_cast") for (const sym k : keys(d->getReturnType())) keyed(k, against::all, "is read from a std::any by type", d->getLocation());
        (void)me;
    }
    // The template arguments that picked a specialisation of the program.
    void chosen(const TemplateArgumentList& args, SourceLocation l) {
        for (const auto& a : args.asArray()) if (a.getKind() == TemplateArgument::Type) for (const sym k : keys(a.getAsType())) keyed(k, against::all, "is the reason for the choice of a specialisation", l);
    }
    // Whether a type in a template says std::map<...> or the like, also as an argument.
    bool names_container(QualType t) {
        const auto* s = t->getAs<TemplateSpecializationType>();
        if (!s) return false;
        const auto* c = dyn_cast_or_null<ClassTemplateDecl>(s->getTemplateName().getAsTemplateDecl());
        if (c && c->isInStdNamespace() && ::in(c->getName(), {"set", "multiset", "map", "multimap", "unordered_set", "unordered_multiset", "unordered_map", "unordered_multimap"})) return true;
        return llvm::any_of(s->template_arguments(), [&](const TemplateArgument& a) { return a.getKind() == TemplateArgument::Type && names_container(a.getAsType().getNonReferenceType()); });
    }
    // template<class K, class V> void show(const std::map<K, V>&), which would lose to another overload.
    void overloaded(const FunctionDecl* d, SourceLocation l) {
        const auto* t = d->getPrimaryTemplate();
        if (!t) return;
        while (t->getInstantiatedFromMemberTemplate()) t = t->getInstantiatedFromMemberTemplate();
        const auto* pattern = t->getTemplatedDecl();
        for (unsigned i = 0; i < pattern->getNumParams() && i < d->getNumParams(); ++i) {
            QualType p = pattern->getParamDecl(i)->getType().getNonReferenceType();
            while (p->isPointerType()) p = p->getPointeeType();
            if (!p->isDependentType() || !names_container(p)) continue;
            const auto changes = of(d->getParamDecl(i)); // Those that will change with the container.
            for (const sym k : keys(d->getParamDecl(i)->getType()))
                if (llvm::none_of(changes, [&](const auto& s) { return s.second == k; })) keyed(k, against::all, "is passed to a template for the containers of std", l);
        }
    }
    // Code that is not among the files was compiled for the types of std.
    void given(const FunctionDecl* d, const Expr* me, const std::vector<const Expr*>& args, SourceLocation l) {
        if (d->hasBody() || d->isImplicit() || d->isDefaulted() || d->isPureVirtual()) return;
        const sym id = f_.text(f_.id(d));
        const auto all = [&](const found& sites) { for (const auto& [s, k] : sites) out_.given.emplace(id, s, f_.where(l)); };
        for (const auto* p : d->parameters()) if (!keys(p->getType()).empty()) all(of(p));
        if (!keys(d->getReturnType()).empty()) all(of(d));
        for (const auto* a : args) if (!keys(a->getType()).empty()) all(in(a));
        if (me && !keys(me->getType()).empty()) all(in(me));
    }
    // if constexpr (std::is_same_v<T, std::map<int, int>>)
    void compared() {
        for (const auto* n : f_.ast.getTranslationUnitDecl()->lookup(&f_.ast.Idents.get("std"))) if (const auto* space = dyn_cast<NamespaceDecl>(n)) for (const char* name : {"is_same", "is_same_v"})
            for (const auto* d : space->getPrimaryContext()->lookup(&f_.ast.Idents.get(name))) {
                const auto look = [&](const auto* s) {
                    const auto& args = s->getTemplateArgs();
                    const auto l = s->getPointOfInstantiation();
                    if (args.size() != 2 || l.isInvalid() || f_.in_system_header(l)) return;
                    if (!keys(args[0].getAsType()).empty() && spell(args[0].getAsType()) == spell(args[1].getAsType())) chosen(args, l);
                };
                if (const auto* t = dyn_cast<ClassTemplateDecl>(d)) for (const auto* s : t->specializations()) look(s);
                if (const auto* t = dyn_cast<VarTemplateDecl>(d)) for (const auto* s : t->specializations()) look(s);
            }
    }

    // ----------------------------------------------------------- algorithms

    // std::sort over plain numbers that lie next to each other.
    void algorithm(const CallExpr* c, const FunctionDecl* d) {
        const auto* space = dyn_cast<NamespaceDecl>(d->getDeclContext()->getRedeclContext());
        if (!d->getIdentifier() || !space || !d->isInStdNamespace() || !c->getNumArgs() || space->getName() == "ranges") return;
        const auto* callee = dyn_cast<DeclRefExpr>(c->getCallee()->IgnoreParenImpCasts());
        if (!callee || callee->getLocation().isMacroID() || callee->hasExplicitTemplateArgs()) return;
        int ranges = 0;
        for (const auto* a : c->arguments()) {
            QualType t = a->getType().getNonReferenceType();
            if (undefined(a)) return;
            if (const auto* r = record(t)) {
                if (r->getIdentifier() && in_order(r)) continue;
                if (!r->getIdentifier() || !::in(r->getName(), {"__normal_iterator", "__wrap_iter"})) { if (file::iterator_like(r)) return; continue; }
                t = type_arg(r, 0);
            }
            if (t.isNull() || !t->isPointerType()) continue;
            t = t->getPointeeType();
            if (!t->isArithmeticType() || t->isBooleanType()) return;
            ++ranges;
        }
        if (ranges < 2) return;
        if (d->getName() == "sort" && c->getNumArgs() == 3 && !in_order(record(c->getArg(2)->getType()))) return;
        algorithm_at(callee, d->getName().str());
    }
    // With what is written before the name: std::, ::std::ranges::, or an alias of such a namespace.
    void algorithm_at(const DeclRefExpr* callee, const std::string& ours) {
        if (callee->getBeginLoc().isMacroID()) return;
        const auto begin = f_.sm.getDecomposedLoc(callee->getBeginLoc()), at = f_.sm.getDecomposedLoc(callee->getLocation());
        const sym name = file_name(at.first);
        if (name && begin.first == at.first) out_.algorithms.insert({name, begin.second, at.second + static_cast<unsigned>(callee->getDecl()->getName().size()), f_.text(ours)});
    }

    // The same for std::ranges::sort, which is an object with a call operator. Its elements
    // must be numbers too, and what else it is given must be something that ours can use.
    // Otherwise ours would only call std's.
    void range_algorithm(const CXXOperatorCallExpr* c) {
        const auto* callee = dyn_cast<DeclRefExpr>(c->getArg(0)->IgnoreParenImpCasts());
        const auto* object = callee ? dyn_cast<VarDecl>(callee->getDecl()) : nullptr;
        if (!object || !object->getIdentifier() || callee->getLocation().isMacroID() || !in_std_ranges(object->getDeclContext())) return;
        const auto name = object->getName();
        const bool sorts = ::in(name, {"sort", "stable_sort", "partial_sort", "nth_element"});
        const bool takes_order = sorts || ::in(name, {"lower_bound", "upper_bound", "equal_range", "binary_search", "min_element", "max_element", "minmax_element"});
        bool takes_function = ::in(name, {"count_if", "copy_if", "remove_copy_if", "remove_if", "partition", "stable_partition", "partition_copy", "transform"});
        if (dangling(c->getType())) return; // Ours leaves temporaries whose iterators are returned to std.
        QualType all;
        std::vector<QualType> keys, orders, iterators(c->getNumArgs()); // Null for what isn't an iterator.
        int ends = 0;
        const auto numbers = [&](QualType t, int n) {
            if (t.isNull() || t.isVolatileQualified() || !t->isArithmeticType() || t->isBooleanType()) return false;
            t = t.getCanonicalType().getUnqualifiedType();
            const auto size = f_.ast.getTypeSize(t);
            if (size > 64 || (size == 8 && sorts) || (!all.isNull() && t != all)) return false;
            all = t, ends += n;
            return true;
        };
        for (unsigned i = 1; i < c->getNumArgs(); ++i) {
            const auto* a = c->getArg(i);
            if (isa<CXXDefaultArgExpr>(a)) continue;
            // Braces only fit std's own operator.
            const auto at = f_.sm.getDecomposedLoc(f_.sm.getFileLoc(a->getBeginLoc()));
            if (f_.sm.getBufferData(at.first).substr(at.second).starts_with("{")) return;
            const QualType t = a->getType().getNonReferenceType();
            if (t->isArithmeticType()) {
                if (packed(a) || undefined(a)) return;
                keys.push_back(t.getCanonicalType().getUnqualifiedType());
                continue;
            }
            if (const auto* array = f_.ast.getAsArrayType(t)) {
                if (!numbers(array->getElementType(), 2)) return;
                continue;
            }
            if (t->isPointerType() && !t->isFunctionPointerType()) {
                if (!numbers(t->getPointeeType(), 1)) return;
                iterators[i] = t.getCanonicalType().getUnqualifiedType();
                continue;
            }
            const auto* r = record(t);
            if (r && r->getIdentifier() && r->isInStdNamespace() && ::in(r->getName(), {"vector", "array", "basic_string", "basic_string_view", "span"})) {
                if (!numbers(type_arg(r, 0), 2)) return;
                continue;
            }
            if (file::iterator_like(r) || (r && r->getIdentifier() && r->getName() == "__wrap_iter")) {
                const QualType p = ::in(r->getName(), {"__normal_iterator", "__wrap_iter"}) ? type_arg(r, 0) : QualType();
                if (p.isNull() || !p->isPointerType() || !numbers(p->getPointeeType(), 1)) return;
                iterators[i] = t.getCanonicalType().getUnqualifiedType();
                continue;
            }
            if (takes_order && r && r->getIdentifier() && ::in(r->getName(), {"less", "greater"}) && (r->isInStdNamespace() || in_std_ranges(r->getDeclContext()))) {
                orders.push_back(type_arg(r, 0)); // Null for std::ranges::less.
                continue;
            }
            if (!takes_function || (!r && !t->isFunctionType() && !t->isFunctionPointerType())) return;
            takes_function = false; // The next one is a projection.
        }
        if (ends < 2 || !same_ends(name, iterators) || !known_keys(name, keys, all)) return;
        for (QualType o : orders) if (!o.isNull() && !o->isVoidType() && o.getCanonicalType().getUnqualifiedType() != all) return;
        algorithm_at(callee, "ranges::" + name.str());
    }
    // Ours takes no v.begin() with v.cend().
    static bool same_ends(llvm::StringRef name, const std::vector<QualType>& iterators) {
        const auto differ = [&](std::size_t i) {
            return i + 1 < iterators.size() && !iterators[i].isNull() && !iterators[i + 1].isNull() && iterators[i] != iterators[i + 1];
        };
        if (differ(1)) return false;
        if (::in(name, {"partial_sort", "nth_element", "inplace_merge", "rotate", "rotate_copy"})) return iterators[1].isNull() || !differ(2);
        if (::in(name, {"search", "find_end", "find_first_of", "equal", "includes", "lexicographical_compare", "mismatch", "merge", "set_union", "set_intersection",
                        "set_difference", "set_symmetric_difference", "swap_ranges", "partial_sort_copy", "transform"})) return !differ(3);
        return true;
    }
    // Whether ours compares the elements with keys of these types, or stores them.
    bool known_keys(llvm::StringRef name, std::vector<QualType> keys, QualType all) const {
        if (name == "search_n" && keys.size() > 1) keys.erase(keys.begin()); // How many.
        if (std::any_of(keys.begin(), keys.end(), [&](QualType k) { return k != keys[0]; })) return false;
        const bool same = ::in(name, {"fill", "search_n", "replace_copy", "replace_copy_if"});
        const bool bound = ::in(name, {"lower_bound", "upper_bound", "equal_range", "binary_search"});
        return std::all_of(keys.begin(), keys.end(), [&](QualType k) {
            if (k == all) return true;
            if (same || (k->isFloatingType() && all->isIntegerType()) || f_.ast.getTypeSize(k) > 64) return false;
            // An order in which negative elements come last is left to std.
            const auto size = f_.ast.getTypeSize(k);
            return !bound || !all->isIntegerType() || !(k->isBooleanType() || (all->isSignedIntegerType() && k->isUnsignedIntegerType() && size >= 32 && size >= f_.ast.getTypeSize(all)));
        });
    }
    // Ours takes keys by reference, which GCC refuses for a field of a packed struct.
    static bool packed(const Expr* e) {
        for (const auto* m = dyn_cast<MemberExpr>(e->IgnoreParenImpCasts()); m; m = dyn_cast<MemberExpr>(m->getBase()->IgnoreParenImpCasts()))
            if (const auto* d = m->getMemberDecl(); d->hasAttr<PackedAttr>() || cast<Decl>(d->getDeclContext())->hasAttr<PackedAttr>()) return true;
        return false;
    }
    // A constant that a class declares but no file defines here. std's versions are small
    // enough to need no address of it, and with ours the program may not link.
    static bool undefined(const Expr* e) {
        e = e->IgnoreParenImpCasts();
        const ValueDecl* d = nullptr;
        if (const auto* r = dyn_cast<DeclRefExpr>(e)) d = r->getDecl();
        else if (const auto* m = dyn_cast<MemberExpr>(e)) d = m->getMemberDecl();
        const auto* v = dyn_cast_or_null<VarDecl>(d);
        return v && v->isStaticDataMember() && !v->getDefinition();
    }
    // std::ranges::dangling, or a result with one, such as in_out_result.
    static bool dangling(QualType t) {
        const auto* r = record(t);
        if (!r || !r->getIdentifier() || !in_std_ranges(r->getDeclContext())) return false;
        if (r->getName() == "dangling") return true;
        const auto* s = dyn_cast<ClassTemplateSpecializationDecl>(r);
        return s && std::any_of(s->getTemplateArgs().asArray().begin(), s->getTemplateArgs().asArray().end(), [](const TemplateArgument& a) { return a.getKind() == TemplateArgument::Type && dangling(a.getAsType()); });
    }
    static bool in_std_ranges(const DeclContext* c) {
        c = c->getRedeclContext();
        while (const auto* n = dyn_cast<NamespaceDecl>(c)) {
            if (!n->isInline()) return n->getIdentifier() && n->getName() == "ranges" && n->isInStdNamespace();
            c = n->getParent()->getRedeclContext();
        }
        return false;
    }
    static bool in_order(const CXXRecordDecl* r) { return r && r->isInStdNamespace() && r->getIdentifier() && ::in(r->getName(), {"less", "greater"}); }
};

} // namespace

void collect_types(file& f) {
    typist t(f);
    t.TraverseDecl(f.ast.getTranslationUnitDecl());
    t.finish();
}
