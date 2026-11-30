#include "@@NAME@@/greet.hpp"

#include <iostream>

int main() {
    using @@NAME_ID@@::greet;
    std::cout << greet("@@NAME@@") << '\n';
    return 0;
}
