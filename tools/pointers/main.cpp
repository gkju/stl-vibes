// Tells for each std::set and std::map of a program, and the unordered ones,
// whether it relies on elements staying where they are. See README.md.
#include "arguments.hpp"
#include "collect.hpp"
#include "header.hpp"
#include "link.hpp"
#include "rewrite.hpp"

#include <clang/Tooling/ArgumentsAdjusters.h>
#include <clang/Tooling/CompilationDatabase.h>
#include <clang/Tooling/Tooling.h>
#include <llvm/Support/CommandLine.h>
#include <llvm/Support/FileSystem.h>
#include <llvm/Support/JSON.h>
#include <llvm/Support/MemoryBuffer.h>
#include <llvm/Support/Path.h>
#include <llvm/Support/raw_ostream.h>

#include <algorithm>
#include <atomic>
#include <mutex>
#include <thread>

using namespace clang::tooling;
namespace cl = llvm::cl;

namespace {

cl::OptionCategory category("element-pointers");
cl::list<std::string> sources(cl::Positional, cl::desc("[source files] [-- compiler flags]"), cl::cat(category));
cl::opt<std::string> build("p", cl::desc("Folder with compile_commands.json"), cl::cat(category));
cl::opt<bool> json("json", cl::desc("Print JSON"), cl::cat(category));
cl::opt<bool> everything("all", cl::desc("Print every place, not only the first three per container"), cl::cat(category));
cl::opt<bool> strict("strict", cl::desc("Exit with status 1 unless every container may use a fast type"), cl::cat(category));
cl::opt<unsigned> jobs("j", cl::Prefix, cl::desc("Files to read at once (default: one per core)"), cl::init(0), cl::cat(category));
cl::opt<std::string> root("root", cl::desc("The program's source folder. Paths are relative to it, and files outside of it are never changed (default: what CMake wrote in the build folder)"), cl::cat(category));
cl::list<std::string> also("container", cl::desc("Another template to treat like the one in std with the same name, such as boost::container::map"), cl::cat(category));
cl::opt<bool> show("rewrite", cl::desc("Print a patch that uses this library's containers and algorithms"), cl::cat(category));
cl::opt<bool> apply("apply", cl::desc("Like --rewrite, but change the files"), cl::cat(category));
cl::opt<std::string> report_file("report", cl::desc("With --rewrite or --apply, also write what --json prints to this file, with the chosen types"), cl::value_desc("file"), cl::cat(category));
cl::opt<std::string> backup("backup", cl::desc("With --apply, first copy each file that changes to this folder"), cl::value_desc("folder"), cl::cat(category));
cl::list<std::string> leave("leave", cl::desc("Don't change this file or folder of the source folder, such as a copy of another project"), cl::value_desc("path"), cl::cat(category));
cl::list<std::string> accept("accept", cl::desc("Let this container move its elements, although the tool is not sure: its name, or file:line"), cl::cat(category));
cl::opt<bool> stable_only("stable-only", cl::desc("Use only containers whose elements stay in place, like those in std"), cl::cat(category));
cl::opt<bool> stable_in_std("keep-std", cl::desc("Leave containers that need elements to stay in place in std"), cl::cat(category));
cl::opt<bool> pick("pick", cl::desc("Use a hash table where the order of a sorted container is never seen"), cl::cat(category));
cl::opt<bool> tuned("tuned", cl::desc("pogo++, step 1: give number sets and maps a name, so that tools/profile can record them"), cl::cat(category));
cl::opt<std::string> measured("measured", cl::desc("pogo++, step 2: use the types that were fastest in what tools/profile --json wrote about a program changed with --tuned"), cl::value_desc("file"), cl::cat(category));
cl::opt<std::string> vibes("vibes", cl::desc("Folder with vibes/fastset.hpp (default: the one next to this tool's source)"), cl::init(VIBES_INCLUDE), cl::cat(category));

struct printer {
    const facts& a;
    const std::map<sym, report>& reports;
    const std::string& text(sym s) const { return a.text[s]; }

