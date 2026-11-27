#include <doctest/doctest.h>

#include "collect/rate.hpp"

TEST_CASE("counter_rate: backwards counter yields 0") {
    CHECK(gp::counter_rate(100, 50, 1) == 0);
}

TEST_CASE("counter_rate: bytes per second") {
    CHECK(gp::counter_rate(0, 1000, 0.5) == 2000);
}

TEST_CASE("counter_rate: non-positive interval yields 0") {
    CHECK(gp::counter_rate(0, 1000, 0) == 0);
    CHECK(gp::counter_rate(0, 1000, -1) == 0);
}
