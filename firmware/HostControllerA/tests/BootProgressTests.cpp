// The LED pattern of each boot stage (Debug/BootProgress.hpp).

#include <Debug/BootProgress.hpp>

#include <Expect.hpp>

namespace {

using Test::expect;

bool same(BootProgress::Leds a, BootProgress::Leds b)
{
    return a.led1 == b.led1 && a.led2 == b.led2;
}

void testPatterns()
{
    using BootProgress::leds;
    expect(same(leds(BootProgress_NotStarted), {false, false}), "not started: both off");
    expect(same(leds(BootProgress_MainEntered), {false, true}), "main entered: LED_2");
    expect(same(leds(BootProgress_ClockReady), {true, false}), "clock ready: LED_1");
    expect(same(leds(BootProgress_SchedulerStarting), {true, true}), "scheduler: both on");
}

void testStagesDiffer()
{
    const BootProgress_Stage stages[] = {BootProgress_NotStarted, BootProgress_MainEntered,
                                         BootProgress_ClockReady, BootProgress_SchedulerStarting};
    for (BootProgress_Stage a : stages) {
        for (BootProgress_Stage b : stages) {
            if (a != b) {
                expect(!same(BootProgress::leds(a), BootProgress::leds(b)), "stages differ");
            }
        }
    }
}

} // namespace

int main()
{
    testPatterns();
    testStagesDiffer();
    return Test::finish("BootProgress");
}
