#include "input_validation.hpp"

#include <iostream>
#include <string_view>

namespace {
int failures = 0;

void expect(bool condition, std::string_view description) {
    if (!condition) {
        std::cerr << "FAIL: " << description << '\n';
        ++failures;
    }
}
}

int main() {
    int value = 0;
    expect(cisscanner::parse_bounded_decimal("22", 1, 65535, value) && value == 22,
           "port 22 is accepted");
    expect(cisscanner::parse_bounded_decimal("1", 1, 300, value) && value == 1,
           "minimum timeout is accepted");
    expect(cisscanner::parse_bounded_decimal("65535", 1, 65535, value) && value == 65535,
           "maximum port is accepted");
    expect(cisscanner::parse_bounded_decimal("300", 1, 300, value) && value == 300,
           "maximum timeout is accepted");
    expect(!cisscanner::parse_bounded_decimal("", 1, 65535, value), "empty value is rejected");
    expect(!cisscanner::parse_bounded_decimal("0", 1, 65535, value), "zero is rejected");
    expect(!cisscanner::parse_bounded_decimal("65536", 1, 65535, value), "port overflow is rejected");
    expect(!cisscanner::parse_bounded_decimal("301", 1, 300, value), "timeout overflow is rejected");
    expect(!cisscanner::parse_bounded_decimal("-1", 1, 300, value), "negative value is rejected");
    expect(!cisscanner::parse_bounded_decimal("+22", 1, 65535, value), "explicit plus sign is rejected");
    expect(!cisscanner::parse_bounded_decimal("22x", 1, 65535, value), "trailing characters are rejected");
    expect(!cisscanner::parse_bounded_decimal(" 22", 1, 65535, value), "leading whitespace is rejected");
    expect(!cisscanner::parse_bounded_decimal("999999999999999999999", 1, 65535, value),
           "integer overflow is rejected");
    expect(!cisscanner::parse_bounded_decimal("1", 10, 1, value), "invalid bounds are rejected");

    if (failures != 0) {
        std::cerr << failures << " input validation test(s) failed.\n";
        return 1;
    }
    std::cout << "All input validation tests passed.\n";
    return 0;
}