    // What takes the place of a container, or nothing if we have no fast version.
    std::string fast(const place_info& i) const {
        if (i.multi) return "";
        switch (i.kind) {
        case family::ordered_set: return "vibes::fastset";
        case family::ordered_map: return "vibes::fastmap";
        case family::unordered_set: return "vibes::fast_unordered_set";
        case family::unordered_map: return "vibes::fast_unordered_map";
        case family::priority_queue: return "";
        }
        return "";
    }
    std::string thing(const finding& f) const {
        std::string s = f.iterator ? "iterator" : "pointer or reference";
        s += " from " + text(f.how);
        if (f.holder) s += ", in '" + text(f.holder) + "'";
        return s;
    }
    void note(sym at, const std::string& s) const { llvm::outs() << (at ? text(at) : "?") << ": note: " << s << "\n"; }
    static sym top(const std::map<sym, sym>& up, sym s) {
        for (auto it = up.find(s); it != up.end() && it->second != s; it = up.find(s)) s = it->second;
        return s;
    }
    // One for each group of places in the source that write the type of this container.
    std::set<sym> sites_of(sym key, std::map<sym, sym>& up) const {
        if (up.empty()) for (const auto& [x, y] : a.same) if (a.sites.count(x) && a.sites.count(y)) if (const sym p = top(up, x), q = top(up, y); p != q) up[p] = q;
        std::set<sym> mine;
        for (const auto& [s, k] : a.holds) if (k == key) mine.insert(top(up, s));
        return mine;
    }
    void explain(const std::set<finding>& all) const {
        std::size_t n = 0;
        for (const auto& f : all) {
            if (n++ == 3 && !everything) {
                llvm::outs() << "  ... and " << all.size() - 3 << " more, shown by --all\n";
                break;
            }
            note(f.taken, thing(f));
            if (f.kept) note(f.kept_at, "is kept in '" + text(f.kept) + "'");
            else if (f.through) note(f.called_at, "calls " + text(f.through) + ", which may change the container (" + text(f.change) + " at " + text(f.change_at) + ")");
            else note(f.change_at, text(f.change) + (text(f.change) == "operator[]" ? " may insert an element; at() would not" : " may change the container"));
            if (f.use && !f.kept) note(f.use, "used again here");
        }
    }
    // Code that would mean something else with the fast type, without an error.
    std::set<std::pair<sym, sym>> before_switching(sym key, std::map<sym, sym>& up) const {
        const auto mine = sites_of(key, up);
        std::set<std::pair<sym, sym>> r;
        for (const auto* all : {&a.obstacles, &a.copied}) for (const auto& o : *all)
            if (o.types == against::fast && mine.contains(top(up, o.site))) r.emplace(o.loc, o.why);
        return r;
    }
    void human() const {
        std::map<sym, sym> up;
        std::map<verdict, int> count;
        int none = 0;
        std::vector<std::pair<sym, const report*>> order;
        for (const auto& [k, r] : reports) order.emplace_back(k, &r);
        const auto place = [&](sym k) {
            const auto& s = text(a.places.at(k).loc);
            const auto c = s.rfind(':'), l = s.rfind(':', c - 1);
            return std::make_tuple(s.substr(0, l), std::atoi(s.c_str() + l + 1), std::atoi(s.c_str() + c + 1), text(k));
        };
        std::sort(order.begin(), order.end(), [&](const auto& x, const auto& y) { return place(x.first) < place(y.first); });
        for (const auto& [k, r] : order) {
            const auto& i = a.places.at(k);
            r->answer == verdict::movable && fast(i).empty() ? ++none : ++count[r->answer];
            llvm::outs() << text(i.loc) << ": ";
            const std::string what = "'" + text(i.name) + "' (" + text(i.type) + ")";
            const std::string to = fast(i).empty() ? "the fast type" : fast(i);
            if (r->answer == verdict::movable) llvm::outs() << "remark: " << what << (fast(i).empty() ? " does not need elements that stay in place, but there is no fast type for it yet" : " can be " + to) << "\n";
            else if (r->answer == verdict::unsure) llvm::outs() << "warning: " << what << " may need elements that stay in place\n";
            else llvm::outs() << "warning: " << what << (r->proof.empty() ? " has to stay in std\n" : " needs elements that stay in place\n");
            explain(r->proof);
            for (const auto& [how, at] : r->std_only) note(at, text(how));
            if (r->answer != verdict::stable) explain(r->maybe);
            if (r->answer == verdict::unsure && !r->copies.empty()) {
                explain(r->copies);
                note(r->copies.begin()->kept_at, to + "'s iterators return copies, so this pointer would be left without its key");
            }
            if (r->answer == verdict::unsure) {
                std::size_t n = 0;
                for (const auto& [why, at] : r->doubts) if (everything || n++ < 3) note(at ? at : i.loc, text(why));
            }
            if (r->answer == verdict::movable && !r->searches.empty()) {
                const auto& f = *r->searches.begin();
                note(f.taken, std::to_string(r->searches.size()) + (r->searches.size() == 1 ? " iterator is" : " iterators are") + " used after a change, such as this one; " + to + "'s find their key again, at the price of a search");
            }
            if (r->answer == verdict::movable) {
                std::size_t n = 0;
                for (const auto& [at, why] : before_switching(k, up)) if (everything || n++ < 3) note(at, "before switching: this " + text(why));
            }
        }
        llvm::outs() << order.size() << (order.size() == 1 ? " container: " : " containers: ") << count[verdict::movable] << " can use a fast type, " << count[verdict::stable] << " cannot, " << count[verdict::unsure] << " to check by hand" << (none ? ", " + std::to_string(none) + " could, but there is no fast type for multisets and multimaps yet" : "") << "\n";
    }
    llvm::json::Array list(const std::set<finding>& all) const {
        llvm::json::Array r;
        for (const auto& f : all) {
            llvm::json::Object o{{"kind", f.iterator ? "iterator" : "reference"}, {"from", text(f.how)}, {"taken", text(f.taken)}};
            const auto put = [&](const char* k, sym s) { if (s) o[k] = text(s); };
            put("variable", f.holder), put("change", f.change), put("changed", f.change_at), put("through", f.through), put("called", f.called_at), put("used", f.use), put("kept_in", f.kept), put("kept", f.kept_at);
            r.push_back(std::move(o));
        }
        return r;
    }
    // What is known about the types of a container, from all places that must name the same one.
    llvm::json::Object types_of(sym key, std::map<sym, sym>& up) const {
        const auto mine = sites_of(key, up);
        const auto top = [&](sym s) { return printer::top(up, s); };
        std::map<std::string, std::string> uses, order, only;
        for (const auto& [s, what, at] : a.iterates) if (mine.contains(top(s))) uses.emplace(text(what), text(at));
        for (const auto& [s, at] : a.uses_order) if (mine.contains(top(s))) order.emplace("at", text(at));
        for (const auto& o : a.obstacles) if (o.types == against::all && mine.contains(top(o.site))) only.emplace(text(o.why), text(o.loc));
        for (const auto& [s, name] : a.keys) if (mine.contains(top(s))) for (const auto& [k, why, at] : a.keyed) if (k == name) only.emplace(text(why), text(at));
        const auto list = [](const auto& m) { llvm::json::Object o; for (const auto& [k, v] : m) o[k] = v; return o; };
        return llvm::json::Object{{"known", !mine.empty()}, {"iterator_uses", list(uses)}, {"order_seen_at", order.empty() ? "" : order.begin()->second}, {"std_because", list(only)}};
    }
    llvm::json::Array machine(const rewritten* changes = nullptr) const {
        std::map<sym, sym> up;
        llvm::json::Array all;
        for (const auto& [k, r] : reports) {
            const auto& i = a.places.at(k);
            llvm::json::Array doubts, only, before;
            for (const auto& [at, why] : before_switching(k, up)) before.push_back(llvm::json::Object{{"why", text(why)}, {"at", text(at)}});
            for (const auto& [why, at] : r.doubts) doubts.push_back(llvm::json::Object{{"why", text(why)}, {"at", text(at)}});
            for (const auto& [why, at] : r.std_only) only.push_back(llvm::json::Object{{"why", text(why)}, {"at", text(at)}});
            all.push_back(llvm::json::Object{{"name", text(i.name)}, {"type", text(i.type)}, {"declared", text(i.loc)},
                {"verdict", r.answer == verdict::movable ? "fast" : r.answer == verdict::stable ? "stable" : "check"}, {"fast_type", fast(i)},
                {"proof", list(r.proof)}, {"maybe", list(r.maybe)}, {"iterators_that_search_again", list(r.searches)}, {"references_to_copies", list(r.copies)},
                {"doubts", std::move(doubts)}, {"only_std", std::move(only)}, {"before_switching", std::move(before)}, {"types", types_of(k, up)}});
            if (!changes) continue;
            const auto& c = changes->chosen.at(k);
            auto& o = *all.back().getAsObject();
            o["becomes"] = c.type, o["why"] = llvm::json::Array(c.why);
        }
        return all;
    }
};

// Reads which type was fastest for each named container.
bool picks(const std::string& file, std::map<std::string, rewrite_options::fastest>& to) {
    const auto text = llvm::MemoryBuffer::getFile(file);
    auto j = llvm::json::parse(text ? (*text)->getBuffer() : "");
    const auto* o = j ? j->getAsObject() : nullptr;
    if (!j) llvm::consumeError(j.takeError());
    const auto* sites = o && o->getInteger("version") == 1 ? o->getArray("sites") : nullptr;
    if (!sites) {
        llvm::errs() << file << " is not what profile --json writes.\n";
        return false;
    }
    for (const auto& s : *sites) {
        const auto* x = s.getAsObject();
        const auto name = x ? x->getString("site") : std::nullopt, pick = x ? x->getString("pick") : std::nullopt;
        if (!name || !pick) continue;
        const auto* hash = x->getObject("if_order_is_never_needed");
        const auto other = hash ? hash->getString("pick") : std::nullopt;
        to[name->str()] = {pick->str(), other && other->starts_with("vibes::") ? other->str() : ""};
    }
    return true;
}

// The source folder that a CMake build folder was made from.
std::string source_folder(const std::string& folder) {
    const auto text = llvm::MemoryBuffer::getFile(folder + "/CMakeCache.txt");
    if (!text) return "";
    llvm::StringRef rest = (*text)->getBuffer(), line;
    while (!rest.empty()) {
        std::tie(line, rest) = rest.split('\n');
        if (line.consume_front("CMAKE_HOME_DIRECTORY:INTERNAL=")) return line.trim().str();
    }
    return "";
}
std::string full(const std::string& path, const std::string& from = "") {
    llvm::SmallString<256> p(path);
    if (from.empty()) p = getAbsolutePath(path);
    else llvm::sys::fs::make_absolute(from, p);
    llvm::sys::path::remove_dots(p, true);
    return p.str().str();
}

struct reading {
    std::unique_ptr<facts> found = std::make_unique<facts>();
    replaced_header header; // Used for it.
    unsigned errors = 0;
    std::string said, vector;

