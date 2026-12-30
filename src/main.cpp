#include <Arduino.h>
#include <Wire.h>

constexpr uint8_t I2C_SDA_PIN = A4;
constexpr uint8_t I2C_SCL_PIN = A5;
constexpr uint8_t LED_Q1_PIN = 9;
constexpr uint8_t MOTOR_Q2_PIN = 3;
constexpr uint8_t STATUS_LED_PIN = LED_BUILTIN;

constexpr uint8_t INA226_ADDRESS = 0x40;
constexpr unsigned long TELEMETRY_INTERVAL_MS = 200;
constexpr unsigned long SELF_TEST_STEP_MS = 900;
constexpr float ADC_REFERENCE_VOLTAGE = 5.0f;
constexpr float ADC_MAX_VALUE = 1023.0f;
constexpr float SHUNT_RESISTOR_OHMS = 0.05f;
constexpr float TELEMETRY_FILTER_ALPHA = 0.18f;
constexpr float CURRENT_DEADBAND_A = 0.005f;
constexpr uint16_t INA226_CONFIG_VALUE = 0x4127;
constexpr uint16_t INA226_CALIBRATION_VALUE = 0x0066; // 0.05 ohm shunt, 1 mA/bit Current_LSB.

unsigned long lastTelemetryAt = 0;
unsigned long selfTestStepStartedAt = 0;
uint8_t inaAddress = INA226_ADDRESS;
uint8_t detectedInaAddress = 0;
uint8_t q1Pwm = 0;
uint8_t q2Pwm = 0;
uint8_t selfTestStep = 0;
bool selfTestRunning = false;
bool hasFilteredTelemetry = false;
float filteredBusVoltage = 0.0f;
float filteredShuntVoltageMv = 0.0f;
float filteredCurrentA = 0.0f;
float filteredPowerW = 0.0f;
String commandBuffer;

bool readIna226RegisterOnce(uint8_t reg, int16_t &value)
{
    Wire.beginTransmission(inaAddress);
    Wire.write(reg);
    if (Wire.endTransmission() != 0)
    {
        return false;
    }

    delayMicroseconds(100);

    if (Wire.requestFrom(inaAddress, static_cast<uint8_t>(2)) != 2)
    {
        return false;
    }

    const uint8_t highByte = Wire.read();
    const uint8_t lowByte = Wire.read();
    value = static_cast<int16_t>((highByte << 8) | lowByte);
    return true;
}

bool readIna226Register(uint8_t reg, int16_t &value)
{
    for (uint8_t attempt = 0; attempt < 3; attempt++)
    {
        if (readIna226RegisterOnce(reg, value))
        {
            return true;
        }
        delay(2);
    }

    return false;
}

bool writeIna226Register(uint8_t reg, uint16_t value)
{
    Wire.beginTransmission(inaAddress);
    Wire.write(reg);
    Wire.write(static_cast<uint8_t>(value >> 8));
    Wire.write(static_cast<uint8_t>(value & 0xff));
    return Wire.endTransmission() == 0;
}

uint8_t scanIna226Address()
{
    for (uint8_t address = 0x40; address <= 0x4f; address++)
    {
        Wire.beginTransmission(address);
        if (Wire.endTransmission() == 0)
        {
            return address;
        }
    }

    return 0;
}

void configureIna226()
{
    detectedInaAddress = scanIna226Address();
    if (detectedInaAddress != 0)
    {
        inaAddress = detectedInaAddress;
    }

    writeIna226Register(0x00, INA226_CONFIG_VALUE);
    writeIna226Register(0x05, INA226_CALIBRATION_VALUE);
}

void applyQ1Pwm(uint8_t pwm)
{
    q1Pwm = pwm;
    analogWrite(LED_Q1_PIN, q1Pwm);
    digitalWrite(STATUS_LED_PIN, (q1Pwm > 0 || q2Pwm > 0) ? HIGH : LOW);
}

void applyQ2Pwm(uint8_t pwm)
{
    q2Pwm = pwm;
    analogWrite(MOTOR_Q2_PIN, q2Pwm);
    digitalWrite(STATUS_LED_PIN, (q1Pwm > 0 || q2Pwm > 0) ? HIGH : LOW);
}

