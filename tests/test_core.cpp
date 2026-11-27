#include <doctest/doctest.h>

#include <array>
#include <vector>

#include "core/color.hpp"
#include "core/format.hpp"
#include "core/ring_buffer.hpp"

namespace {
constexpr double kGiB = 1024.0 * 1024.0 * 1024.0;
constexpr double kMiB = 1024.0 * 1024.0;
}  // namespace

TEST_CASE("RingBuffer drops oldest past capacity") {
    gp::RingBuffer<int> rb(3);
    for (int i = 1; i <= 5; ++i) rb.push(i);
    REQUIRE(rb.size() == 3);
    CHECK(rb[0] == 3);
    CHECK(rb[1] == 4);
    CHECK(rb[2] == 5);
    CHECK(rb.last(3) == std::vector<int>{3, 4, 5});
    CHECK(rb.last(2) == std::vector<int>{4, 5});
    CHECK(rb.back_or(-1) == 5);
}

TEST_CASE("RingBuffer last(n) larger than size returns all, oldest first") {
    gp::RingBuffer<int> rb(10);
    rb.push(7);
    rb.push(8);
    CHECK(rb.last(10) == std::vector<int>{7, 8});
}

TEST_CASE("RingBuffer empty and default capacity") {
    gp::RingBuffer<double> rb;
    CHECK(rb.size() == 0);
    CHECK(rb.last(5).empty());
    CHECK(rb.back_or(1.5) == 1.5);
    for (int i = 0; i < 600; ++i) rb.push(i);
    CHECK(rb.size() == 500);
    CHECK(rb[0] == 100.0);
    CHECK(rb.back_or(0) == 599.0);
}

TEST_CASE("fmt_pct") {
    CHECK(gp::fmt_pct(0.05) == "  5%");
    CHECK(gp::fmt_pct(1.0) == "100%");
    CHECK(gp::fmt_pct(1.2) == "100%");
    CHECK(gp::fmt_pct(-0.3) == "  0%");
    CHECK(gp::fmt_pct(0.42) == " 42%");
}

TEST_CASE("fmt_gib") {
    CHECK(gp::fmt_gib(17.7 * kGiB) == "17.7G");
    CHECK(gp::fmt_gib(0.31 * kGiB) == "317M");
    CHECK(gp::fmt_gib(6.0 * kGiB, 0) == "6G");
}

TEST_CASE("fmt_rate_bytes") {
    CHECK(gp::fmt_rate_bytes(92.0 * kMiB) == "92M/s");
    CHECK(gp::fmt_rate_bytes(5.6 * kMiB) == "5.6M/s");
    CHECK(gp::fmt_rate_bytes(640.0 * 1024.0) == "640K/s");
    CHECK(gp::fmt_rate_bytes(0.0) == "0K/s");
    CHECK(gp::fmt_rate_bytes(-5.0) == "0K/s");
}

TEST_CASE("fmt_rate_bits") {
    CHECK(gp::fmt_rate_bits(316000 / 8.0) == "316 Kbps");
    CHECK(gp::fmt_rate_bits(2400000 / 8.0) == "2.4 Mbps");
}

TEST_CASE("fmt_uptime") {
    CHECK(gp::fmt_uptime(101700) == "1d 04:15");
    CHECK(gp::fmt_uptime(15300) == "04:15");
    CHECK(gp::fmt_uptime(0) == "00:00");
}

TEST_CASE("parse_hex") {
    auto c = gp::parse_hex("#2ec4b6");
    REQUIRE(c.has_value());
    CHECK(*c == gp::Rgb{0x2e, 0xc4, 0xb6});
    CHECK(gp::parse_hex("#2EC4B6") == gp::Rgb{0x2e, 0xc4, 0xb6});
    CHECK_FALSE(gp::parse_hex("2ec4b6").has_value());
    CHECK_FALSE(gp::parse_hex("#2ec4b").has_value());
    CHECK_FALSE(gp::parse_hex("#2ec4bg").has_value());
    CHECK_FALSE(gp::parse_hex("").has_value());
}

TEST_CASE("mix and gradient") {
    constexpr gp::Rgb black{0, 0, 0};
    constexpr gp::Rgb white{255, 255, 255};
    constexpr gp::Rgb red{255, 0, 0};

    CHECK(gp::mix(black, white, 0.0) == black);
    CHECK(gp::mix(black, white, 1.0) == white);

    const std::array<gp::Rgb, 2> two{black, white};
    CHECK(gp::gradient(two, 0.5) == gp::Rgb{128, 128, 128});
    CHECK(gp::gradient(two, -1.0) == two[0]);
    CHECK(gp::gradient(two, 2.0) == two[1]);

    const std::array<gp::Rgb, 3> three{black, red, white};
    CHECK(gp::gradient(three, 0.5) == red);
    CHECK(gp::gradient(three, 1.0) == white);

    const std::array<gp::Rgb, 1> one{red};
    CHECK(gp::gradient(one, 0.7) == red);
}