    reading(const CompilationDatabase& commands, const std::string& file, const options& opts, bool switched, replaced_header h = {}) : header(std::move(h)) {
        ClangTool tool(commands, file, std::make_shared<clang::PCHContainerOperations>(), llvm::vfs::createPhysicalFileSystem());
        tool.appendArgumentsAdjuster([switched](const CommandLineArguments& args, llvm::StringRef f) {
            auto r = with_standard(for_clang(args), f);
            return switched ? as_switched(std::move(r)) : r;
        });
        // Without -fno-caret-diagnostics, Clang also prints how many errors there are.
        tool.appendArgumentsAdjuster(getInsertArgumentAdjuster({"-w", "-Wno-error", "-ferror-limit=5", "-fno-caret-diagnostics", "-resource-dir", CLANG_RESOURCE_DIR}, ArgumentInsertPosition::END));
        header.use(tool);
        llvm::raw_string_ostream out(said);
#if LLVM_VERSION_MAJOR >= 21
        clang::DiagnosticOptions how;
        errors_with_header diagnostics(out, how, vector);
#else
        errors_with_header diagnostics(out, new clang::DiagnosticOptions, vector);
#endif
        tool.setDiagnosticConsumer(&diagnostics);
        tool.setPrintErrorMessage(false);
        const int failed = tool.run(collector(*found, opts).get());
        errors = std::max(diagnostics.getNumErrors(), failed ? 1u : 0u);
    }
};

reading read(const CompilationDatabase& commands, const std::string& file, const options& opts, bool switched) {
    reading r(commands, file, opts, switched);
    if (r.vector.empty()) return r;
    auto h = replaced_header::vector(r.vector);
    if (!h) return r;
    reading other(commands, file, opts, switched, std::move(h));
    return other.errors < r.errors ? std::move(other) : std::move(r);
}

} // namespace

