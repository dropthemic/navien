#!/bin/sh
# Run from the repository checkout. Uses the actual protocol types and a host log sink.
set -eu
cd "$(dirname "$0")"
test -f ../esphome/components/navien/navien_proto.h || { echo "Missing component source" >&2; exit 1; }
tmp=$(mktemp -d)
trap 'rm -rf "$tmp"' EXIT
mkdir -p "$tmp/esphome/core" "$tmp/esphome/components/sensor" "$tmp/esphome/components/uart"
touch "$tmp/esphome/core/component.h" "$tmp/esphome/core/log.h" \
  "$tmp/esphome/components/sensor/sensor.h" "$tmp/esphome/components/uart/uart.h"
cat > "$tmp/test.cpp" <<'CPP'
#include <cassert>
#include <cstdio>
#include <string>
#include <vector>
std::vector<std::string> lines;
#define ESP_LOGW(tag, ...) do { char line[768]; int n = std::snprintf(line, sizeof line, __VA_ARGS__); \
  assert(n > 0 && n < 768); lines.emplace_back(line); } while (0)
#include "recirc_watch.h"
using namespace esphome::navien;
int main() {
  RecircWatch watch;
  WATER_DATA w{};
  auto report = [&](uint32_t t, uint8_t flags) {
    w.recirculation_enabled = flags;
    watch.water_status(w, false, t, "periodic");
  };
  report(1, 2);
  watch.requested(false, 2);
  for (unsigned i = 0; i < 12; ++i) {
    report(100 + 400*i, 0);
    watch.announced(480 + 400*i);
    watch.checksum_error(481 + 400*i, i % 2 ? 'S' : 'C');
  }
  assert(lines.empty());
  report(5300, 2);
  assert(lines.size() == 2);
  assert(lines.front().find("timing=periodic") != std::string::npos);
  assert(lines.back() == "HISTORY up_ms=5300 flags=02 gap_after_tx=1 "
    "p=[420/800,820/400,1220/400,1620/400,2020/400] "
    "w=[800/00,1200/00,1600/00,2000/00,2400/00,2800/00,3200/00,3600/00,4000/00,4400/00] "
    "crc=[S419/1,C819/1,S1219/1,C1619/1,S2019/1]");
  report(5400, 2);
  assert(lines.size() == 2);
  report(5500, 0);
  watch.requested(true, 5600);
  watch.written(SCHEDULED_RECIRC_ON_CMD, sizeof(SCHEDULED_RECIRC_ON_CMD), 5610);
  report(5900, 2);
  assert(lines.size() == 3 && lines.back().find("OFF->ON") == 0);
  report(6000, 0);
  report(6400, 2);
  assert(lines.back().find("gap_after_tx=0 p=[] w=[400/00] crc=[]") != std::string::npos);
  watch = {};
  report(UINT32_MAX - 699, 1);
  watch.checksum_error(UINT32_MAX - 599, 'S');
  for (unsigned i = 0; i < 6; ++i) watch.announced(UINT32_MAX - 399 + i * 10);
  assert(lines.back().find("BOOT ") == 0 && lines.back().find("timing=periodic") != std::string::npos);
  report(100, 2);
  assert(lines.back().find("p=[450/800,460/800,470/800,480/800,490/800] w=[800/01] crc=[S700/-]") != std::string::npos);
}
CPP
"${CXX:-c++}" -std=c++17 -Wall -Werror=format -I"$tmp" -I. -I../esphome/components/navien "$tmp/test.cpp" -o "$tmp/test"
"$tmp/test"
echo "Rolling history checks passed."
