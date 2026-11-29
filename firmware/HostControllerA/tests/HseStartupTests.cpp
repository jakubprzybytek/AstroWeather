// Formatting of the crystal start-up time (Clock/HseStartup.hpp).

#include <Clock/HseStartup.hpp>

#include <Expect.hpp>

#include <cstring>

namespace {

using Test::expect;

void expectDisplay(uint32_t us, const char* expected)
{
    char text[8];
    HseStartup::formatDisplay(us, text, sizeof(text));
    expect(std::strcmp(text, expected) == 0, expected);
}

void expectText(uint32_t us, const char* expected)
{
    char text[16];
    HseStartup::formatText(us, text, sizeof(text));
    expect(std::strcmp(text, expected) == 0, expected);
}

void testDisplay()
{
    expectDisplay(0U, "H0.00");
    expectDisplay(2457U, "H2.45");
    expectDisplay(9999U, "H9.99");
    expectDisplay(10000U, "H10.0");
    expectDisplay(12345U, "H12.3");
    expectDisplay(99999U, "H99.9");
    expectDisplay(100000U, "H100");
    expectDisplay(999999U, "H999");
    expectDisplay(1000000U, "H---");
    expectDisplay(4000000000U, "H---");
}

void testText()
{
    expectText(0U, "0.000 ms");
    expectText(2450U, "2.450 ms");
    expectText(100000U, "100.000 ms");
    expectText(4294967295U, "4294967.295 ms");
}

void testLate()
{
    expect(!HseStartup::late(99999U), "under 100 ms is in time");
    expect(HseStartup::late(100000U), "100 ms is late: the HAL would have given up");
}

} // namespace

int main()
{
    testDisplay();
    testText();
    testLate();
    return Test::finish("HseStartup");
}
