#include "Arduino.h"
#include "Wire.h"

void printTelemetry();
void handleCommand(const String &command);

int main(int argc, char **argv) {
    for (int i = 1; i < argc; ++i)
        handleCommand(argv[i]);

    while (std::cin >> Wire.bus >> Wire.shunt >> Wire.shunt_ok) {
        tick += 200;
        printTelemetry();
    }
    return std::cin.eof() ? 0 : 1;
}
