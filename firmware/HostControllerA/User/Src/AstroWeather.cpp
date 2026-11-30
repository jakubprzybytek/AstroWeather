#include <AstroWeather.hpp>

#include <Astro/AstroDataRefreshTask.hpp>
#include <Clock/ClockTask.hpp>
#include <Clock/HseStartup.hpp>
#include <Console/ConsoleService.hpp>
#include <Debug/BootProgress.hpp>
#include <Debug/LogService.hpp>
#include <Debug/PulseLed.hpp>
#include <Device/HsiTrim.hpp>
#include <Device/Eeprom24AA04.hpp>
#include <Device/I2cBus.hpp>
#include <Device/SCT2xxx.hpp>
#include <Device/UsbFloodGuard.hpp>
#include <Display/BootScreens.hpp>
#include <Display/BufferedDisplayBoard.hpp>
#include <Display/DisplayAddress.hpp>
#include <Display/DisplaySyncTask.hpp>
#include <Display/Display.hpp>
#include <Display/LowBrightness.hpp>
#include <Display/PcbDisplayBoard.hpp>
#include <MainLoopTask.hpp>
#include <Sensors/CurrentSenseTask.hpp>
#include <Settings/SettingsStore.hpp>
#include <Utils/SwitchInput.hpp>
#include <WiFi/St67HttpFetchTask.hpp>

#include "main.h"

#include <array>

extern SPI_HandleTypeDef hspi3;
extern I2C_HandleTypeDef hi2c1;
extern TIM_HandleTypeDef htim2;

// Declared before its clients: within a translation unit static objects are
// constructed in declaration order, and the boards below hold a reference to it.
Device::I2cBus i2c1Bus(hi2c1);

SCT2xxx localSct(&hspi3, SCT_ENABLE_GPIO_Port, SCT_ENABLE_Pin,
                 SCT_LATCH_GPIO_Port, SCT_LATCH_Pin);

Display::PcbDisplayBoard localBoard(
    localSct, htim2,
    {DISPLAY_1_EN_GPIO_Port, DISPLAY_2_EN_GPIO_Port, DISPLAY_3_EN_GPIO_Port,
     DISPLAY_4_EN_GPIO_Port, DISPLAY_5_EN_GPIO_Port},
    {DISPLAY_1_EN_Pin, DISPLAY_2_EN_Pin, DISPLAY_3_EN_Pin, DISPLAY_4_EN_Pin,
     DISPLAY_5_EN_Pin});

// One remote board per chain position, 0x10 to 0x14 (Display/BoardChain.hpp).
// The one at the host's own address is never used: the local board shows that
// block instead.
Display::BufferedDisplayBoard remoteBoard10(i2c1Bus, 0x10U);
Display::BufferedDisplayBoard remoteBoard11(i2c1Bus, 0x11U);
Display::BufferedDisplayBoard remoteBoard12(i2c1Bus, 0x12U);
Display::BufferedDisplayBoard remoteBoard13(i2c1Bus, 0x13U);
Display::BufferedDisplayBoard remoteBoard14(i2c1Bus, 0x14U);

Display::Display display(localBoard, {&remoteBoard10, &remoteBoard11,
                                      &remoteBoard12, &remoteBoard13,
                                      &remoteBoard14});

Device::Eeprom24AA04 settingsEeprom(i2c1Bus);

Settings::Store settingsStore(settingsEeprom);

