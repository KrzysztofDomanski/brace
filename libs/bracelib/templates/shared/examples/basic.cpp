#include "@@NAME@@/@@NAME@@.hpp"

#include <cstdio>
#include <exception>
#include <iostream>

int main() {
    // clang-tidy's bugprone-exception-escape rejects a main() that can throw, so errors are
    // caught here and printed with C stdio, which does not throw.
    try {
        using @@NAME_ID@@::add;
        std::cout << "2 + 3 = " << add(2, 3) << '\n';
        return 0;
    } catch (const std::exception& error) {
        std::fputs("error: ", stderr);
        std::fputs(error.what(), stderr);
        std::fputs("\n", stderr);
        return 1;
    }
}
