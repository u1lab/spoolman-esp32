#include "platform.h"
#include "screen.h"
#include "server.h"
#include "spoolman.h"
#ifdef ARDUINO
#include <Arduino.h>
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
