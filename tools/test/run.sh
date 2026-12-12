#!/bin/bash
# Offline checks for the pedalboard firmware. Run from anywhere:  bash tools/test/run.sh
#  1. compiles the sketch against stand-ins for the ESP32 libraries (with address/undefined-behaviour checking) and runs
#     the simulated unit: screens, menus, WiFi mode, the web server routes, GitHub check/install (mocked), failures
#  2. runs the web page's real script in a fake browser against the unit's real state data (catches a broken page)
# It cannot test the real radio, the real secure connection or the real memory use: those still need the board.
set -e
here="$(cd "$(dirname "$0")" && pwd)"
repo="$(cd "$here/../.." && pwd)"
b=/tmp/pedalboard-test
rm -rf "$b"; mkdir -p "$b/pedalboard"
cp "$repo"/ESP_Pedalboard/*.h "$b/pedalboard/"
cp "$repo/ESP_Pedalboard/ESP_Pedalboard.ino" "$b/pedalboard/pedalboard.ino"
cp -r "$here/stub" "$here/dtest.cpp" "$here/pagetest.js" "$b/"
cd "$b"
g++ -std=c++17 -g -fsanitize=address,undefined -Istub -Ipedalboard -o dt dtest.cpp -lcrypto
g++ -std=gnu++11 -fsyntax-only -Istub -Ipedalboard dtest.cpp          # the older compiler mode the Arduino toolchain is closest to
out="$(./dt 2>&1)"
echo "$out" | grep -E "FAIL|pushes=|github tests" || true
echo "$out" | grep -q "fails=0" || { echo "SIMULATION FAILED"; exit 1; }
echo "$out" | grep -q "github tests reached the end" || { echo "SIMULATION DID NOT REACH THE END"; exit 1; }
node pagetest.js || { echo "WEB PAGE TEST FAILED"; exit 1; }
echo "ALL OFFLINE CHECKS PASSED"
