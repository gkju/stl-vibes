#pragma once

#include "facts.hpp"

#include <memory>

namespace clang::tooling { class FrontendActionFactory; }

struct options {
    bool types = false;               // Also collect what rewrite.cpp needs.
    std::string root;                 // Paths below it are printed without it.
    std::vector<std::string> also;    // More container templates to look at, such as boost::container::map.
};

std::unique_ptr<clang::tooling::FrontendActionFactory> collector(facts& out, const options& opts);
