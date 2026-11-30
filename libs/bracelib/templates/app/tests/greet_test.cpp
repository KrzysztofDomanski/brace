#include "@@NAME@@/greet.hpp"

#include <gtest/gtest.h>

using @@NAME_ID@@::greet;

TEST(Greet, SaysHelloFromTheGivenName) {
    EXPECT_EQ(greet("brace"), "Hello from brace!");
}
