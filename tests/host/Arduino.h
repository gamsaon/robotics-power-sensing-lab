#pragma once
#include <algorithm>
#include <cstdint>
#include <cstdlib>
#include <iomanip>
#include <iostream>
#include <string>

// Only the subset of the Uno API used by src/main.cpp.
#define F(x) x
constexpr uint8_t A4 = 18, A5 = 19, LED_BUILTIN = 13;
constexpr int HIGH = 1, LOW = 0, OUTPUT = 1;

inline unsigned long tick = 0;
inline unsigned long millis() { return tick; }
inline void delay(unsigned long) {}
inline void delayMicroseconds(unsigned int) {}
inline void pinMode(int, int) {}
inline void digitalWrite(int, int) {}
inline void analogWrite(int, int) {}
inline int digitalRead(int) { return 0; }
inline int analogRead(int) { return 0; }
inline int constrain(int v, int lo, int hi) { return std::clamp(v, lo, hi); }

struct String : std::string {
    using std::string::string;
    using std::string::operator=;
    bool startsWith(const char *prefix) const { return rfind(prefix, 0) == 0; }
    String substring(size_t pos) const { return substr(pos).c_str(); }
    long toInt() const { return std::strtol(c_str(), nullptr, 10); }
    void trim() {
        erase(0, find_first_not_of(" \t\r\n"));
        erase(find_last_not_of(" \t\r\n") + 1);
    }
};

struct Console {
    void begin(unsigned long) {}
    int available() { return 0; }
    int read() { return -1; }
    template <typename T> void print(const T &v) { std::cout << v; }
    void print(uint8_t value) { std::cout << static_cast<unsigned>(value); }
    void print(float value, int decimals) {
        std::cout << std::fixed << std::setprecision(decimals) << value;
    }
    void println(const char *text) { std::cout << text << '\n'; }
};
inline Console Serial;
