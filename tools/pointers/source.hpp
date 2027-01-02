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
// Clang keeps {1, 2} as written and with conversions. Reading both would double the
// time with each pair of braces inside another.
inline InitListExpr* converted(InitListExpr* l) { return !l->isSemanticForm() && l->getSemanticForm() ? l->getSemanticForm() : l; }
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
    llvm::DenseMap<const Decl*, std::string> ids;
    llvm::DenseMap<FileID, bool> own; // System headers in the program's folder.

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
    // Names a declaration for the whole program. Two files may each have a static
    // function, or a main, with the same name.
    const std::string& id(const Decl* d) {
        d = d->getCanonicalDecl();
        if (const auto it = ids.find(d); it != ids.end()) return it->second;
        std::string s = usr(d);
        const auto* n = dyn_cast<NamedDecl>(d);
        const auto* f = dyn_cast<FunctionDecl>(d);
        if ((n && !n->isExternallyVisible()) || (f && f->isMain())) s += "@" + text_of(d->getLocation());
        return ids[d] = std::move(s);
    }
    // Not part of the program: the standard library and other system headers. Some
    // programs mark their own headers as such, with a pragma or -isystem.
    bool in_system_header(SourceLocation l) {
        l = sm.getExpansionLoc(l);
        if (!sm.isInSystemHeader(l)) return false;
        const auto [it, added] = own.try_emplace(sm.getFileID(l), false);
        if (added && opts.root.size() > 1) {
            llvm::SmallString<256> path(sm.getFilename(l));
            sm.getFileManager().makeAbsolutePath(path);
            llvm::sys::path::remove_dots(path, true);
            it->second = path.str().starts_with(opts.root);
        }
        return !it->second;
    }
    bool foreign(const Decl* d) { return d->getLocation().isInvalid() || in_system_header(d->getLocation()); }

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
        else if (n == "priority_queue") f = family::priority_queue;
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
        return (n.contains("iterator") || n.contains("Iterator")) && !in(n, {"istream_iterator", "ostream_iterator", "istreambuf_iterator", "ostreambuf_iterator"});
    }
    // In std::ranges, or a class inside one of those.
    static bool in_ranges(const CXXRecordDecl* r) { return in_ranges(r->getDeclContext()); }
    static bool in_ranges(const DeclContext* c) {
        for (; c; c = c->getParent())
            if (const auto* n = dyn_cast<NamespaceDecl>(c); n && n->getIdentifier() && in(n->getName(), {"ranges", "views"})) return true;
        return false;
    }
    template<class F>
    static bool any_type_arg(const CXXRecordDecl* r, F f) {
        const auto* args = template_args(r);
        if (args) for (const auto& a : args->asArray()) {
            if (a.getKind() == TemplateArgument::Type && f(a.getAsType())) return true;
            if (a.getKind() == TemplateArgument::Pack)
                for (const auto& b : a.pack_elements()) if (b.getKind() == TemplateArgument::Type && f(b.getAsType())) return true;
        }
        return false;
    }
    // Whether a value of this type can point to an element of a container.
    bool carries(QualType t, int depth = 0) {
        if (t.isNull()) return false;
        if (t->isReferenceType()) return true;
        t = t.getCanonicalType().getUnqualifiedType();
        if (t->isPointerType()) return !t->getPointeeType()->isFunctionType();
        if (t->isMemberPointerType()) return false;
        if (t->isArrayType()) return carries(QualType(t->getArrayElementTypeNoTypeQual(), 0), depth);
        const auto* r = record(t);
        if (!r) return false;
        if (depth > 8) return true;
        if (const auto it = carrying.find(t.getTypePtr()); it != carrying.end()) return it->second;
        carrying[t.getTypePtr()] = false; // For types that contain themselves, by way of a container.
        const auto part = [&](QualType a) { return carries(a, depth + 1); };
        bool yes = r->isLambda();
        if (!yes && foreign(r)) {
            const llvm::StringRef n = r->getIdentifier() ? r->getName() : "";
            const bool standard = r->isInStdNamespace();
            yes = iterator_like(r) || in_ranges(r) || in(n, {"reference_wrapper", "span", "basic_string_view", "initializer_list", "function", "move_only_function", "any", "shared_ptr", "weak_ptr",
                                                             "thread", "jthread", "future", "shared_future", "promise", "packaged_task", "coroutine_handle", "_Bind", "_Bind_result", "exception_ptr"});
            if (!yes && n == "unique_ptr") {
                // Something else than the element itself, which it would delete.
                const auto to = type_arg(r, 0);
                const auto* x = record(to);
                yes = to.isNull() || to->isVoidType() || (x && x->hasDefinition() && x->isPolymorphic()) || carries(type_arg(r, 1), depth + 1);
                // With another deleter, it may point to anything.
                const auto* with = record(type_arg(r, 1));
                yes |= !with || !with->getIdentifier() || with->getName() != "default_delete";
            }
            yes = yes || any_type_arg(r, part);
            // Something else that is not known to own what it points to: bitset::reference, atomic_ref.
            if (!yes && !(standard && owner(r))) yes = r->hasDefinition() ? parts(r, part) : !standard;
        } else if (!yes) yes = r->hasDefinition() && parts(r, part);
        return carrying[t.getTypePtr()] = yes;
    }
    // Whether a class of the library holds only its own values, or its type says what it points to.
    static bool owner(const CXXRecordDecl* r) {
        if (!r->getIdentifier()) return false;
        const auto n = r->getName();
        if (n.ends_with("stream") || n.ends_with("buf") || n.ends_with("_error") || n.contains("mutex") || n.contains("exception")) return true;
        return in(n, {"basic_string", "vector", "deque", "list", "forward_list", "set", "multiset", "map", "multimap", "unordered_set", "unordered_multiset", "unordered_map", "unordered_multimap",
                      "queue", "stack", "priority_queue", "pair", "tuple", "optional", "variant", "array", "atomic", "unique_ptr", "allocator", "basic_regex", "regex_traits", "locale", "error_code", "error_condition",
                      "type_index", "valarray", "path", "directory_entry", "directory_iterator", "recursive_directory_iterator", "condition_variable", "condition_variable_any", "source_location"});
    }
    template<class F>
    static bool parts(const CXXRecordDecl* r, F f) {
        for (const auto* x : r->fields()) if (f(x->getType())) return true;
        for (const auto& b : r->bases()) if (f(b.getType())) return true;
        return false;
    }
    // Whether an object of type t has one of type of inside it, by value, or is one.
    // Something that a unique_ptr owns counts, since nothing else owns it.
    bool contains(QualType t, QualType of, int depth = 0) {
        if (t.isNull() || of.isNull()) return false;
        t = t.getNonReferenceType().getCanonicalType().getUnqualifiedType();
        of = of.getNonReferenceType().getCanonicalType().getUnqualifiedType();
        if (t == of) return true;
        if (depth > 6 || t->isPointerType()) return false;
        if (t->isArrayType()) return contains(QualType(t->getArrayElementTypeNoTypeQual(), 0), of, depth + 1);
        const auto* r = record(t);
        if (!r || !r->hasDefinition()) return false;
        if (const auto* o = record(of); o && o->hasDefinition() && (r->isDerivedFrom(o) || o->isDerivedFrom(r))) return true;
        if (iterator_like(r) || (r->getIdentifier() && in(r->getName(), {"shared_ptr", "weak_ptr", "reference_wrapper", "span", "function"}))) return false;
        const auto part = [&](QualType a) { return !a->isReferenceType() && contains(a, of, depth + 1); };
        if (any_type_arg(r, part)) return true;
        return (!foreign(r) || !r->isInStdNamespace()) && parts(r, part);
    }
    // Whether something of type t could refer to a variable of type to.
    bool refers(QualType t, QualType to, int depth = 0) {
        if (t.isNull() || depth > 6) return !t.isNull();
        t = t.getCanonicalType();
        if (t->isReferenceType() || t->isPointerType()) {
            const auto p = t->getPointeeType();
            return !p->isFunctionType() && (p->isVoidType() || contains(to, p) || (!p->isBuiltinType() && refers(p, to, depth + 1)));
        }
        if (t->isArrayType()) return refers(QualType(t->getArrayElementTypeNoTypeQual(), 0), to, depth + 1);
        const auto* r = record(t);
        if (!r || !r->hasDefinition()) return false;
        if (r->isLambda()) return true;
        const llvm::StringRef n = r->getIdentifier() ? r->getName() : "";
        if (foreign(r) && in(n, {"function", "any", "move_only_function", "thread", "jthread", "_Bind", "packaged_task"})) return true;
        if (n == "reference_wrapper" || n == "span") return contains(to, type_arg(r, 0));
        const auto part = [&](QualType a) { return refers(a, to, depth + 1); };
        return any_type_arg(r, part) || (!foreign(r) && parts(r, part));
    }
    // What an iterator or pointer of this type points to. Null if that is not known.
    static QualType pointee(QualType t) {
        t = t.getNonReferenceType().getCanonicalType();
        if (t->isPointerType()) return t->getPointeeType();
        const auto* r = record(t);
        if (!iterator_like(r)) return {};
        const auto a = type_arg(r, 0);
        if (a.isNull()) return {};
        return a->isPointerType() || iterator_like(record(a)) ? pointee(a) : a;
    }
    // What the fast types return when an iterator of this type is dereferenced.
    enum class followed { other, reference, references_to_parts, copy };
    followed following(QualType t) {
        const auto* r = record(t);
        if (!iterator_like(r)) return followed::other;
        const auto n = r->getName();
        const bool hashed = n.contains("Node") || n.contains("hash"), tree = n.contains("tree") || n.contains("map_");
        if (!hashed && !tree) return followed::other;
        const auto* e = record(type_arg(r, 0));
        if (n.contains("map_") || (e && e->getIdentifier() && e->getName() == "pair" && type_arg(e, 0).isConstQualified())) return followed::references_to_parts;
        return tree && remembered(type_arg(r, 0)) ? followed::copy : followed::reference;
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
        i.canon = text(canon(c));
        i.alias = t->isReferenceType() || t->isPointerType();
        i.constant = !i.alias && t.isConstQualified();
        i.multi = c->getName().contains("multi");
        i.remembers = remembered(type_arg(c, 0));
    }
    std::string canon(const CXXRecordDecl* r) { return QualType(r->getTypeForDecl(), 0).getCanonicalType().getUnqualifiedType().getAsString(policy); }
    std::string function_key(const DeclContext* c) {
        while (c && !isa<FunctionDecl>(c)) c = c->getParent();
        return c ? id(cast<FunctionDecl>(c)) : "";
    }
    std::string key(const VarDecl* v) {
        if (const auto* p = dyn_cast<ParmVarDecl>(v); p && (v->getType()->isReferenceType() || v->getType()->isPointerType()))
            return "p:" + std::to_string(p->getFunctionScopeIndex() + 1) + ":" + function_key(v->getDeclContext());
        if (!v->isLocalVarDeclOrParm()) return "g:" + id(v);
        // What a lambda captured lasts from one call to the next, like a static variable.
        return (v->hasLocalStorage() && !v->isInitCapture() ? "v:" : "g:") + function_key(v->getDeclContext()) + "#" + v->getNameAsString() + "@" + text_of(v->getLocation());
    }
    std::string text_of(SourceLocation l) { return out.text[where(l)]; }
};
