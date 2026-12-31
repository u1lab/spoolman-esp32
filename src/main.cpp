#include "platform.h"
#include "screen.h"
#include "server.h"
#include "spoolman.h"
#ifdef ARDUINO
#include <Arduino.h>
#include <algorithm>
void setup() {
#ifdef SCREEN
    screenStart();
#endif
    sys::start();
    spoolmanStart();
    xTaskCreatePinnedToCore(
        [](void *) {
            serve();
            vTaskDelete(nullptr);
        },
        "web", 24576, nullptr, 1, nullptr, 0);
}
void loop() {
    sys::loop();
#ifdef SCREEN
    screenLoop();
#ifdef USB_SCREENSHOT // for documentation: send "S" over USB, get the length and a PNG
    if (Serial.available() && Serial.read() == 'S') {
        const std::string p = screenPng();
        Serial.printf("\nPNG %u\n", (unsigned)p.size());
        for (size_t i = 0; i < p.size();)
            i += Serial.write((const uint8_t *)p.data() + i, std::min<size_t>(256, p.size() - i));
    }
#endif
#endif
    delay(20);
}
#else
int main() {
    sys::start();
#ifdef SCREEN
    screenStart();
#endif
    spoolmanStart();
    serve();
}
#endif
