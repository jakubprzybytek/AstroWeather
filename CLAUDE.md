# AstroWeather

Wi-Fi display of observing conditions: a serverless API (`sst/`, SST on AWS), firmware for the host and display boards (`firmware/`, STM32) and the board design (`pcb/`, KiCad). The layout and every document: [README.md](README.md).

## Server

Before running, testing or shipping anything under `sst/`, read [sst/docs/development.md](sst/docs/development.md): stages, the device key, tests, delivery and the deviations.

## Docs

At the end of a larger change, bring the docs in line with the `sync-docs` skill (`.claude/skills/sync-docs/`): it knows which document describes which code, and its checks must pass.

## Firmware

Before building, testing, flashing or debugging anything under `firmware/`,
read [firmware/Docs/Development.md](firmware/Docs/Development.md) and follow it:
the toolchain `PATH`, the CMake presets, the native tests, flashing and SWD
reads, the USB CDC console, and the CubeMX rules. Take every firmware change
through its [Development Cycle](firmware/Docs/Development.md#development-cycle):
change, native tests, build, flash, check on the board, docs, commit, push.

- **Check the MCU before every flash or SWD read** unless you have just seen
  which board the ST-LINK is on
  ([Which Board Is on the ST-LINK](firmware/Docs/Development.md#which-board-is-on-the-st-link)).
  There is one ST-LINK, moved by hand between boards, and the programmer
  writes any image to any STM32G0 without a warning.
- A change under `firmware/Common/` is compiled into both firmwares: build
  and test both.
- Each firmware build adds one to the project's committed `BUILD_NUMBER`;
  commit it with the change it was built from.
