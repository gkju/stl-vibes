#pragma once

#include "detail/bminus_nodes.hpp"
#include "detail/order_bits.hpp"

#include <atomic>
#include <cstdio>
#include <cstdlib>
#include <initializer_list>
#include <map>
#include <mutex>
#include <set>
#include <source_location>
#include <string>
#include <vector>

// Containers that write down what a program does with them, for pogo++
// (tools/profile).
//
//   vibes::recorded<std::set<int>> s;   // Otherwise used like the std::set.
//   VIBES_TRACE=app.trace ./app
//
// Every call is logged with its key and whether the key was there, and so are the steps
// of iterators. Without VIBES_TRACE nothing is written. VIBES_TRACE_SAMPLE=64 keeps
// only the calls for one key in 64, chosen by a hash of the key, so that hits stay
// hits. VIBES_TRACE_LIMIT is the largest file in MB, 4096 if not set. Containers are
// told apart by where in the source they were made.
//
// This header is for profiling builds. The other containers know nothing about it.
namespace vibes::trace {

// The file starts with magic, then has blocks. A site block describes one place in the
// source. A calls block holds calls of one container: a byte with the call and 16 if
// it found or added something, then the key in order-preserving form, or a count.
// An end block says when a container was destroyed. Containers are numbered as they are
// made, and an end takes a number too, so the numbers tell which ones lived at the same time.
inline constexpr char magic[8] = {'v', 'i', 'b', 'e', 's', 't', '0', '2'};
enum class block : std::uint32_t { site = 1, calls = 2, end = 3 };
enum class call : std::uint8_t { insert, erase, find, bound, load, begin, last, clear, forward, back };
inline constexpr std::uint8_t hit = 16;
enum class order : std::uint32_t { hashed, less, greater, other };
constexpr bool has_key(call c) noexcept { return c <= call::load; }
constexpr bool has_count(call c) noexcept { return c == call::forward || c == call::back; }

struct site_header { std::uint32_t site, key_bytes, mapped_bytes, order, name_bytes, kind_bytes; }; // Then the two texts.
struct calls_header { std::uint32_t site, bytes; std::uint64_t container; };
struct end_header { std::uint64_t container, when; };

// The kinds of key that tools/profile can read back.
template<class K>
std::string kind_of() {
    if constexpr (std::is_same_v<K, float>) return "f32";
    else if constexpr (std::is_same_v<K, double>) return "f64";
    else if constexpr (std::is_pointer_v<K>) return "ptr";
    else if constexpr (std::is_integral_v<K>) return (std::is_signed_v<K> ? "i" : "u") + std::to_string(sizeof(K) * 8);
    else if constexpr (detail::has_order_code<K>) return kind_of<typename K::first_type>() + "," + kind_of<typename K::second_type>();
    else if constexpr (detail::bminus::is_text<K>) return "text";
    else return "other";
}

class file {
    std::FILE* to_ = nullptr;
    std::mutex lock_;
    std::map<std::string, std::uint32_t> sites_;
    std::atomic<std::uint64_t> moments_ = 0;
    std::uint64_t written_ = 0, limit_ = 0;
    std::uint64_t sample_ = 1;

    file() {
        const char* path = std::getenv("VIBES_TRACE");
        if (!path || !*path) return;
        if (const char* s = std::getenv("VIBES_TRACE_SAMPLE")) sample_ = std::max(1ull, std::strtoull(s, nullptr, 10));
        const char* most = std::getenv("VIBES_TRACE_LIMIT");
        limit_ = (most ? std::strtoull(most, nullptr, 10) : 4096) << 20;
        to_ = std::fopen(path, "wb");
        if (!to_) std::fprintf(stderr, "vibes: cannot write the trace %s\n", path);
        else std::fwrite(magic, 1, sizeof magic, to_);
        if (to_) std::fwrite(&sample_, sizeof sample_, 1, to_);
    }

public:
    // Never destroyed, because containers with static storage may still write at the end.
    static file& get() {
        static file& f = *new file;
        return f;
    }
    bool on() const noexcept { return to_ != nullptr; }
    std::uint64_t sample() const noexcept { return sample_; }
    std::uint64_t new_container() noexcept { return moments_++; }

