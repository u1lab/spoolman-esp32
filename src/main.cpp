#include "platform.h"
#include "server.h"
#include "spoolman.h"
#ifdef ARDUINO
#include <Arduino.h>
void setup() {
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
    delay(20);
}
#else
int main() {
    sys::start();
    spoolmanStart();
    serve();
}
#endif
