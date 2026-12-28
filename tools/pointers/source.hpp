// What both readers of the source (collect.cpp and types.cpp) need to know about
// declarations and types.
#pragma once

#include "collect.hpp"

#include <clang/AST/ASTContext.h>
#include <clang/AST/DeclCXX.h>
#include <clang/AST/DeclTemplate.h>
#include <clang/AST/PrettyPrinter.h>
#include <clang/Basic/SourceManager.h>
#include <clang/Index/USRGeneration.h>
#include <llvm/ADT/DenseMap.h>
#include <llvm/ADT/STLExtras.h>
#include <llvm/ADT/SmallString.h>
#include <llvm/Support/Path.h>

#include <algorithm>
#include <optional>

using namespace clang;

inline bool in(llvm::StringRef name, std::initializer_list<llvm::StringRef> list) { return llvm::is_contained(list, name); }

inline void add(loans& to, const loans& from) {
    if (from.empty()) return;
    loans both;
    std::set_union(to.begin(), to.end(), from.begin(), from.end(), std::back_inserter(both));
    to = std::move(both);
}

inline const CXXRecordDecl* record(QualType t) {
    if (t.isNull()) return nullptr;
    t = t.getNonReferenceType();
    const CXXRecordDecl* r = t->getAsCXXRecordDecl();
    return r && r->hasDefinition() ? r->getDefinition() : r;
}
inline const TemplateArgumentList* template_args(const CXXRecordDecl* r) {
    const auto* s = dyn_cast_or_null<ClassTemplateSpecializationDecl>(r);
    return s ? &s->getTemplateArgs() : nullptr;
}
inline QualType type_arg(const CXXRecordDecl* r, unsigned i) {
    const auto* a = template_args(r);
    return a && a->size() > i && a->get(i).getKind() == TemplateArgument::Type ? a->get(i).getAsType() : QualType();
}
inline std::string usr(const Decl* d) {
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