void allOutputsOff()
{
    applyQ1Pwm(0);
    applyQ2Pwm(0);
    selfTestRunning = false;
    selfTestStep = 0;
}

void stopSelfTest()
{
    selfTestRunning = false;
    selfTestStep = 0;
}

float applyDeadband(float value, float deadband)
{
    return (value > -deadband && value < deadband) ? 0.0f : value;
}

float smoothValue(float previous, float next)
{
    return previous + (next - previous) * TELEMETRY_FILTER_ALPHA;
}

int readAnalogStable(uint8_t pin)
{
    analogRead(pin);
    delayMicroseconds(200);
    return analogRead(pin);
}

void updateFilteredTelemetry(float busVoltage, float shuntVoltageMv, float currentA, float powerW)
{
    if (!hasFilteredTelemetry)
    {
        filteredBusVoltage = busVoltage;
        filteredShuntVoltageMv = shuntVoltageMv;
        filteredCurrentA = currentA;
        filteredPowerW = powerW;
        hasFilteredTelemetry = true;
        return;
    }

    filteredBusVoltage = smoothValue(filteredBusVoltage, busVoltage);
    filteredShuntVoltageMv = smoothValue(filteredShuntVoltageMv, shuntVoltageMv);
    filteredCurrentA = smoothValue(filteredCurrentA, currentA);
    filteredPowerW = smoothValue(filteredPowerW, powerW);
}

void printTelemetry()
{
    const int sdaAnalog = readAnalogStable(I2C_SDA_PIN);
    const int sclAnalog = readAnalogStable(I2C_SCL_PIN);
    const uint8_t sdaDigital = digitalRead(I2C_SDA_PIN);
    const uint8_t sclDigital = digitalRead(I2C_SCL_PIN);
    const float sdaVoltage = sdaAnalog * (ADC_REFERENCE_VOLTAGE / ADC_MAX_VALUE);
    const float sclVoltage = sclAnalog * (ADC_REFERENCE_VOLTAGE / ADC_MAX_VALUE);
    int16_t configRaw = 0;
    int16_t busRaw = 0;
    int16_t shuntRaw = 0;
    int16_t calibrationRaw = 0;
    int16_t manufacturerRaw = 0;
    int16_t dieRaw = 0;

    const bool inaConfigOk = readIna226Register(0x00, configRaw);
    const bool inaBusOk = readIna226Register(0x02, busRaw);
    const bool inaShuntOk = readIna226Register(0x01, shuntRaw);
    const bool inaCalibrationOk = readIna226Register(0x05, calibrationRaw);
    const bool inaManufacturerOk = readIna226Register(0xfe, manufacturerRaw);
    const bool inaDieOk = readIna226Register(0xff, dieRaw);
    const bool inaOk = inaConfigOk && inaBusOk && inaShuntOk;

    if (!inaManufacturerOk && !inaDieOk)
    {
        detectedInaAddress = scanIna226Address();
        if (detectedInaAddress != 0)
        {
            inaAddress = detectedInaAddress;
        }
    }

    const float rawBusVoltage = inaBusOk ? busRaw * 0.00125f : 0.0f;
    const float rawShuntVoltageMv = inaShuntOk ? shuntRaw * 0.0025f : 0.0f;
    const float rawCurrentA = inaShuntOk ? applyDeadband((rawShuntVoltageMv / 1000.0f) / SHUNT_RESISTOR_OHMS, CURRENT_DEADBAND_A) : 0.0f;
    const float rawPowerW = inaOk ? rawBusVoltage * rawCurrentA : 0.0f;

    if (inaOk)
    {
        updateFilteredTelemetry(rawBusVoltage, rawShuntVoltageMv, rawCurrentA, rawPowerW);
    }

    Serial.print(F("{\"t\":"));
    Serial.print(millis());
    Serial.print(F(",\"q1\":"));
    Serial.print(q1Pwm > 0 ? 1 : 0);
    Serial.print(F(",\"q1_pwm\":"));
    Serial.print(q1Pwm);
    Serial.print(F(",\"q2\":"));
    Serial.print(q2Pwm > 0 ? 1 : 0);
    Serial.print(F(",\"q2_pwm\":"));
    Serial.print(q2Pwm);
    Serial.print(F(",\"test\":"));
    Serial.print(selfTestRunning ? 1 : 0);
    Serial.print(F(",\"ina_ok\":"));
    Serial.print(inaOk ? 1 : 0);
    Serial.print(F(",\"ina_addr\":"));
    Serial.print(inaAddress);
    Serial.print(F(",\"i2c_found_addr\":"));
    Serial.print(detectedInaAddress);
    Serial.print(F(",\"sda_d\":"));
    Serial.print(sdaDigital);
    Serial.print(F(",\"scl_d\":"));
    Serial.print(sclDigital);
    Serial.print(F(",\"sda_v\":"));
    Serial.print(sdaVoltage, 3);
    Serial.print(F(",\"scl_v\":"));
    Serial.print(sclVoltage, 3);
    Serial.print(F(",\"config_ok\":"));
    Serial.print(inaConfigOk ? 1 : 0);
    Serial.print(F(",\"config_raw\":"));
    Serial.print(static_cast<uint16_t>(configRaw));
    Serial.print(F(",\"cal_ok\":"));
    Serial.print(inaCalibrationOk ? 1 : 0);
    Serial.print(F(",\"cal_raw\":"));
    Serial.print(static_cast<uint16_t>(calibrationRaw));
    Serial.print(F(",\"bus_raw\":"));
    Serial.print(busRaw);
    Serial.print(F(",\"shunt_raw\":"));
    Serial.print(shuntRaw);
    Serial.print(F(",\"bus_v_raw\":"));
    Serial.print(rawBusVoltage, 3);
    Serial.print(F(",\"shunt_mv_raw\":"));
    Serial.print(rawShuntVoltageMv, 3);
    Serial.print(F(",\"current_a_raw\":"));
    Serial.print(rawCurrentA, 3);
    Serial.print(F(",\"power_w_raw\":"));
    Serial.print(rawPowerW, 3);
    Serial.print(F(",\"bus_v\":"));
    Serial.print(filteredBusVoltage, 3);
    Serial.print(F(",\"shunt_mv\":"));
    Serial.print(filteredShuntVoltageMv, 3);
    Serial.print(F(",\"current_a\":"));
    Serial.print(filteredCurrentA, 3);
    Serial.print(F(",\"power_w\":"));
    Serial.print(filteredPowerW, 3);
    Serial.print(F(",\"ina_mfg_ok\":"));
    Serial.print(inaManufacturerOk ? 1 : 0);
    Serial.print(F(",\"ina_die_ok\":"));
    Serial.print(inaDieOk ? 1 : 0);
    Serial.print(F(",\"ina_mfg\":"));
    Serial.print(static_cast<uint16_t>(manufacturerRaw));
    Serial.print(F(",\"ina_die\":"));
    Serial.print(static_cast<uint16_t>(dieRaw));
    Serial.println(F("}"));
}

