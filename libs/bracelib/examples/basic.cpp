#include "bracelib/version.hpp"

#include <cstdio>
#include <exception>
#include <iostream>

int main() {
    // clang-tidy's bugprone-exception-escape rejects a main() that can throw, so errors are
    // caught here and printed with C stdio, which does not throw.
    try {
        std::cout << "bracelib " << brace::version() << '\n';
        return 0;
    } catch (const std::exception& error) {
        std::fputs("error: ", stderr);
        std::fputs(error.what(), stderr);
        std::fputs("\n", stderr);
        return 1;
    }
}