int main(int argc, const char** argv) {
    std::string error;
    std::unique_ptr<CompilationDatabase> commands = FixedCompilationDatabase::loadFromCommandLine(argc, argv, error); // After --.
    cl::HideUnrelatedOptions(category);
    cl::ParseCommandLineOptions(argc, argv,
        "Finds pointers, references and iterators into sets and maps that are used after the container may have changed.\n"
        "Give it a build folder with -p to read the whole program, or a few source files.\n");
    if (!commands) commands = build.empty() && !sources.empty() ? CompilationDatabase::autoDetectFromSource(sources[0], error) : CompilationDatabase::autoDetectFromDirectory(build.empty() ? "." : build.getValue(), error);
    if (!commands) {
        llvm::errs() << error << "Write compile_commands.json with cmake -DCMAKE_EXPORT_COMPILE_COMMANDS=ON, or give the compiler's flags after --.\n";
        return 2;
    }
    options opts;
    if (!root.empty()) opts.root = full(root);
    else if (!build.empty()) opts.root = source_folder(build);
    if (!opts.root.empty() && opts.root.back() != '/') opts.root += '/';
    const bool change = show || apply;
    if (change && opts.root.empty()) {
        llvm::errs() << "Give the folder with the files that may change, with --root.\n";
        return 2;
    }
    opts.also.assign(also.begin(), also.end());

    std::vector<std::string> files(sources.begin(), sources.end());
    if (files.empty()) files = commands->getAllFiles();
    for (auto& f : files) f = getAbsolutePath(f);
    std::sort(files.begin(), files.end());
    files.erase(std::unique(files.begin(), files.end()), files.end());

    // Files are read in parallel, but added in order, so that the output does not
    // depend on timing.
    facts all;
    std::vector<std::unique_ptr<facts>> done(files.size());
    std::vector<std::set<std::string>> reads(files.size());
    std::map<std::string, replaced_header> headers;
    std::size_t next = 0;
    std::mutex lock;
    std::atomic<int> failed = 0;
    const unsigned threads_wanted = jobs ? jobs.getValue() : std::max(1u, std::thread::hardware_concurrency());
    {
        const auto work = [&](std::size_t i) {
            auto r = read(*commands, files[i], opts, change);
            auto one = std::move(r.found);
            if (r.errors) {
                ++failed;
                llvm::StringRef name = files[i];
                if (!opts.root.empty() && name.starts_with(opts.root)) name = name.drop_front(opts.root.size());
                one->broken.push_back(one->text(name.str()));
            }
            for (const auto& [k, s] : one->sites) reads[i].insert(one->text[s.file]);
            for (const auto& e : one->algorithms) reads[i].insert(one->text[e.file]);
            const std::lock_guard hold(lock);
            if (r.errors) llvm::errs() << r.said << "Error while processing " << files[i] << ".\n";
            if (r.header) headers[files[i]] = std::move(r.header);
            done[i] = std::move(one);
            for (; next < done.size() && done[next]; ++next) {
                merge(all, *done[next]);
                *done[next] = {};
            }
        };
        std::atomic<std::size_t> at = 0;
        std::vector<std::thread> threads;
        for (unsigned t = 0; t < threads_wanted; ++t) threads.emplace_back([&] { for (std::size_t i; (i = at++) < files.size();) work(i); });
        for (auto& t : threads) t.join();
    }
    const auto reports = link(all);
    const printer p{all, reports};
    if (change) {
        std::vector<std::string> kept;
        for (const auto& f : leave) kept.push_back(full(f, opts.root));
        if (!build.empty() && full(build) + "/" != opts.root) kept.push_back(full(build)); // Generated files.
        rewrite_options how{full(vibes), opts.root, std::move(kept), {accept.begin(), accept.end()}, stable_only, stable_in_std, pick, tuned, {}, std::move(headers), threads_wanted};
        if (!measured.empty() && !picks(measured, how.measured)) return 2;
        if (!llvm::sys::fs::exists(how.vibes + "/vibes/fastset.hpp")) {
            llvm::errs() << "No vibes/fastset.hpp in " << how.vibes << ". Give its folder with --vibes.\n";
            return 2;
        }
        const auto r = rewrite(all, reports, how, *commands, files, reads);
        if (show) llvm::outs() << r.diff(opts.root);
        if (apply) for (const auto& [file, text] : r.after) {
            std::error_code e;
            if (!backup.empty()) {
                const std::string copy = full(backup) + "/" + (llvm::StringRef(file).starts_with(opts.root) ? file.substr(opts.root.size()) : file);
                e = llvm::sys::fs::create_directories(llvm::sys::path::parent_path(copy));
                if (!e) e = llvm::sys::fs::copy_file(file, copy);
                if (e) {
                    llvm::errs() << "Could not copy " << file << " to " << copy << ", so it stays as it is.\n", ++failed;
                    continue;
                }
            }
            llvm::raw_fd_ostream out(file, e);
            if (!e) out << text;
            if (e || (out.close(), out.has_error())) llvm::errs() << "Could not write " << file << "\n", ++failed;
        }
        llvm::errs() << r.summary;
        if (!report_file.empty()) {
            const auto number = [](std::size_t n) { return static_cast<std::int64_t>(n); };
            llvm::json::Object left;
            for (const auto& [at, why] : r.left) left[at] = why;
            std::error_code e;
            llvm::raw_fd_ostream out(full(report_file), e);
            if (e) llvm::errs() << "Could not write " << report_file << "\n", ++failed;
            else out << llvm::formatv("{0:2}\n", llvm::json::Value(llvm::json::Object{{"root", opts.root}, {"containers", p.machine(&r)}, {"algorithms", number(r.algorithms)}, {"algorithms_left", std::move(left)},
                {"changed", number(r.after.size())}, {"sources", number(files.size())}, {"with_errors", failed.load()}}));
        }
    } else if (json) llvm::outs() << llvm::formatv("{0:2}\n", llvm::json::Value(p.machine()));
    else p.human();
    for (const sym s : all.unread) llvm::errs() << "Could not follow " << all.text[s] << ", so the answers may be incomplete.\n";
    if (failed) llvm::errs() << failed << " of " << files.size() << " files had errors, so the answers may be incomplete.\n";
    if (failed) return 2;
    return strict && std::any_of(reports.begin(), reports.end(), [](const auto& r) { return r.second.answer != verdict::movable; });
}
