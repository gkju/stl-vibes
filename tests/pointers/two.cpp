#include "shared.hpp"

account& bank::open(int id) { return accounts_[id]; }
account* bank::find(int id) {
    const auto it = accounts_.find(id);
    return it == accounts_.end() ? nullptr : &it->second;
}
void bank::close(int id) { accounts_.erase(id); }

long& ledger::entry(int id) { return entries_[id]; }

void grow(std::map<int, long>& numbers) { numbers.emplace(static_cast<int>(numbers.size()), 0); }
