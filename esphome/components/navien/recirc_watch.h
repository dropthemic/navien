#pragma once
#include <cstdint>
#include <cstdio>
#include "esphome/core/log.h"
#include "navien_proto.h"
#ifdef USE_ESP32
#include <esp_system.h>
#endif

namespace esphome::navien {

// One link, one NPE (source 0x50). Observe only. Counters wrap with millis().
struct RecircWatch {
  struct Window {
    uint32_t start = 0, present = 0, max_gap = 0;
    uint32_t bad_crc = 0, bad_len = 0, bad_hdr = 0;
    uint32_t tx_on = 0, tx_off = 0, tx_other = 0, rx_on = 0, water = 0;
    uint32_t last_off_ms = 0, max_rx_wait_ms = 0, short_status = 0;
    uint8_t prev_flags = 0, prev_heat = 0, prev_sys = 0;
  } window;
  uint32_t total_tx_on = 0, total_tx_off = 0, total_tx_other = 0;
  uint32_t wait_start = 0;
  bool waiting = false;
  bool off = false, have_present = false;
  bool have_first_water = false, boot_logged = false;
  uint32_t first_water_ms = 0;
  uint8_t first_flags = 0, first_heat = 0, first_sys = 0;
  uint32_t last_present = 0, last_request = 0, last_tx = 0;
  char request = '?', tx = '?';

  // Fixed storage only. Ages are computed with unsigned millis subtraction.
  template<typename T, unsigned N> struct Ring {
    T items[N]{};
    unsigned next = 0, count = 0;
    void push(T value) {
      items[next] = value;
      next = (next + 1) % N;
      if (count < N) ++count;
    }
    T &recent(unsigned i) { return items[(next + N - 1 - i) % N]; }
    const T &recent(unsigned i) const { return items[(next + N - 1 - i) % N]; }
    void clear() { next = count = 0; }
  };
  struct WaterSample { uint32_t ms; uint8_t flags; };
  struct CrcSample { uint32_t ms, since_present; char kind; bool known; };
  struct PresenceSample { uint32_t ms, interval; };
  Ring<PresenceSample, 5> presence_history;
  unsigned pending_presence = 0;
  Ring<WaterSample, 10> water_history;
  Ring<CrcSample, 5> crc_history;

  void checksum_error(uint32_t now, char kind) {
    ++window.bad_crc;
    crc_history.push({now, now - last_present, kind, have_present});
  }

  void log_history(uint32_t now, uint8_t flags, bool announced_in_gap) const {
    // At most 110 + 140 + 120 characters for the three lists, including commas.
    char buf[400];
    size_t used = 0;
    auto add = [&](const char *fmt, auto... args) {
      const size_t room = sizeof(buf) - used;
      const int n = std::snprintf(buf + used, room, fmt, args...);
      if (n > 0) used += static_cast<size_t>(n) < room ? static_cast<size_t>(n) : room - 1;
    };
    add("%s", "p=[");
    for (unsigned i = 0; i < presence_history.count; ++i) {
      const auto &p = presence_history.recent(i);
      add("%s%lu/%lu", i ? "," : "", (unsigned long) (now - p.ms), (unsigned long) p.interval);
    }
    add("%s", "] w=[");
    for (unsigned i = 0; i < water_history.count; ++i) {
      const auto &w = water_history.recent(i);
      add("%s%lu/%02X", i ? "," : "", (unsigned long) (now - w.ms), (unsigned) w.flags);
    }
    add("%s", "] crc=[");
    for (unsigned i = 0; i < crc_history.count; ++i) {
      const auto &c = crc_history.recent(i);
      add("%s%c%lu/", i ? "," : "", c.kind, (unsigned long) (now - c.ms));
      if (c.known) add("%lu", (unsigned long) c.since_present);
      else add("%s", "-");
    }
    add("%s", "]");
    const uint32_t interval = now - window.last_off_ms;
    // A long reporting interval spanning a presence write is a clue, not proof of loss.
    const bool gap = announced_in_gap && interval >= 600;
    ESP_LOGW("navien.watch", "HISTORY up_ms=%lu flags=%02X gap_after_tx=%u %s",
             (unsigned long) now, (unsigned) flags, (unsigned) gap, buf);
  }

  static int reset_code() {
#ifdef USE_ESP32
    return static_cast<int>(esp_reset_reason());
#else
    return -1;
#endif
  }

  void requested(bool enable, uint32_t now) {
    request = enable ? '1' : '0';
    last_request = now;
  }

  // Only count the portion of a gap that overlaps the observed OFF window.
  uint32_t gap(uint32_t now) const {
    uint32_t begin = window.present ? last_present : window.start;
    return now - begin;
  }

  void announced(uint32_t now) {
    if (off) {
      uint32_t elapsed = gap(now);
      if (elapsed > window.max_gap) window.max_gap = elapsed;
      ++window.present;
      presence_history.push({now, 0});
      if (pending_presence < presence_history.count) ++pending_presence;
    }
    have_present = true;
    last_present = now;
  }

  // Only measure incomplete bodies. Never reset the parser or schedule a TX.
  void begin_wait(uint32_t now) {
    if (off && !waiting) {
      waiting = true;
      wait_start = now;
    }
  }

