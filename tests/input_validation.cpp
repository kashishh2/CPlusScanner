#include "input_validation.hpp"

#include <cassert>
#include <iostream>

int main() {
    int value = 0;
    assert(cisscanner::parse_bounded_decimal("22", 1, 65535, value) && value == 22);
    assert(cisscanner::parse_bounded_decimal("1", 1, 300, value) && value == 1);
    assert(cisscanner::parse_bounded_decimal("65535", 1, 65535, value) && value == 65535);
    assert(cisscanner::parse_bounded_decimal("300", 1, 300, value) && value == 300);
    assert(!cisscanner::parse_bounded_decimal("", 1, 65535, value));
    assert(!cisscanner::parse_bounded_decimal("0", 1, 65535, value));
    assert(!cisscanner::parse_bounded_decimal("65536", 1, 65535, value));
    assert(!cisscanner::parse_bounded_decimal("301", 1, 300, value));
    assert(!cisscanner::parse_bounded_decimal("-1", 1, 300, value));
    assert(!cisscanner::parse_bounded_decimal("+22", 1, 65535, value));
    assert(!cisscanner::parse_bounded_decimal("22x", 1, 65535, value));
    assert(!cisscanner::parse_bounded_decimal(" 22", 1, 65535, value));
    assert(!cisscanner::parse_bounded_decimal("999999999999999999999", 1, 65535, value));
    assert(!cisscanner::parse_bounded_decimal("1", 10, 1, value));
    std::cout << "Input validation tests passed.\n";
    return 0;
}
