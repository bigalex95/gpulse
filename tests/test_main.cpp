#define DOCTEST_CONFIG_IMPLEMENT_WITH_MAIN
#include <doctest/doctest.h>

#include "app_info.hpp"

TEST_CASE("app info") {
    CHECK(gp::kAppName == "gpulse");
}
