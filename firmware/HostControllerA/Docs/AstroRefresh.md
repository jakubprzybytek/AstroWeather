# Astro Data Refresh

## Overview

An **astro refresh** is one complete update of the forecast shown on the
display: fetch the payload from the AstroWeather API over WiFi, check it, parse
it, set the clock from it, and publish it to the local board and the five
remote boards. `AstroDataRefreshTask` owns the whole transaction; no other task
fetches, parses or maps astro data.

A refresh starts from switch 1, the `astro refresh` console command, `wifi set`
and `wifi test`, or the built-in schedule, which runs at 00:10, 06:10, 12:10
and 18:10 local time (every hour at :10 on a storm night, when the payload asks
for it) and retries failures with a growing delay. While it runs, the bottom
matrix row of the local board shows a progress bar; a successful refresh
replaces it with the aurora row.

Only the HostController firmware has this feature.

The payload contract is maintained on the server side in
[`sst/docs/api-payload.md`](../../../sst/docs/api-payload.md). This document
describes what the firmware actually accepts, and where that differs from the
contract. See [Payload as parsed](#payload-as-parsed).

The plan that led to this design is archived in
[archive/Astro_Data_Refresh_Implementation_Plan.md](archive/Astro_Data_Refresh_Implementation_Plan.md).

## Software

| File | Responsibility |
| --- | --- |
| `User/Inc/Astro/AstroDataRefreshTask.hpp`, `User/Src/Astro/AstroDataRefreshTask.cpp` | The refresh task: triggers, pipeline, schedule driver, status summaries; draws the display mapping and the progress bar. |
| `User/Inc/Astro/AstroDisplayMapper.hpp`, `User/Src/Astro/AstroDisplayMapper.cpp` | Pure display mapping: `AstroData` to the chain's boards' numerics and matrix rows, with the rows' levels and blinking. Tested by `tests/AstroDisplayMapperTests.cpp`. |
| `User/Inc/Astro/HourIndicator.hpp`, `User/Src/Astro/HourIndicator.cpp` | Pure current-hour indicator: the current night and column from the local time, and a row with that column one level brighter. Tested by `tests/HourIndicatorTests.cpp`. |
| `User/Inc/Astro/AstroProgressBar.hpp`, `User/Src/Astro/AstroProgressBar.cpp` | Pure progress bar: the row's columns and blink mask per step, and the outcome indicator's timing. Tested by `tests/AstroProgressBarTests.cpp`. |
| `../Common/Inc/Utils/Crc32.hpp` | The CRC-32 of the recheck. Tested by `../Common/tests/Crc32Tests.cpp`. |
| `User/Inc/Astro/AstroData.hpp` | The parsed model: six boards, the server `time`, `lastWeatherFetchTime` and the four aurora fetch times. |
| `User/Inc/Astro/AstroDataParser.hpp`, `User/Src/Astro/AstroDataParser.cpp` | Pure parser, no HAL or RTOS. Tested by `tests/AstroDataParserTests.cpp`. |
| `User/Inc/Astro/RefreshSchedule.hpp` | Pure schedule arithmetic: slots, retry delays, when a refresh is due. Tested by `tests/RefreshScheduleTests.cpp`. |
| `User/Src/MainLoopTask.cpp` | Switch 1 → `requestRefresh(RefreshTrigger::Switch1)`. |
| `User/Src/Console/AstroCommand.cpp` | `astro refresh`. |
| `User/Src/Console/SettingsCommand.cpp` | `wifi set` and `wifi test`, which request a `WifiTest` refresh. |
| `User/Src/Console/StatusCommand.cpp` | The `astro`, `weather` and `schedule` lines of `status`. |
| `User/Src/WiFi/St67HttpFetchTask.cpp` | The network fetch that the refresh waits on; see [WiFi.md](WiFi.md). |
| `User/Src/AstroWeather.cpp` | Calls `init(&display)` after the WiFi fetch task has started, then starts the task. |

`AstroDataRefreshTask` is a `Task<3840>` at `osPriorityNormal`. The parsed
`AstroData` (about 700 B), the clock sync and the formatted log lines all sit on
its stack; 2048 bytes overflowed once the clock sync was added. The task object
also holds its own 4096-byte response buffer (`APP_ST67_HTTP_MAX_RESPONSE_BYTES`).

## Triggers

Every trigger goes through the same call,
`AstroDataRefreshTask::requestRefresh(RefreshTrigger)`, which returns at once:

| Trigger | Log name | Source |
| --- | --- | --- |
| `Switch1` | `switch1` | `MainLoopTask`, on a switch 1 press. |
| `Console` | `console` | `astro refresh`. |
| `Scheduled` | `scheduled` | The task itself, when the schedule says a refresh is due. |
| `WifiTest` | `wifi-test` | `wifi set` and `wifi test`: a refresh used to exercise the credentials, which ends with a verdict line. |
| `Test` | `test` | `astro test`: one fetch of the server's demo forecast, `/device/astro/test` on the usual host with the usual key (`kTestPath`, passed to the fetch as `pathOverride`). The clock still syncs to its `time`, but the refresh is not recorded in the schedule, does not change the refresh interval, and does not update the weather fetch time `status` reports; the next `astro refresh` or scheduled slot brings the real forecast back. |

Only one refresh can be pending or running. A test-and-set of `active_` inside
a short critical section makes this race-free between `MainLoopTask`,
`ConsoleService` and the task itself. The result is one of:

| Result | When | Log |
| --- | --- | --- |
| `Accepted` | Idle; the run flag was posted. | `AstroDataRefresh trigger accepted source=<name>` |
| `Busy` | A refresh is pending or running. No second run is queued. | `AstroDataRefresh trigger ignored: active source=<name>` |
| `Unavailable` | The task has not started or has no display yet, or posting the thread flag failed. | `AstroDataRefresh trigger unavailable source=<name>` or `... trigger failed source=<name> status=<n>` |

`astro refresh` maps these to `OK astro-refresh=started`,
`ERR astro-refresh-busy` and `ERR astro-refresh-unavailable`. Any other line
starting with `astro` gets `ERR invalid-argument`. The command does not wait
for the refresh to finish; the outcome follows in the log. See
[Console.md](Console.md) for the exact replies of `wifi set` and `wifi test`.

## Refresh Pipeline

`executeRefresh()` runs these steps in order. Every path through it clears
`active_` and records an outcome.

1. **Fetch.** `FetchSt67Data()` hands the request to `St67HttpFetchTask` and
   waits. While it waits, the WiFi task's step (`FetchStage`) drives the
   progress bar. The result is logged:
   `AstroDataRefresh fetch status=<status> http=<code> bytes=<n> crc=<crc> detail=<n>`.
2. **CRC recheck.** The WiFi task computes a CRC-32 over the body as it
   receives it; the refresh task recomputes it over its own copy with
   `Crc32::compute()`, the standard reflected CRC-32
   (`AstroDataRefresh response crc-valid=0|1`). This checks the hand-over
   between the two tasks, not the network: the API has no checksum, and HTTP
   `Content-Length` is checked by the HTTP client.
3. **Raw payload log.** With a valid CRC, the body is logged in 64-character
   chunks, `AstroDataRefresh raw offset=<n> data="..."`, with every
   non-printable byte, including the line feeds, shown as `.`.
4. **Parse** into a local `AstroData`. The progress bar moves to its last
   segment first. A failure logs `AstroDataRefresh parse status=<status>` and
   leaves the display untouched.
5. **Last fetch times.** The response's `lastWeatherFetchTime` and aurora
   fetch times are kept for `status`. A later failed refresh leaves them
   alone, and so does `astro test`.
6. **Parsed data log**: one line for `lastWeatherFetchTime` and one for each
   aurora fetch time, such as `AstroDataRefresh lastGfzFetchTime=...` or
   `AstroDataRefresh lastOvationFetchTime=? (none)`, then for each board
   its `nightId`, the four numerics and the four matrix rows as hex.
7. **Clock sync** from the `time` record; see
   [RTC.md](RTC.md#sync-from-the-api). A missing or malformed `time` skips the
   sync with a warning but keeps the forecast.
8. **Publish** to every board of the chain and `Display::submit()`; see
   [Display Mapping](#display-mapping).
9. **Schedule outcome.** The scheduler records success or failure; a success
   with the clock set is also written to RTC backup register `DR1`. The next
   slot or retry is logged.
10. **Summary.** `lastRefresh()` gets the outcome, trigger, fetch status, HTTP
    status and finish tick, and `active_` is cleared.
11. **Progress indicator**: nothing more for success, as publishing already
    drew the aurora row over the bar; a blinking partial bar for failure. See
    [Progress Bar](#progress-bar).
12. `AstroDataRefresh complete source=<name> outcome=<outcome>`. This line is
    printed whatever the outcome, so it is not evidence of success on its own.
13. **WiFi test verdict**, for a `WifiTest` trigger only: one line saying
    whether the connection to the stored SSID worked and whether the forecast
    then came through, for example
    `WiFi test passed: connected to '<ssid>' (channel 6, -52 dBm) and fetched the forecast.`

The outcome is one of `ok`, `fetch-failed`, `crc-failed`, `parse-failed` and
`publish-failed`, or `never` before the first refresh. `publishDisplay()`
fails only when the task has no display, which `requestRefresh()` already
rules out, so `publish-failed` cannot happen in practice. A remote board that
does not answer is logged by the display code, not reported as a refresh
failure; see [Display.md](Display.md).

## Payload as Parsed

`parseAstroData()` in `AstroDataParser.cpp` reads the body one line at a time
into a 96-byte buffer, without allocating, and writes the result only once the
whole payload has validated.

### Lines and records

- Lines end in LF; a CR anywhere in a line is dropped, so CRLF works.
- Empty lines are skipped anywhere.
- A line may hold at most 95 characters. A longer line ends parsing there,
  which normally reports `truncated`.
- Each record is split at the first `=`. A non-empty line without `=` is
  `malformed`.
- The last line need not end in LF.

### Header

1. The first record must be `protocol`, and its value `3` or `4`. Version 4's numerics are display text; version 3's times and numbers are valid text too, so both are read the same way. Versions 1 (on/off cells) and 2 (no blinking levels, no aurora row) are rejected.
2. The second must be `configurationId`, with a value of at most 20
   characters. The value is not compared with the configuration requested.
3. Before `display=0`, `time`, `lastWeatherFetchTime`, the aurora fetch times
   and `refreshIntervalMinutes` are recognised in any order; only the first of
   each counts. Any other key is ignored.

| Record | Accepted form | Bad value |
| --- | --- | --- |
| `time` | `YYYY-MM-DDTHH:MM:SS` or `YYYY-MM-DDTHH:MM:SS.mmm`, a real date in 2000..2099, then optionally `Z` or a UTC offset `+HH:MM` / `-HH:MM` | Kept as present but invalid; the clock sync is skipped, the forecast is kept. |
| `lastWeatherFetchTime` | `YYYY-MM-DDTHH:MM:SS`, no milliseconds, with the same optional offset, or `?` for no weather | Kept as present but invalid; reported by `status`, the forecast is kept. |
| `lastGfzFetchTime`, `lastNoaaKpFetchTime`, `lastNoaaOutlookFetchTime`, `lastOvationFetchTime` | As `lastWeatherFetchTime`; `?` for none of that feed | As `lastWeatherFetchTime`. |

All may be absent.

### Display blocks

There must be exactly six blocks, `display=0` through `display=5`, in order.
Within each block the records must come in this order:

| # | Key | Value |
| --- | --- | --- |
| 1 | `board` | Exactly `num4x4_matrix5x21`. |
| 2 | `nightId` | Not validated; kept (up to 15 characters) for the log. |
| 3 | `numeric_0` | Display text: astronomical dusk, such as `19:31`, or `?`. |
| 4 | `numeric_1` | Display text: astronomical dawn, or `?`. |
| 5–9 | `matrix_0` … `matrix_4` | 21 characters from `0`–`3`, `a`–`c`, `*` and `?`, or the single `?`. `matrix_4` is the aurora. |
| 10 | `numeric_2` | Display text: the temperature at dusk, such as `12` or `d 12`, or `?`. |
| 11 | `numeric_3` | Display text: the night's minimum temperature, such as `F -3`, or `?`. |

- An unknown key anywhere in a block, or after the last block, is ignored.
- A known block key out of place is `missing-record`, as is a `display` record
  before the current block is complete, or after `display=5`.
- A numeric is kept as the text it is (`AstroNumericValue`, up to 11
  characters) and not checked: `NumericDisplay::setText()` draws it, and text
  it cannot show is the error pattern on that display alone, not a parse
  failure. A longer value is kept empty, which draws as the error pattern.
  Protocol 3 allowed a leading `+`, which is not in the character set; the
  server never sent one.
- In a matrix row, each character is one column: `0` off, `1`–`3` lit at that
  brightness level, `a`–`c` lit at level 1–3 and blinking (alternating with
  off), `*` the same as `c`, `?` off. A whole-row `?` is all off. The row is
  kept as four bit-planes, column *i* in bit *i*: `lit`, the level's two bits
  `level0` and `level1`, and `blink` (`AstroMatrixRow`). Version 1's `.` is
  rejected.
- `?` for a numeric is unavailable data: the unavailable pattern.

### Parse results

| Status | Log name | Cause |
| --- | --- | --- |
| `Success` | `success` | Six complete blocks. |
| `InvalidArgument` | `invalid-argument` | Empty body. |
| `Malformed` | `malformed` | A line with no `=`. |
| `UnsupportedProtocol` | `unsupported-protocol` | `protocol` is neither `3` nor `4`. |
| `UnsupportedBoard` | `unsupported-board` | `board` is not `num4x4_matrix5x21`. |
| `MissingRecord` | `missing-record` | `protocol` or `configurationId` not first, `configurationId` over 20 characters, or a block record missing or out of order. |
| `InvalidDisplay` | `invalid-display` | The first block is not `display=0`, or a block index is not the next one. |
| `InvalidMatrix` | `invalid-matrix` | A matrix row of the wrong length or with another character. |
| `Truncated` | `truncated` | The body ended, or a line was too long, before six complete blocks. |

### Differences from the contract

The firmware follows `api-payload.md` except in these details:

- The contract lists the header records in a fixed order. The firmware
  requires only `protocol` and `configurationId` in order and accepts the
  others in any order.
- The contract has one empty line between sections. The firmware ignores empty
  lines wherever they are.
- `configurationId` is limited to 20 characters by the firmware, not by the
  contract.
- The contract gives `time` always with milliseconds and both times always
  with a `+HH:MM` / `-HH:MM` UTC offset. The firmware also accepts whole
  seconds, no offset, and `Z`.
- The UTC offset is kept and shown by the log and `status`, but the RTC is set
  from the wall-clock part only; see [RTC.md](RTC.md#limits).
- A bad `time` or fetch time does not reject the payload; the
  contract's rejection rules cover only required records.
- `nightId` is not checked to be a date, and the numerics' text is not
  checked against the contract's meaning (a time, a temperature); a character
  the display cannot draw shows the error pattern on that display instead of
  rejecting the payload.
- The contract rejects a body shorter than its `Content-Length`. That check is
  in the HTTP client; the parser only sees whether six blocks arrived.
- An error payload (`error=...`, with HTTP 404 or 500) never reaches the
  parser: only a 2xx response with the expected content type counts as a
  successful fetch.

## Display Mapping

`AstroDisplayMapper::mapAll()` fills the boards and `publishDisplay()` then
submits them. Block *n* of the payload goes to the board at I2C address
`0x10 + n` (`Display/BoardChain.hpp`), whichever board that is:

| Block | I2C address |
| --- | --- |
| `display=0` | `0x10` |
| `display=1` | `0x11` |
| … | … |
| `display=4` | `0x14` |
| `display=5` | none for now |

The chain is five boards, `0x10` to `0x14`: the host and four display boards
(`kChainLength` in `BoardChain.hpp`). The server still sends six blocks; the
sixth is parsed and logged but not drawn. Re-introducing `0x15` means
`kChainLength` 6 and a `remoteBoard15` in `AstroWeather.cpp`.

The host reads its own address from its `ADDR_0`..`ADDR_2` straps at boot, the
same way a display board does (`Display::detectBoardAddress()`), and logs
`Display address 0x10: forecast block 0`. Its own display shows the block at
that address and the remote board object at that address is never used; the
other four go over I2C. A host with no straps fitted is `0x10`, so it
shows tonight, but only because of its address. A host strapped outside
`0x10`–`0x14` shows no block (logged as a warning, and `status` says so): all
five go to remote boards, and its progress bar is cleared when a refresh is
published.

On each board:

| Payload | Board element | How it is drawn |
| --- | --- | --- |
| `numeric_0` … `numeric_3` | Numerics 0–3 | `setText()`: right-aligned, `:` lights the colon, `.` the point of the character before it; `20:30`, `5:22`, `d 12`, `F-14` as sent; the server leaves out the hour's leading zero, so `5:22` shows as ` 5:22`. |
| `matrix_0` … `matrix_4` | Matrix rows 0–4 | `setRow()` with the lit columns, character *i* to column *i*; the level planes and the blink mask into the board's attributes. Unlit columns are left at full level, so a later `display row` lighting one shows it. On the local board row 4 replaces the progress bar. |

The numerics carry no attributes in the payload, so the mapper resets theirs
to plain (full level, no blink) on every board it draws; the clock re-applies
its blinking colon on its next redraw. What the levels and `*` look like is
described in [Display.md](../../Docs/Display.md#blink-and-brightness-levels).

A numeric `?` is drawn as the decimal point on all four digits and nothing in
the indicator slot. That is distinct from the numeric display's own error
pattern, segment D (an underscore) on all four digits, which text the display
cannot show gets instead: more than four positions, or a character outside its
set. The character set is in [Display.md](../../Docs/Display.md#text).

Only a fully parsed payload is published. After a fetch, CRC or parse failure
the display keeps whatever it showed.

### Current-hour indicator

On the board showing the current observing night, the column of the current
hour is drawn one level brighter in all five matrix rows, so the forecast
shows where the night stands:

| Cell in the payload | In the indicator column |
| --- | --- |
| `0` (off) | level 1 |
| `1` / `a` | level 2, still blinking for `a` |
| `2` / `b` | level 3, still blinking for `b` |
| `3` / `c` / `*` | level 2, still blinking for `c` and `*` |

A full cell drops to level 2 instead, so the column also shows in a row that is
full, such as the sun row in daylight or an overcast cloud row.

The night and the column come from the RTC's local time
(`HourIndicator::at()`). A night runs from noon to noon, as on the server:
from 00:00 to 11:59 it is the previous date's. Column *i* is local hour
14 + *i*, so 14:00â€“14:59 is column 0 and 10:00â€“10:59 the next morning is
column 20. From 11:00 to 13:59 there is no column and no indicator. The RTC
keeps local wall-clock time and the payload's columns are wall-clock hours, so
a DST change needs nothing special.

The board is the one whose block's `nightId` is the current night, not always
block 0. So after the noon rollover, until the 12:10 refresh succeeds, the
indicator is on board 1, and a forecast a day old still marks the right night.
If no board shows the current night, or the clock is not set, there is no
indicator.

`publishDisplay()` keeps each board's `nightId` and five rows (480 B in the
task object) and draws the indicator with the forecast. Between refreshes the
task checks the clock each time it wakes, at least once a minute, so the
column moves up to a minute after the hour. When it moves, the task redraws
the five rows of the board it leaves and of the board it lands on from the
kept rows, and submits. A remote board therefore gets one frame an hour, well
within its content lifetime. On the local board, row 4 is left alone while the
progress bar shows a refresh or its outcome, and after a failure's outcome has
cleared it, until the next publish.

A redraw replaces the whole rows, so a `display row` on the current night's
board lasts until the indicator next moves.

### Local numerics 2 and 3

On the local board, numeric 2 and numeric 3 have other owners, and both are on
by default. "Block 0" below is the host's block with no straps fitted; with
other straps it is the block at the host's address:

- **Numeric 2 shows the current sense reading** while `adc display` is on
  (default on). It is rewritten ten times a second, so block 0's dusk
  temperature is overwritten within 100 ms. See [CurrentSense.md](CurrentSense.md).
- **Numeric 3 shows the clock** while `time display` is on (default on). The
  clock redraws only when the minute changes, so block 0's minimum temperature
  shows for up to a minute after each refresh, then the time comes back. See
  [RTC.md](RTC.md#software).

So with the defaults, block 0's `numeric_2` and `numeric_3` are effectively
hidden. They show only with `adc display off` or `time display off`: turning
the owner off stops it writing (the clock blanks numeric 3 once, at the switch),
and the next refresh's value then stays. The refresh's clock sync wakes the
clock task, but while off it does not blank on a wake, so the minimum
temperature survives the refresh that drew it. Display setters are
last-writer-wins by design; there is no field ownership.

## Progress Bar

While a refresh runs, the bottom row (row 4) of the local board shows its
progress. The row is split into six segments, one per step:

| Segment | Columns | Step (`FetchStage`) |
| --- | --- | --- |
| 1 | 0–2 | Queued, starting the WiFi module |
| 2 | 3–6 | Joining WiFi |
| 3 | 7–9 | Getting an IP address |
| 4 | 10–13 | Downloading |
| 5 | 14–16 | Disconnecting |
| 6 | 17–20 | CRC check, parse and publish |

- Finished steps are solid; the current one blinks.
- **Success**: nothing is held. Publishing the forecast draws the aurora row
  (`matrix_4`) over the bar at once, so the bar disappears when the new
  forecast appears; the refresh task forgets the bar it drew, so the next
  refresh redraws it from scratch.
- **Failure**: the bar up to and including the failed step, all of it
  blinking, for 60 s, then clear. A fetch failure shows at the step the WiFi
  task stopped at; a CRC, parse or publish failure at segment 6.
- A new refresh clears the indicator at once.
- After a failure the row is clear, so tonight's aurora row stays blank until
  the next successful refresh, at most a retry delay away.

The blinking is the display's own blink attribute (1 Hz, see
[Display.md](../../Docs/Display.md#blink-and-brightness-levels)), so the row is drawn once
per change, as a `Row` of lit columns and a blink mask. The patterns and timing
are `AstroProgressBar`'s; the refresh task keeps its `Indicator` state and
draws the bar itself, from the WiFi task's progress callback and its own
wake-ups, using `Display::submitLocal()`, so it never costs I2C traffic and
the WiFi task never touches the display. A scheduled refresh shows
the same bar as a manual one; there are no quiet hours. Typical step times and
an SWD check of the row are in [Display.md](Display.md#refresh-progress).

## Schedule

`RefreshSchedule.hpp` is pure arithmetic on local seconds since 2000
(`Calendar::secondsSince2000()`) and RTOS ticks; the task reads the clock and
asks it.

### Slots

The device refreshes at **00:10, 06:10, 12:10 and 18:10 local time**. The
server ingests the Clear Outside weather at 00:00, 06:00, 12:00 and 18:00
Europe/Warsaw, so each refresh picks up weather at most 10 minutes old. The
12:10 slot also picks up the noon rollover, after which block 0 is the next
observing night. The RTC holds local time with DST applied, so the slots and
the server follow DST together.

The payload's `refreshIntervalMinutes` header record sets the slot interval:
`360` for the slots above, `60` on a storm night for every hour at :10, so the
aurora row and its nowcast stay current. The interval changes after the
refresh that carried it, and a value other than 60 or 360 (or none) keeps the
current one. It is not kept over a reset: the scheduler starts six-hourly and
switches at the next refresh, which on a storm night may be up to six hours
away.

### When a refresh is due

Only the time of the **last successful refresh** is kept. The latest slot is
done when that time is at or after the slot's start and a refresh has
succeeded since boot. So:

- **Any trigger counts.** A successful switch 1, `astro refresh` or
  `wifi test` refresh inside a slot means the scheduler skips that slot.
- **Missed slots are caught up once.** After a day offline one refresh runs,
  not four.
- **Clock steps.** A backward step makes the last success look like the
  future, so nothing runs until the next slot. A forward step past a slot
  runs it.
- **Unset clock.** With no success yet, or the clock not set after a power-up,
  a refresh is due at once. That refresh also sets the clock.
- **Reset.** The forecast is held in RAM, so after a reset or a flash a
  refresh is due at once, even inside a slot the kept last success already
  covers; otherwise the host would show "no data" until the next slot. A
  failure is then retried as below.

The last success is stored in RTC backup register `DR1`
(`RTC_ASTRO_REFRESH_BKP_REGISTER` in `Core/Inc/main.h`), next to the time
itself. `init()` restores it only when the clock is set and the register is
not zero. The restored time places the slots and fills `last ok` in
[`status`](Console.md#status), but does not make the current slot done. Like the time, it **survives a reset or flashing but not a power
loss**; see [RTC.md](RTC.md#reset-and-power-loss).

### Failures

A failed refresh, whatever started it, is retried after **2, 5, 10 and 20
minutes, then every 30 minutes**. Retries count RTOS ticks, so they also work
while the clock is unset. When the next slot starts, the backoff restarts from
it.

A fetch that failed for want of WiFi credentials (`no-wifi-credentials`) is
not retried: the next attempt is the next slot, or `wifi set`, which refreshes
by itself.

### Driver

There is no separate scheduler task. `run()` wakes at least every 60 seconds,
more often while it blinks an outcome, checks the schedule, and when a refresh
is due calls `requestRefresh(RefreshTrigger::Scheduled)` on itself. A slot
therefore starts up to a minute late, and the first refresh after boot runs
about a minute after start-up. After each refresh one of these is logged:

```text
AstroDataRefresh next scheduled at 18:10
AstroDataRefresh retry 2 in 5 min
AstroDataRefresh no retry without WiFi credentials; next scheduled at 18:10
```

Nothing is logged about the schedule while the clock is unset.

## Console

| Command | Effect |
| --- | --- |
| `astro refresh` | Request a refresh now. |
| `astro test` | Request a refresh of the demo forecast (`/device/astro/test`) once; the saved path is unchanged. |
| `wifi set <ssid> [password]` | Store credentials, then run a `WifiTest` refresh. |
| `wifi test` | Run a `WifiTest` refresh with the stored credentials. |
| `status` | Includes three lines on the refresh. |

The `status` lines are:

- `astro`: the last refresh's outcome, how long ago and what started it; for
  a failed fetch, the fetch status or HTTP code.
- `weather`: when the server last fetched the weather, from the last response
  that parsed, and how long ago.
- `schedule`: the next slot or retry and the last success, for example
  `schedule   every 6 h from 00:10; next 18:10; last ok 2026-09-23 12:11`, or
  `every hour (storm night)` on a storm night.

The exact text of each is in [Console.md](Console.md).

## Tests

Native tests, run with the other suites; see [Development.md](../../Docs/Development.md).

- `tests/AstroDataParserTests.cpp`: a valid six-block payload, time and matrix
  unavailable values, every matrix cell kind and its planes, the rejected
  version 1 rows, numerics kept as text (marks, text the display cannot show,
  over-long text kept empty), protocols 3 and 4, an unknown header key, and the
  `time` and `lastWeatherFetchTime` records in all their accepted and
  malformed forms, and the aurora fetch times.
- `tests/RefreshScheduleTests.cpp`: slot boundaries, retry delays, the first
  refresh being due at once, a success covering its slot, a manual refresh
  counting, missed slots caught up once, backoff and its reset at the next
  slot, tick wrap, no retry without credentials, an unset clock, clock
  steps both ways, and switching to hourly slots and back.
- `tests/AstroDisplayMapperTests.cpp`: numerics drawn as their text, `?` and
  the error pattern, matrix rows
  with their levels and blinking, the numerics' attributes reset, the aurora
  row replacing the progress bar on the local board and drawn on the remotes,
  each block on its board, and a parsed payload's `0`–`3`, `a`–`c`, `?` cells
  through to the board bits and levels.
- `tests/HourIndicatorTests.cpp`: the column for each hour, the noon
  rollover and no column from 11:00 to 13:59, nights across month and year
  ends and a leap day, the indicated level for each level, and a row's column
  raised with its blinking kept and the other columns untouched.
- `tests/AstroDisplayMapperTests.cpp` also draws the indicator through
  `mapMatrixRows()`: the levels on the board, the old column restored when it
  moves, and the local progress row left alone.
- `tests/AstroProgressBarTests.cpp`: segment layout, the segment per stage, the
  fetching rows with the current step's blink mask, the failed segment per
  outcome, the success hold, the blinking failure bar per failed step and its
  60 s end, and tick wrap.
- `../Common/tests/Crc32Tests.cpp`: the check value, known vectors, empty input and
  piecewise updates.

Not covered by tests:

- Most parser rejections: unsupported protocol or board, missing and
  out-of-order records, bad display indexes, bad times and matrices,
  over-long lines, truncation, and `configurationId` over 20 characters.
- The refresh task itself: triggers and the busy guard, the pipeline order,
  drawing the mapping and the bar on the display, and restoring `DR1`; finding
  the current night's board and moving the indicator on the hour.
- `astro refresh` and the `status` lines.

These have been checked on hardware only.

## Open Items

- **Stale data after the noon rollover.** If the 12:10 refresh keeps failing,
  every board shows data one night old: block 0 is the night that has just
  ended. The payload holds six consecutive nights, so the firmware could keep
  the last parsed `AstroData` (about 700 B) and, at local noon, publish it
  shifted by one night (board 0 shows what board 1 showed, board 5 the
  unavailable pattern), for up to five days offline. It should shift only
  while the clock is set, and compare the stored `nightId` of board 0 with the
  current observing night rather than count noons, so a reset or a clock step
  cannot shift twice.
- **Low-power wake.** A low-power mode would replace the 60-second wake with
  an RTC alarm set to `RefreshSchedule::nextSlotStart()` or the next retry.