    std::uint32_t site(const std::string& name, const std::string& kind, order way, std::uint32_t key_bytes, std::uint32_t mapped_bytes) {
        const std::lock_guard hold(lock_);
        const auto [at, added] = sites_.try_emplace(name + "|" + kind + "|" + std::to_string(mapped_bytes) + "|" + std::to_string(static_cast<int>(way)), static_cast<std::uint32_t>(sites_.size()));
        if (added) {
            const site_header h{at->second, key_bytes, mapped_bytes, static_cast<std::uint32_t>(way), static_cast<std::uint32_t>(name.size()), static_cast<std::uint32_t>(kind.size())};
            put(block::site);
            put(h);
            std::fwrite(name.data(), 1, name.size(), to_);
            std::fwrite(kind.data(), 1, kind.size(), to_);
            std::fflush(to_);
        }
        return at->second;
    }
    void calls(std::uint32_t site, std::uint64_t container, const std::vector<char>& bytes) {
        const std::lock_guard hold(lock_);
        if (written_ + bytes.size() > limit_) return;
        written_ += bytes.size();
        put(block::calls);
        put(calls_header{site, static_cast<std::uint32_t>(bytes.size()), container});
        std::fwrite(bytes.data(), 1, bytes.size(), to_);
        std::fflush(to_);
    }
    void end(std::uint64_t container) {
        const std::lock_guard hold(lock_);
        const end_header h{container, moments_++};
        if (written_ + sizeof h > limit_) return;
        written_ += sizeof h;
        put(block::end);
        put(h);
        std::fflush(to_);
    }

private:
    template<class T>
    void put(const T& v) { std::fwrite(&v, sizeof v, 1, to_); }
};

// The calls of one container, written in blocks.
template<class Key>
class log {
    std::vector<char> bytes_;
    std::uint64_t container_ = 0, steps_ = 0;
    std::uint32_t site_ = 0;
    call direction_ = call::forward;
    bool on_ = false, used_ = false;

    static constexpr bool coded = detail::has_order_code<Key>;
    static constexpr bool text = detail::bminus::is_text<Key>;
    static auto bits(const Key& k) noexcept {
        if constexpr (coded) return detail::order_code<Key>::to(k);
        else if constexpr (text) return detail::bminus::prefix_of(k);
        else return std::uint8_t{0};
    }

public:
    log() = default;
    log(const std::string& name, order way, std::size_t mapped_bytes) {
        file& f = file::get();
        on_ = f.on();
        if (!on_) return;
        site_ = f.site(name, kind_of<Key>(), way, coded || text ? sizeof(bits(std::declval<const Key&>())) : 0, static_cast<std::uint32_t>(mapped_bytes));
        container_ = f.new_container();
    }
    // Another container made at the same place.
    log another() const {
        log l;
        l.on_ = on_;
        l.site_ = site_;
        if (on_) l.container_ = file::get().new_container();
        return l;
    }
    log(log&& o) noexcept { swap(o); }
    log& operator=(log&& o) noexcept { swap(o); return *this; }
    ~log() {
        flush();
        if (used_) file::get().end(container_);
    }
    void swap(log& o) noexcept {
        std::swap(bytes_, o.bytes_);
        std::swap(container_, o.container_);
        std::swap(steps_, o.steps_);
        std::swap(site_, o.site_);
        std::swap(direction_, o.direction_);
        std::swap(on_, o.on_);
        std::swap(used_, o.used_);
    }
    bool on() const noexcept { return on_; }

