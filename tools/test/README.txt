Offline tests for the pedalboard firmware (no hardware needed).

  bash tools/test/run.sh

Needs g++ (with libssl-dev for -lcrypto) and node. See the comments in run.sh for what it covers and what it cannot.
stub/      stand-ins for the Arduino / ESP32 libraries (WiFi, WebServer, HTTPClient, NetworkClientSecure, Update, ...)
dtest.cpp  the simulated unit and its checks
pagetest.js  runs the web page's script against the unit's real /api/state output
