#include "bracelib/version.hpp"

#include <iostream>

int main() {
    std::cout << "bracelib " << brace::version() << '\n';
    return 0;
}