    void operator()(call c, bool found = false) {
        if (!on_) return;
        end_steps();
        if (bytes_.size() > 60000) flush(); // Before the call, because its key follows.
        bytes_.push_back(static_cast<char>(static_cast<std::uint8_t>(c) | (found ? hit : 0)));
    }
    void operator()(call c, bool found, const Key& k) {
        if (!on_) return;
        const auto b = bits(k);
        if (const auto one_in = file::get().sample(); one_in > 1 && (coded || text)) {
            std::uint64_t h = (static_cast<std::uint64_t>(b) + 1) * 0x9e3779b97f4a7c15u;
            h = (h ^ h >> 32) * 0xd6e8feb86659fd93u;
            if ((h ^ h >> 32) % one_in) return;
        }
        (*this)(c, found);
        if constexpr (coded || text) append(&b, sizeof b);
    }
    void step(call direction) {
        if (!on_) return;
        if (steps_ && direction_ != direction) end_steps();
        direction_ = direction;
        ++steps_;
    }

private:
    void append(const void* from, std::size_t n) {
        const char* p = static_cast<const char*>(from);
        bytes_.insert(bytes_.end(), p, p + n);
    }
    void end_steps() {
        if (!steps_) return;
        bytes_.push_back(static_cast<char>(direction_));
        const auto n = static_cast<std::uint32_t>(std::min<std::uint64_t>(steps_, ~std::uint32_t{0}));
        append(&n, sizeof n);
        steps_ = 0;
    }
    void flush() {
        end_steps();
        if (!bytes_.empty()) file::get().calls(site_, container_, bytes_), used_ = true;
        bytes_.clear();
    }
};

} // namespace vibes::trace

namespace vibes {

template<class Base> class recorded;

namespace trace {

template<class Owner, class It>
class stepper : public It {
    log<typename Owner::key_type>* log_ = nullptr;

public:
    stepper() = default;
    stepper(const It& it, const Owner* o) : It(it), log_(&o->log_) {}
    template<class Other> requires(std::is_convertible_v<Other, It> && !std::is_same_v<Other, It>)
    stepper(const stepper<Owner, Other>& o) : It(static_cast<const Other&>(o)), log_(o.owner_log()) {}
    auto* owner_log() const noexcept { return log_; }

    stepper& operator++() { log_->step(call::forward); It::operator++(); return *this; }
    stepper operator++(int) { auto old = *this; ++*this; return old; }
    stepper& operator--() { log_->step(call::back); It::operator--(); return *this; }
    stepper operator--(int) { auto old = *this; --*this; return old; }
};

inline std::string place(const std::source_location& at) {
    const std::string_view path = at.file_name(); // Only the last part, so that traces don't tell where the source was.
    return std::string(path.substr(path.find_last_of("/\\") + 1)) + ":" + std::to_string(at.line());
}

} // namespace trace

// Base is a set or map with the interface of std::set or std::map, or one of the
// unordered ones, and for_each of our own. Extraction, merging and comparing two
// containers are not logged.
template<class Base>
class recorded : public Base {
    template<class, class> friend class trace::stepper;
    using where = std::source_location;
    using call = trace::call;

public:
    using typename Base::key_type;
    using typename Base::value_type;
    using typename Base::size_type;
    static constexpr bool is_map = requires { typename Base::mapped_type; };
    static constexpr bool ordered = requires(Base b, key_type k) { b.lower_bound(k); };
    static constexpr trace::order way = [] {
        if constexpr (!ordered) return trace::order::hashed;
        else if constexpr (detail::sorts_up<typename Base::key_compare, key_type>) return trace::order::less;
        else if constexpr (detail::sorts_down<typename Base::key_compare, key_type>) return trace::order::greater;
        else return trace::order::other;
    }();
    using iterator = trace::stepper<recorded, typename Base::iterator>;
    using const_iterator = trace::stepper<recorded, typename Base::const_iterator>;
    using reverse_iterator = std::reverse_iterator<iterator>;
    using const_reverse_iterator = std::reverse_iterator<const_iterator>;

private:
    using key = key_type;
    using base_iterator = typename Base::iterator;
    using const_base_iterator = typename Base::const_iterator;
    mutable trace::log<key> log_;

