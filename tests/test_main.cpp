#define TEST_MAIN
#include "tests/framework/test.hpp"

TEST_CASE("framework: smoke") {
    CHECK(1 + 1 == 2);
    CHECK_EQ(6 * 7, 42);
}