void startSelfTest()
{
    allOutputsOff();
    selfTestRunning = true;
    selfTestStep = 1;
    selfTestStepStartedAt = millis();
    applyQ1Pwm(80);
    Serial.println(F("{\"ack\":\"TEST\",\"step\":\"q1-low\"}"));
    printTelemetry();
}

void updateSelfTest()
{
    if (!selfTestRunning)
    {
        return;
    }

    const unsigned long now = millis();
    if (now - selfTestStepStartedAt < SELF_TEST_STEP_MS)
    {
        return;
    }

    selfTestStepStartedAt = now;

    switch (selfTestStep)
    {
    case 1:
        applyQ1Pwm(180);
        Serial.println(F("{\"ack\":\"TEST\",\"step\":\"q1-high\"}"));
        selfTestStep = 2;
        break;
    case 2:
        applyQ1Pwm(0);
        applyQ2Pwm(80);
        Serial.println(F("{\"ack\":\"TEST\",\"step\":\"q2-low\"}"));
        selfTestStep = 3;
        break;
    case 3:
        applyQ2Pwm(150);
        Serial.println(F("{\"ack\":\"TEST\",\"step\":\"q2-mid\"}"));
        selfTestStep = 4;
        break;
    default:
        allOutputsOff();
        Serial.println(F("{\"ack\":\"TEST\",\"step\":\"done\"}"));
        break;
    }

    printTelemetry();
}