    // A function, because the class can be named before its mapped type is complete.
    static constexpr std::size_t mapped() {
        if constexpr (is_map) return sizeof(typename Base::mapped_type);
        else return 0;
    }
    static constexpr bool has_for_each = requires(const Base& b) { b.for_each([](const auto&...) {}); };
    static constexpr bool has_range = requires(const Base& b, const key_type& k) { b.equal_range(k); };
    template<class F>
    auto steps(F& f) const {
        return [this, &f](auto&&... element) -> decltype(auto) {
            log_.step(call::forward);
            return f(std::forward<decltype(element)>(element)...);
        };
    }
    static auto range(auto& self, const key& k) {
        const auto r = static_cast<std::conditional_t<std::is_const_v<std::remove_reference_t<decltype(self)>>, const Base&, Base&>>(self).equal_range(k);
        self.log_(ordered ? call::bound : call::find, ordered ? r.first != static_cast<const Base&>(self).end() : r.first != r.second, k);
        return std::pair(self.own(r.first), self.own(r.second));
    }
    static const key& key_of(const auto& v) {
        if constexpr (is_map) return v.first;
        else return v;
    }
    iterator own(const base_iterator& i) { return {i, this}; }
    const_iterator own(const const_base_iterator& i) const { return {i, this}; }
    void load() { if (log_.on()) for (const auto& v : static_cast<const Base&>(*this)) log_(call::load, true, key_of(v)); }

public:
    recorded(where at = where::current()) : log_(trace::place(at), way, mapped()) {}
    // name replaces the place in the source.
    recorded(trace::log<key>&& l) : log_(std::move(l)) {}
    explicit recorded(const typename Base::allocator_type& a, where at = where::current()) : Base(a), log_(trace::place(at), way, mapped()) {}
    template<class C> requires(ordered && std::is_convertible_v<C, typename Base::key_compare>)
    explicit recorded(const C& c, where at = where::current()) : Base(c), log_(trace::place(at), way, mapped()) {}
    template<detail::bminus::input_iterator I>
    recorded(I first, I last, where at = where::current()) : Base(first, last), log_(trace::place(at), way, mapped()) { load(); }
    recorded(std::initializer_list<value_type> l, where at = where::current()) : Base(l), log_(trace::place(at), way, mapped()) { load(); }
    recorded(const recorded& o) : Base(o), log_(o.log_.another()) { load(); }
    // Without noexcept a growing std::vector would copy its elements, and log that.
    recorded(recorded&& o) noexcept(std::is_nothrow_move_constructible_v<Base>) : Base(static_cast<Base&&>(o)), log_(std::move(o.log_)) { o.log_ = log_.another(); }
    recorded& operator=(const recorded& o) {
        if (this == &o) return *this;
        Base::operator=(o);
        log_(call::clear);
        load();
        return *this;
    }
    recorded& operator=(recorded&& o) {
        if (this == &o) return *this;
        Base::operator=(static_cast<Base&&>(o));
        log_.swap(o.log_);
        o.log_(call::clear);
        return *this;
    }
    recorded& operator=(std::initializer_list<value_type> l) {
        Base::clear();
        log_(call::clear);
        for (const auto& v : l) Base::insert(v);
        load();
        return *this;
    }

    // Lookups.
    iterator find(const key& k) { auto i = Base::find(k); log_(call::find, i != Base::end(), k); return own(i); }
    const_iterator find(const key& k) const { auto i = Base::find(k); log_(call::find, i != Base::end(), k); return own(i); }
    size_type count(const key& k) const { const auto n = Base::count(k); log_(call::find, n != 0, k); return n; }
    bool contains(const key& k) const { return count(k) != 0; }
    iterator lower_bound(const key& k) requires ordered { auto i = Base::lower_bound(k); log_(call::bound, i != Base::end(), k); return own(i); }
    const_iterator lower_bound(const key& k) const requires ordered { auto i = Base::lower_bound(k); log_(call::bound, i != Base::end(), k); return own(i); }
    iterator upper_bound(const key& k) requires ordered { auto i = Base::upper_bound(k); log_(call::bound, i != Base::end(), k); return own(i); }
    const_iterator upper_bound(const key& k) const requires ordered { auto i = Base::upper_bound(k); log_(call::bound, i != Base::end(), k); return own(i); }
    std::pair<iterator, iterator> equal_range(const key& k) requires has_range { return range(*this, k); }
    std::pair<const_iterator, const_iterator> equal_range(const key& k) const requires has_range { return range(*this, k); }
    auto& at(const key& k) requires is_map { log_(call::find, Base::count(k) != 0, k); return Base::at(k); }
    const auto& at(const key& k) const requires is_map { log_(call::find, Base::count(k) != 0, k); return Base::at(k); }

