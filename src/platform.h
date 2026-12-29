#pragma once
// Everything that differs between the ESP32 and a computer (the "native" build is used for tests).
#include <stdint.h>
#include <string>
#include <vector>
namespace sys {
void start();
uint32_t ms();
void sleep(uint32_t ms);
std::string wczytaj(const char *name);                  // read a file from flash, "" when missing
bool zapisz(const char *name, const std::string &data); // write to a temporary file, then rename: a power cut never leaves half a database
int port();
// Wi-Fi
bool setupMode(); // the setup access point is on
std::vector<std::string> networks();
void connect(const std::string &ssid, const std::string &password); // also remembers them
std::string ip();                                                   // home network address, "" when not connected
void loop();
} // namespace sys
