#pragma once

#include <map>
#include <string>

struct account { long balance = 0; std::string owner; };

// Used by one.cpp and written in two.cpp, so that the answers need both files.
class bank {
public:
    account& open(int id);
    account* find(int id);
    void close(int id);

private:
    std::map<int, account> accounts_; // expect: stable
};

class ledger {
public:
    long& entry(int id);

private:
    std::map<int, long> entries_; // expect: fast
};

void grow(std::map<int, long>& numbers);

struct listener {
    virtual ~listener() = default;
    virtual void changed(int key) = 0;
};