namespace {

// The start-up steps that read the settings, run by MainLoopTask before its
// boot screens. The settings EEPROM is on the display bus, so the read waits
// for the scheduler: before it, FreeRTOS keeps interrupts masked, the HAL tick
// stands still and an I2C timeout never expires. A display board without
// firmware holds SCL high from its ROM bootloader, which hung the host there.
// Now the read fails after its timeout and the host boots on defaults.
void startWithSettings() {
  // Measured in main() before the clocks were set up (HseStartup.hpp). A late
  // start is a warning, so the error log keeps it across resets.
  {
    const uint32_t us = HseStartup::microseconds();
    char took[16];
    HseStartup::formatText(us, took, sizeof(took));
    if (HseStartup::late(us)) {
      LogService::instance().logf(LogService::Level::Warn,
                                  "Crystal started late: %s (the HAL gives up at 100 ms)", took);
    } else {
      LogService::instance().logf(LogService::Level::Info, "Crystal started in %s", took);
    }
  }

  // How far the boot before the last reset got, and how many USB interrupts
  // it took: a host that hung with both LEDs lit shows here whether USB
  // was flooding it (Debug/BootProgress.hpp).
  {
    BootProgress::Record before = {};
    if (BootProgress::previous(before)) {
      char flags[48];
      BootProgress::formatUsbFlags(before.usbFlags, flags, sizeof(flags));
      char halted[64];
      BootProgress::formatHalt(before, halted, sizeof(halted));
      // A halt is a warning, so the error log keeps it for 'errors'.
      LogService::instance().logf(before.haltCode != 0U ? LogService::Level::Warn : LogService::Level::Info,
                                  "Before this reset: boot stage %s, %lu USB interrupts (%s)%s",
                                  BootProgress::stageName(before.stage),
                                  static_cast<unsigned long>(before.usbInterrupts), flags, halted);
    } else {
      LogService::instance().logf(LogService::Level::Info,
                                  "Before this reset: no record (power was off)");
    }
  }

  // Before any task that reads the settings starts: load() takes no mutex.
  // Log the outcome rather than the values, since they include credentials.
  // A failed read is a warning, so the error log keeps it.
  const Settings::LoadResult loaded = settingsStore.load();
  LogService::instance().logf(
      (loaded == Settings::LoadResult::ReadFailed) ? LogService::Level::Warn
                                                   : LogService::Level::Info,
      "Settings load=%s stored=%s",
      (loaded == Settings::LoadResult::Ok)
          ? "ok"
          : ((loaded == Settings::LoadResult::ReadFailed) ? "read-failed" : "defaulted"),
      Settings::Store::describe(settingsStore.lastDecode()));

  // The HSI trim measured on the bench ('time hsi'); before the refresh
  // starts, so the host's timeline runs at the trimmed rate from frame 1.
  if (settingsStore.values().hsiTrim != HsiTrim::kDefault) {
    HsiTrim::set(settingsStore.values().hsiTrim);
    LogService::instance().logf(LogService::Level::Info, "HSI trim %u",
                                static_cast<unsigned>(settingsStore.values().hsiTrim));
  }

  CurrentSenseTask::instance().setLoggingEnabled(settingsStore.values().adcLogEnabled);
  CurrentSenseTask::instance().setDisplayEnabled(settingsStore.values().adcDisplayEnabled);
  CurrentSenseTask::instance().setDisplay(&display);
  CurrentSenseTask::instance().start();
  ConsoleService::instance().init(&display);
  ConsoleService::instance().setEeprom(&settingsEeprom);
  ConsoleService::instance().setSettings(&settingsStore);
  ConsoleService::instance().start();
  // Before the displays light up, so a saved low brightness applies from the first frame.
  LowBrightness::set(settingsStore.values().lowBrightness);
  // "No data" until the first astro refresh; the clock and the current
  // readout then take over their own numeric displays. It shows once
  // MainLoopTask has run the boot screens; the first slot-test frame is
  // latched before the refresh starts, rather than whatever the drivers held
  // at reset.
  localBoard.setState(Display::noDataState());
  localBoard.show(Display::slotTestState(0U), Display::BoardAttributes{});
  localBoard.start();
  ClockTask::instance().setDisplayEnabled(settingsStore.values().clockDisplayEnabled);
  // A saved trim beyond RtcTrim::kMaxTrimPpm was measured for the LSI the RTC
  // ran from before HSE / 32 (+19300 ppm on the first board). Applied to the
  // crystal it would make the clock 2 % wrong, so it is dropped here, in RAM;
  // the next save of any setting writes 0.
  if (!RtcTrim::isValidPpm(settingsStore.values().clockTrimPpm)) {
    LogService::instance().logf(LogService::Level::Warn,
                                "Clock trim %+ld ppm was for the LSI; using 0",
                                static_cast<long>(settingsStore.values().clockTrimPpm));
    settingsStore.values().clockTrimPpm = 0;
  }
  if (!ClockTask::instance().setTrim(settingsStore.values().clockTrimPpm)) {
    LogService::instance().logf(LogService::Level::Error, "Clock trim %ld ppm not applied",
                                static_cast<long>(settingsStore.values().clockTrimPpm));
  }
  ClockTask::instance().setDisplay(&display);
  ClockTask::instance().start();
  // After localBoard.start(): the sync carries its refresh timeline.
  DisplaySyncTask::instance().init(&i2c1Bus, &display);
  DisplaySyncTask::instance().start();

  // Before the fetch task starts: it reads the credentials on every connect.
  HostController::SetSt67CredentialSource(&settingsStore);
  HostController::StartSt67HttpFetchTask();
  HostController::AstroDataRefreshTask::instance().init(&display);
  HostController::AstroDataRefreshTask::instance().start();
}

} // namespace

// Runs from main() before osKernelStart(), so nothing here may block on the
// scheduler or touch I2C (see startWithSettings()); the tasks started below
// only run once it is up.
void AstroWeather_Init() {
  // LED_1 is the heartbeat, driven by localBoard's refresh interrupt on the
  // timeline the display boards follow (Display/Timeline.hpp).
  // LED2: switch presses and USB CDC, I2C and ST67 SPI traffic; before the
  // USB device starts.
  activityLed().init();

  LogService::instance().init();
  LogService::instance().start();

  // The host's place in the chain comes from its straps, as on a display
  // board; before anything submits, so no frame goes to its own address.
  display.setLocalAddress(Display::detectBoardAddress());
  if (display.localInChain()) {
    LogService::instance().logf(LogService::Level::Info,
                                "Display address 0x%02X: forecast block %u",
                                static_cast<unsigned>(display.localAddress()),
                                static_cast<unsigned>(Display::chainPosition(display.localAddress())));
  } else {
    LogService::instance().logf(LogService::Level::Warn,
                                "Display address 0x%02X is outside 0x10-0x14: no forecast block",
                                static_cast<unsigned>(display.localAddress()));
  }

  MainLoopTask::instance().init(activityLed(), &settingsStore, &display, &startWithSettings);
  MainLoopTask::instance().start();
  // The flood guard logs from MainLoopTask: the timer task's stack is too
  // small for logf().
  UsbFloodGuard::start(MainLoopTask::instance().getHandle(), MainLoopTask::kEventUsbFlood);
  Utils::SwitchInput::instance().attach(
      MainLoopTask::instance().getHandle(), MainLoopTask::kEventSwitch1,
      MainLoopTask::kEventSwitch2);
}
