// The LED pattern of each boot stage (Debug/BootProgress.hpp).

#include <Debug/BootProgress.hpp>

#include <Expect.hpp>

#include <cstring>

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

void expectFlags(uint32_t flags, const char* expected)
{
    char text[48];
    BootProgress::formatUsbFlags(flags, text, sizeof(text));
    expect(std::strcmp(text, expected) == 0, expected);
}

void testUsbFlags()
{
    expectFlags(0U, "none");
    expectFlags(0x0400U, "RESET");
    expectFlags(0x0C00U, "SUSP RESET");
    expectFlags(0xFF80U, "CTR PMAOVR ERR WKUP SUSP RESET SOF ESOF L1REQ");
    expectFlags(0x001FU, "none"); // endpoint number and direction, not flags

    char small[8];
    BootProgress::formatUsbFlags(0xFF80U, small, sizeof(small));
    expect(std::strcmp(small, "CTR") == 0, "a short buffer keeps the whole names that fit");
}

void testStageNames()
{
    expect(std::strcmp(BootProgress::stageName(BootProgress_SchedulerStarting), "scheduler started") == 0,
           "stage 3 name");
    expect(std::strcmp(BootProgress::stageName(9U), "unknown") == 0, "an unknown stage");
}

void expectHalt(const BootProgress::Record& record, const char* expected)
{
    char text[64];
    BootProgress::formatHalt(record, text, sizeof(text));
    expect(std::strcmp(text, expected) == 0, expected);
}

void testHalt()
{
    BootProgress::Record record = {};
    expectHalt(record, "");
    record.haltCode = BootProgress_HaltHardFault;
    record.haltAddress = 0x0801F2C4U;
    expectHalt(record, ", HALTED: hard fault at 0x0801F2C4");
    record.haltCode = BootProgress_HaltAssert;
    expectHalt(record, ", HALTED: assert at 0x0801F2C4");
    record.haltCode = BootProgress_HaltStackOverflow;
    std::memcpy(record.haltTask, "MainLoopTask", sizeof(record.haltTask)); // fills it, no terminator
    expectHalt(record, ", HALTED: stack overflow in 'MainLoopTask'");
    std::memcpy(record.haltTask, "Log", 4);
    expectHalt(record, ", HALTED: stack overflow in 'Log'");
}

} // namespace

int main()
{
    testPatterns();
    testStagesDiffer();
    testUsbFlags();
    testStageNames();
    testHalt();
    return Test::finish("BootProgress");
}