    // Ends. end() alone is not logged, because every loop asks for it. A step back from
    // it follows as the call last.
    iterator begin() { log_(call::begin); return own(Base::begin()); }
    const_iterator begin() const { log_(call::begin); return own(Base::begin()); }
    const_iterator cbegin() const { return begin(); }
    iterator end() { return own(Base::end()); }
    const_iterator end() const { return own(Base::end()); }
    const_iterator cend() const { return end(); }
    reverse_iterator rbegin() requires ordered { log_(call::last); return reverse_iterator(end()); }
    const_reverse_iterator rbegin() const requires ordered { log_(call::last); return const_reverse_iterator(end()); }
    reverse_iterator rend() requires ordered { return reverse_iterator(own(Base::begin())); }
    const_reverse_iterator rend() const requires ordered { return const_reverse_iterator(own(Base::begin())); }

    // Logged as the loop that it replaces.
    template<class F> requires(has_for_each)
    void for_each(F f) const { log_(call::begin); Base::for_each(steps(f)); }
    template<class F> requires(has_for_each && is_map)
    void for_each(F f) { log_(call::begin); Base::for_each(steps(f)); }
    template<class F> requires(has_for_each && ordered)
    void for_each(const key& lo, const key& hi, F f) const { static_cast<void>(lower_bound(lo)); Base::for_each(lo, hi, steps(f)); }
    template<class F> requires(has_for_each && ordered && is_map)
    void for_each(const key& lo, const key& hi, F f) { static_cast<void>(lower_bound(lo)); Base::for_each(lo, hi, steps(f)); }

    // Changes.
    auto insert(const value_type& v) { auto r = Base::insert(v); return added(r, key_of(v)); }
    auto insert(value_type&& v) { const key k = key_of(v); auto r = Base::insert(std::move(v)); return added(r, k); }
    template<class P> requires(is_map && std::is_constructible_v<value_type, P&&>)
    auto insert(P&& p) { return insert(value_type(std::forward<P>(p))); }
    iterator insert(const_base_iterator, const value_type& v) { return insert(v).first; }
    iterator insert(const_base_iterator, value_type&& v) { return insert(std::move(v)).first; }
    template<detail::bminus::input_iterator I>
    void insert(I first, I last) { for (; first != last; ++first) insert(value_type(*first)); }
    void insert(std::initializer_list<value_type> l) { insert(l.begin(), l.end()); }
    template<class... Args>
    auto emplace(Args&&... args) { auto r = Base::emplace(std::forward<Args>(args)...); return added(r, key_of(*r.first)); }
    template<class... Args>
    iterator emplace_hint(const_base_iterator, Args&&... args) { return emplace(std::forward<Args>(args)...).first; }
    template<class... Args>
    auto try_emplace(const key& k, Args&&... args) requires is_map { auto r = Base::try_emplace(k, std::forward<Args>(args)...); return added(r, k); }
    template<class M>
    auto insert_or_assign(const key& k, M&& m) requires is_map { auto r = Base::insert_or_assign(k, std::forward<M>(m)); return added(r, k); }
    auto& operator[](const key& k) requires is_map { return try_emplace(k).first->second; }

    size_type erase(const key& k) { const auto n = Base::erase(k); log_(call::erase, n != 0, k); return n; }
    iterator erase(const_base_iterator i) { log_(call::erase, true, key_of(*i)); return own(Base::erase(i)); }
    iterator erase(base_iterator i) requires(!std::is_same_v<base_iterator, const_base_iterator>) { return erase(const_base_iterator(i)); }
    iterator erase(const_base_iterator from, const_base_iterator to) {
        for (auto i = from; i != to; ++i) log_(call::erase, true, key_of(*i));
        return own(Base::erase(from, to));
    }
    void clear() { Base::clear(); log_(call::clear); }
    void swap(recorded& o) {
        Base::swap(o);
        log_.swap(o.log_);
    }
    friend void swap(recorded& a, recorded& b) { a.swap(b); }

    static trace::log<key> named(const char* name) { return {name, way, mapped()}; }

private:
    std::pair<iterator, bool> added(const std::pair<base_iterator, bool>& r, const key& k) {
        log_(call::insert, r.second, k);
        return {own(r.first), r.second};
    }
};

template<class K, class C = std::less<K>, class A = std::allocator<K>>
using recorded_set = recorded<std::set<K, C, A>>;
template<class K, class T, class C = std::less<K>, class A = std::allocator<std::pair<const K, T>>>
using recorded_map = recorded<std::map<K, T, C, A>>;

} // namespace vibes
