#include "brace/cli.hpp"

#include <iostream>

int main(int argc, char** argv) {
    return brace::cli::run(argc, argv, std::cout, std::cerr);
}
