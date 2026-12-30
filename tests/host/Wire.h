#pragma once
#include <cstdint>

// Inject two big-endian input registers. Other reads always return zero.
struct RegisterInput {
    int16_t bus = 0, shunt = 0;
    bool shunt_ok = true;
    uint8_t reg = 0;
    unsigned pos = 0;

    void begin() {}
    void setWireTimeout(unsigned long, bool) {}
    void setClock(unsigned long) {}
    void beginTransmission(uint8_t) { pos = 0; }
    void write(uint8_t data) {
        if (pos++ == 0) reg = data;
    }
    int endTransmission() { return 0; }
    int requestFrom(uint8_t, uint8_t count) {
        pos = 0;
        return (reg == 0x01 && !shunt_ok) ? 0 : count;
    }
    uint8_t read() {
        const uint16_t word = reg == 0x01 ? shunt : (reg == 0x02 ? bus : 0);
        return pos++ == 0 ? word >> 8 : word & 0xff;
    }
};
inline RegisterInput Wire;
