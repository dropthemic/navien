# Original NPE-240A recirculation observations

Single-unit field report using an ESP32-S3 and RS-485, shinerblue b11ccfa5 with receive checks and edge diagnostics, before rolling history was added. These observations predate both rebased builds. Times are relative to driver events. No personal logs or network identifiers are included.

| Observation | Unrequested permission rises (9) | Requested rises (3) |
| --- | ---: | ---: |
| Age of last local presence write | 419–429 ms | 1921–4341 ms |
| Interval since last valid OFF report | 792–810 ms | 399–400 ms |
| Longest incomplete-body wait during the entire OFF window | 199–211 ms | 19–20 ms |
| CRC failures per OFF window | 5–10 | 0 |

All nine unexpected edges had req=0, tx_on=0, rx_on=0, tx_other=0 and other=0. The maximum observed gap between presence writes was 5088 ms. Each edge was followed by a reported pump start within six seconds. Device uptime advanced across all events. The requested events included two manual tests and one scheduled enable.

The comparison windows differ in duration. Counts and maxima do not establish when a failure occurred. Local writes do not prove successful reception. No collision, watchdog duration or controller timeout has been established. The observed timing motivates a controlled experiment.

Compare identical schedules on the periodic and experimental builds. Record OFF duration, unexpected edges per OFF hour, pump starts, morning enable and communication errors. Check for unavailable periods, reboots, missed commands and changes to power or temperature. An uneventful night is preliminary evidence. A passive bus trace would help distinguish wire timing from buffering and parser delays.
