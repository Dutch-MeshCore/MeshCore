#!/bin/bash
set -eu -o pipefail
cd "$(dirname "$0")/.."
for cpu in ESP32_PLATFORM NRF52_PLATFORM; do
  exe=$(mktemp)
  g++ -std=c++11 -D"$cpu" -Wall -Wextra -Werror -O2 sentinel/check.cpp -o "$exe"
  echo "$cpu"
  if [ "$#" -gt 0 ]; then python3 sentinel/replay.py "$1" | "$exe"; else "$exe" </dev/null; fi
  rm -f "$exe"
done
