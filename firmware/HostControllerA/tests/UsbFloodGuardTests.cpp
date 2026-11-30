// The flood count of the USB interrupt guard (Device/UsbFloodGuard.hpp).

#include <Device/UsbFloodGuard.hpp>

#include <Expect.hpp>

namespace {

using Test::expect;

void testNormalTrafficPasses()
{
    UsbFloodGuard::Detector detector;
    for (int tick = 0; tick < 100; ++tick) {
        for (int i = 0; i < 20; ++i) {
            expect(!detector.interrupt(), "20 interrupts a millisecond is normal");
        }
        detector.tick();
    }
}

void testFloodTrips()
{
    UsbFloodGuard::Detector detector;
    for (uint32_t i = 0; i < UsbFloodGuard::kMaxPerTick; ++i) {
        expect(!detector.interrupt(), "up to the limit");
    }
    expect(detector.interrupt(), "one past the limit is a flood");
    expect(detector.interrupt(), "stays a flood until the tick");
    detector.tick();
    expect(!detector.interrupt(), "the tick starts a new count");
}

// The periods at which retries happen, from the first pause on.
void testBackoff()
{
    UsbFloodGuard::Backoff backoff;
    const bool expected[] = {
        true,                                          // 1
        false, true,                                   // 3
        false, false, false, true,                     // 7
        false, false, false, false, false, false, false, true, // 15
        false, false, false, false, false, false, false, true, // 23: stays at 8
    };
    for (bool retry : expected) {
        expect(backoff.second() == retry, "retry after 1, 2, 4, 8, 8 periods");
    }
    backoff.reset();
    expect(backoff.second(), "after a reset, the next period retries");
}

} // namespace

int main()
{
    testNormalTrafficPasses();
    testFloodTrips();
    testBackoff();
    return Test::finish("UsbFloodGuard");
}