  void end_wait(uint32_t now) {
    if (!waiting) return;
    waiting = false;
    const uint32_t elapsed = now - wait_start;
    if (elapsed > window.max_rx_wait_ms) window.max_rx_wait_ms = elapsed;
  }

  void written(const uint8_t *data, uint8_t len, uint32_t now) {
    if (len != sizeof(SCHEDULED_RECIRC_ON_CMD) || data[6] != 0x4F) return;
    if (data[11] == 0x08 || data[11] == 0x10) {
      bool enable = data[11] == 0x08;
      tx = enable ? '1' : '0';
      last_tx = now;
      if (enable) ++total_tx_on;
      else ++total_tx_off;
      if (off) {
        if (enable) ++window.tx_on;
        else ++window.tx_off;
      }
      return;
    }
    // Count non-recirc actuator commands (power, setpoint, hotbutton); skip all-zero follow-ups.
    if (data[8] != 0 || data[9] != 0 || data[10] != 0 || data[11] != 0) {
      ++total_tx_other;
      if (off) ++window.tx_other;
    }
  }

  void water_status(const WATER_DATA &w, bool other, uint32_t now, const char *timing) {
    // Multiple writes during one RX stall share the same bracketing samples.
    const bool announced_in_gap = pending_presence != 0;
    while (pending_presence) {
      presence_history.recent(--pending_presence).interval = now - window.last_off_ms;
    }
    if (!have_first_water) {
      have_first_water = true;
      first_water_ms = now;
      first_flags = w.recirculation_enabled;
      first_heat = w.heating_mode;
      first_sys = w.system_status;
    }
    if (!boot_logged && now >= 10000) {
      boot_logged = true;
      ESP_LOGW("navien.watch",
          "BOOT up_ms=%lu reset=%d first_ms=%lu first_flags=%02X first_heat=%02X first_sys=%02X "
          "flags=%02X heat=%02X sys=%02X req=%c other=%u total_tx_on=%lu total_tx_off=%lu total_tx_other=%lu timing=%s",
          (unsigned long) now, reset_code(), (unsigned long) first_water_ms,
          (unsigned) first_flags, (unsigned) first_heat, (unsigned) first_sys,
          (unsigned) w.recirculation_enabled, (unsigned) w.heating_mode, (unsigned) w.system_status,
          request, (unsigned) other,
          (unsigned long) total_tx_on, (unsigned long) total_tx_off, (unsigned long) total_tx_other, timing);
    }
    if (!(w.recirculation_enabled & RECIRC_STATUS_FLAG_SCHEDULED_ON)) {
      if (!off) {
        presence_history.clear();
        water_history.clear();
        crc_history.clear();
        window = {};
        window.start = now;
        off = true;
      }
      water_history.push({now, w.recirculation_enabled});
      window.last_off_ms = now;
      window.prev_flags = w.recirculation_enabled;
      window.prev_heat = w.heating_mode;
      window.prev_sys = w.system_status;
      ++window.water;
      return;
    }
    if (!off) return; // no boot alarm or repeated warnings while ON
    off = false;
    uint32_t tail = gap(now);
    if (tail > window.max_gap) window.max_gap = tail;
    ESP_LOGW("navien.watch",
        "OFF->ON up_ms=%lu off_ms=%lu req=%c req_age_ms=%lu tx=%c tx_age_ms=%lu "
        "tx_on=%lu tx_off=%lu tx_other=%lu rx_on=%lu present=%lu present_age_ms=%lu "
        "max_gap_ms=%lu crc=%lu bad_len=%lu bad_hdr=%lu water_off=%lu prev_age_ms=%lu "
        "other=%u flags=%02X heat=%02X sys=%02X prev_flags=%02X prev_heat=%02X prev_sys=%02X "
        "max_rx_wait_ms=%lu short_status=%lu total_tx_on=%lu total_tx_off=%lu total_tx_other=%lu timing=%s",
        (unsigned long) now, (unsigned long) (now - window.start), request,
        (unsigned long) (request == '?' ? 0 : now - last_request), tx,
        (unsigned long) (tx == '?' ? 0 : now - last_tx),
        (unsigned long) window.tx_on, (unsigned long) window.tx_off,
        (unsigned long) window.tx_other, (unsigned long) window.rx_on,
        (unsigned long) window.present,
        (unsigned long) (have_present ? now - last_present : UINT32_MAX),
        (unsigned long) window.max_gap, (unsigned long) window.bad_crc,
        (unsigned long) window.bad_len, (unsigned long) window.bad_hdr,
        (unsigned long) window.water, (unsigned long) (now - window.last_off_ms),
        (unsigned) other,
        (unsigned) w.recirculation_enabled, (unsigned) w.heating_mode, (unsigned) w.system_status,
        (unsigned) window.prev_flags, (unsigned) window.prev_heat, (unsigned) window.prev_sys,
        (unsigned long) window.max_rx_wait_ms, (unsigned long) window.short_status,
        (unsigned long) total_tx_on, (unsigned long) total_tx_off, (unsigned long) total_tx_other, timing);
    // An explicit ON request followed by an ON write in this window is expected.
    if (request != '1' || tx != '1' || window.tx_on == 0)
      log_history(now, w.recirculation_enabled, announced_in_gap);
  }
};

inline RecircWatch recirc_watch;
}  // namespace esphome::navien
