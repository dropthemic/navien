# Experimental original NPE-A reply timing

This branch ports [shinerblue's command mode](https://github.com/htumanyan/navien/pull/96) onto upstream c44e462 with the receive buffer guard and ESPHome logging changes. The main power switch now waits for reported state on boot. Explicit power commands still work. Water bodies require all 34 bytes used by the upstream models, and gas bodies must include the high byte of cumulative space heat usage (36 bytes minimum).

## Selecting the component

For the original NPE-240A, replace the **local external component block** in an existing diagnostic YAML with the following. Keep the same credentials, UART, INFO logging, 768-byte logger buffer, main power removal and command mode settings. Pin the ref to a tested commit for repeat builds.

```yaml
external_components:
  - source:
      type: git
      url: https://github.com/dropthemic/navien
      ref: npe-a-sync-timing
    components: [navien]
```

Set `command_mode: navilink` on the primary Navien sensor. The optional `command_mode_status` text sensor reports the mode. Auto selects NaviLink on original NPE, and legacy otherwise. This experiment adapts the previous fork’s synchronization work (3f822e3). Forced NaviLink waits for primary model detection. Only original NPE in NaviLink mode uses synchronized replies. A valid primary water or gas report of the expected size opens one slot 75–115 ms after reading its body. New input cancels the slot and a missed deadline skips the reply. One queued command replaces a presence write. Command repetitions can therefore be sent faster than on the periodic branch. Other models forced into NaviLink retain the periodic policy. The mode entity still reads navilink. Verify the synchronized startup log and build ref separately. Timing refers to software scheduling. Actual wire times can differ.

Validate, compile and test under supervision before any unattended run. Verify hot water, setpoint, power, mode, connection and a manual OFF and ON cycle. Retain a known working binary and YAML for rollback. Switching a Git ref does not change an installed device until a new build is flashed.

## What the monitor measures

The primary unit's scheduled permission bit arms an OFF window. A rising edge emits one OFF->ON summary. The monitor counts attempted UART writes, not receipt by the heater. Use an independent pump history to verify whether the pump ran. BOOT appears on a valid water sample after 10 s and can be missed by a late API subscriber.

HISTORY follows an edge unless there was an ON request and the last local recirculation write was ON in the same OFF window. Match logs by up_ms. Entries are newest first, in milliseconds.

- p contains up to five presence writes, each as age / interval between valid water reports surrounding that write.
- w contains up to ten prior water reports as age / raw hex permission flags.
- crc contains up to five errors as status (S) or control (C), age / delay since last presence write. A dash indicates no known previous write.
- gap_after_tx flags a water interval of at least 600 ms across a presence write at the edge. It cannot establish packet loss or a collision.

Run `sh tests/run.sh` and `sh tests/test-history.sh` plus `sh tests/test-startup.sh` on a workstation with a C++17 compiler. See [field observations](npe-a-observations.md) for the original symptom and validation criteria.

## Example from the upstream water fixture

```text
F7 05 50 50 90 22 42 00 00 25 14 56 49 49 00 00
00 00 00 00 88 C2 00 20 02 00 00 00 21 03 99 08
00 02 00 00 00 00 00 00 65
```

In WATER_FRAME from tests/frames.h, zero-based byte 5 is 0x22 (34 payload bytes). Byte 8 is 0x00 (idle). Byte 33 is 0x02, so scheduled recirculation is allowed even though the heating mode is idle. These are unscaled bit fields. Byte 40 is the checksum. The length guard runs before any visitor reads fields, including the NHB-H fields at offsets 35 and 39.

## Startup and connection health

Add this optional text entity alongside `command_mode_status` on the Navien sensor:

```yaml
transmission_timing:
  name: "${friendly_name} Transmission Timing"
```

Command Mode retains its existing values. Transmission Timing reports the shared bus policy. Auto and forced NaviLink start at `awaiting_model`. They wait for a recognized primary model in a valid gas report before sending replies or encoding requests. An unknown model leaves startup passive. Only the most recent pending request per category is retained, and requests expire at eight seconds. Explicit legacy mode starts immediately.

The selected policy is `legacy`, `periodic` or (on the experimental branch for an original NPE) `status_synchronized`. BOOT and OFF->ON include `timing=`. Check the entity after connecting because startup messages can be missed.

A single invalid length, checksum failure or interrupted read does not clear sensor readings. Connection Status goes OFF after a polling interval without valid reports for this unit (default poll interval 5 seconds). The last readings remain visible. Check Connection Status before acting on them. Each group resumes publishing only with fresh data. A gas report alone cannot confirm pump status.
