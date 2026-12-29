#pragma once
#include <map>
#include <string>

struct Index {
    std::map<std::string, int> words;
    void add(const std::string& word);
};
std::map<int, int> squares(int n);