void handleCommand(const String &command)
{
    if (command == F("ON"))
    {
        stopSelfTest();
        applyQ1Pwm(255);
        Serial.println(F("{\"ack\":\"ON\"}"));
        printTelemetry();
        return;
    }

    if (command == F("OFF"))
    {
        stopSelfTest();
        applyQ1Pwm(0);
        Serial.println(F("{\"ack\":\"OFF\"}"));
        printTelemetry();
        return;
    }

    if (command == F("MOTOR ON"))
    {
        stopSelfTest();
        applyQ2Pwm(180);
        Serial.println(F("{\"ack\":\"MOTOR ON\",\"q2_pwm\":180}"));
        printTelemetry();
        return;
    }

    if (command == F("MOTOR OFF"))
    {
        stopSelfTest();
        applyQ2Pwm(0);
        Serial.println(F("{\"ack\":\"MOTOR OFF\"}"));
        printTelemetry();
        return;
    }

    if (command == F("BOTH ON"))
    {
        stopSelfTest();
        applyQ1Pwm(255);
        applyQ2Pwm(180);
        Serial.println(F("{\"ack\":\"BOTH ON\",\"q1_pwm\":255,\"q2_pwm\":180}"));
        printTelemetry();
        return;
    }

    if (command == F("BOTH OFF"))
    {
        allOutputsOff();
        Serial.println(F("{\"ack\":\"BOTH OFF\"}"));
        printTelemetry();
        return;
    }

    if (command == F("ALL OFF"))
    {
        allOutputsOff();
        Serial.println(F("{\"ack\":\"ALL OFF\"}"));
        printTelemetry();
        return;
    }

    if (command == F("TEST"))
    {
        startSelfTest();
        return;
    }

    if (command.startsWith(F("PWM ")))
    {
        stopSelfTest();
        const int value = command.substring(4).toInt();
        applyQ1Pwm(constrain(value, 0, 255));
        Serial.print(F("{\"ack\":\"PWM\",\"q1_pwm\":"));
        Serial.print(q1Pwm);
        Serial.println(F("}"));
        printTelemetry();
        return;
    }

    if (command.startsWith(F("MOTOR PWM ")))
    {
        stopSelfTest();
        const int value = command.substring(10).toInt();
        applyQ2Pwm(constrain(value, 0, 255));
        Serial.print(F("{\"ack\":\"MOTOR PWM\",\"q2_pwm\":"));
        Serial.print(q2Pwm);
        Serial.println(F("}"));
        printTelemetry();
        return;
    }

    if (command == F("READ"))
    {
        printTelemetry();
        return;
    }

    Serial.print(F("{\"error\":\"unknown command\",\"cmd\":\""));
    Serial.print(command);
    Serial.println(F("\"}"));
}

void readSerialCommands()
{
    while (Serial.available() > 0)
    {
        const char incoming = static_cast<char>(Serial.read());

        if (incoming == '\n' || incoming == '\r')
        {
            commandBuffer.trim();
            if (commandBuffer.length() > 0)
            {
                handleCommand(commandBuffer);
                commandBuffer = "";
            }
            continue;
        }

        if (commandBuffer.length() < 64)
        {
            commandBuffer += incoming;
        }
    }
}

void setup()
{
    Serial.begin(115200);
    Serial.println(F("{\"status\":\"booting\",\"note\":\"serial is alive before i2c\"}"));

    pinMode(LED_Q1_PIN, OUTPUT);
    pinMode(MOTOR_Q2_PIN, OUTPUT);
    pinMode(STATUS_LED_PIN, OUTPUT);

    allOutputsOff();

    Wire.begin();
    Wire.setWireTimeout(3000, true);
    Wire.setClock(100000L);
    configureIna226();

    Serial.println(F("{\"status\":\"uno circuit tester ready\",\"pins\":{\"q1\":9,\"q2\":3,\"sda\":\"A4\",\"scl\":\"A5\"}}"));
}

void loop()
{
    readSerialCommands();
    updateSelfTest();

    const unsigned long now = millis();
    if (now - lastTelemetryAt >= TELEMETRY_INTERVAL_MS)
    {
        lastTelemetryAt = now;
        printTelemetry();
    }
}
