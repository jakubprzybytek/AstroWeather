# AstroWeather

AstroWeather shows whether the coming nights are good for observing the sky. A
serverless API combines astronomy (astronomical dusk and dawn, twilight and moon) with weather
forecasts for a configured location and serves them as a compact text payload.
A Wi-Fi host board fetches that payload every 6 hours and shows six observing
nights on LED displays: its own and up to five chained display boards.

```text
weather supplier ──> sst API (AWS) ──HTTP──> host board ──I2C──> display boards (up to 5)
 (Clearoutside)       GET /astro/{id}       STM32G0B1 +           same PCB, no Wi-Fi
                                            ST67W611M1 Wi-Fi
```

## Repository layout

| Folder | What it holds | Start here |
| --- | --- | --- |
| [`sst/`](sst/) | The server: an [SST](https://sst.dev/) app on AWS (API Gateway, Lambda, DynamoDB, CloudFront), the weather ingestion jobs and a web UI | [architecture](sst/docs/architecture.md) |
| [`firmware/HostControllerA/`](firmware/HostControllerA/) | Firmware for the Wi-Fi host board (STM32G0B1) | [README](firmware/HostControllerA/README.md) |
| [`firmware/DisplayController/`](firmware/DisplayController/) | Firmware for the remote display boards (STM32G070): local display and the I2C link to the host; runs on the first display board | [README](firmware/DisplayController/README.md) |
| [`firmware/Common/`](firmware/Common/) | Code compiled into both firmware images: display encoding and multiplexing, the SCT2xxx driver, the I2C message, task helpers, and their native tests | [README](firmware/Common/README.md) |
| [`firmware/Bypass/`](firmware/Bypass/) | Bench firmware for a separate STM32G0B0 board: a USB-to-UART bridge for talking to and flashing the ST67W611M Wi-Fi module | [README](firmware/Bypass/README.md) |
| [`firmware/Docs/`](firmware/Docs/) | Documentation shared by the firmware projects: development workflow, display, I2C, testing, utilities | [README](firmware/Docs/README.md) |
| [`pcb/`](pcb/) | KiCad schematic and PCB of the board. One design is populated as the host or as a display board | [README](pcb/Docs/README.md) |

## Documentation

**Server (`sst/docs/`)**

- [architecture.md](sst/docs/architecture.md): components, data flow, storage, deployment stages
- [api.md](sst/docs/api.md) and [api-payload.md](sst/docs/api-payload.md): the forecast endpoint and its text payload, which the firmware parses
- [clearoutside-weather-supplier.md](sst/docs/clearoutside-weather-supplier.md): the weather source in use
- [meteosource-weather-supplier.md](sst/docs/meteosource-weather-supplier.md): evaluation of a possible second source
- [aurora-forecast-supplier.md](sst/docs/aurora-forecast-supplier.md): evaluation of aurora forecast sources
- [development.md](sst/docs/development.md): setup, local development and deployment
- [testing.md](sst/docs/testing.md): unit and integration tests

**Firmware**

Each firmware project starts with a README that lists its features and links
the document for each; documents shared by the projects are in
[firmware/Docs](firmware/Docs/README.md).

- [HostControllerA README](firmware/HostControllerA/README.md): what the host firmware does, its feature status table, quick start and documents
- [DisplayController README](firmware/DisplayController/README.md): the display board firmware, its feature status table, pins and documents
- [Common README](firmware/Common/README.md): the code shared by both firmware images
- [Development.md](firmware/Docs/Development.md): build, flash, debug, connecting over USB, CubeMX rules, for every project
- [Console.md](firmware/HostControllerA/Docs/Console.md): every console command, including Wi-Fi and server settings

**Hardware ([`pcb/Docs`](pcb/Docs/README.md))**

- [Hardware_Review.md](pcb/Docs/Hardware_Review.md): design review, open issues, and measured current draw
- [Display-Issues.md](pcb/Docs/Display-Issues.md): hardware problems seen on the LED displays, such as the prototype's matrix column faults around `U505`
- [Display_Board_Purchasing.md](pcb/Docs/Display_Board_Purchasing.md) and [Display_Board_BOM.csv](pcb/Docs/Display_Board_BOM.csv): parts for the display boards

## Status

- The server is deployed in stages (`prod`, `int`, ...; see
  [architecture.md](sst/docs/architecture.md#web-ui)); the host board fetches
  from the `int` stage.
- The host board fetches, shows and schedules the forecast. The first display
  board runs the DisplayController firmware on the host's I2C bus. See the feature table in the
  [firmware README](firmware/HostControllerA/README.md#features).
- The prototype host board carries hand rework for hardware issues that are not
  yet in the design files. See [Hardware_Review.md](pcb/Docs/Hardware_Review.md#issues-sorted-by-severity).

## Getting started

- **Server:** [sst/docs/development.md](sst/docs/development.md).
- **Firmware:** the [quick start](firmware/HostControllerA/README.md#quick-start)
  in the firmware README, then [Development.md](firmware/Docs/Development.md)
  to build and flash. The board is pointed at the server with the `api` and
  `wifi` console commands.
