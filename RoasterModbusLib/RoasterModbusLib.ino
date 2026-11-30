/*
 * ============================================================================
 *  RoasterModbusLib  --  Escravo Modbus RTU p/ torrador + Artisan
 *                        usando a biblioteca ModbusRTUSlave (CMB27) 3.x
 * ============================================================================
 *
 *  Mesmo mapa de registradores, sensores e atuadores do RoasterModbus.ino;
 *  so a camada Modbus foi trocada pela biblioteca (versao A/B para teste).
 *  Funcoes: 0x01 0x02 0x03 0x04 0x05 0x06 0x0F 0x10.
 *
 *  Serial = USB (mesma UART). Sem Serial.print de debug: a serial e do Modbus.
 * ============================================================================
 */

#include <Wire.h>
#include <Adafruit_MLX90614.h>
#include "HX711.h"
#include <ModbusRTUSlave.h>

// ---------------------------------------------------------------------------
//  Parametros Modbus (precisam bater com o Artisan)
// ---------------------------------------------------------------------------
const uint8_t  SLAVE_ID = 1;
const uint32_t BAUD     = 9600;   // 8N1. Casar com o Artisan.


// ---------------------------------------------------------------------------
//  Pinos
// ---------------------------------------------------------------------------
const int HX711_DT  = 8;
const int HX711_SCK = 9;
const int PIN_AIRFLOW    = A0;
const int PIN_LIMIT_LOAD = A1;   // porta de carga fechada? (HIGH=fechada)
const int PIN_LIMIT_DROP = A2;   // porta de descarga fechada?
const int PIN_HEAT     = 3;      // PWM fonte de calor
const int PIN_EXHAUST  = 5;      // PWM exaustor
const int PIN_DRUM     = 6;      // PWM motor tambor
const int PIN_AGITATOR = 10;     // PWM agitador/vento resfriamento
const int PIN_COOLING_FAN = 7;   // rele
const int PIN_LOAD_CHUTE  = 4;   // rele porta carga
const int PIN_DROP_DOOR   = 12;  // rele porta descarga
const int PIN_DRUM_ENABLE = 11;  // habilita driver tambor
const int PIN_HEAT_ENABLE = 13;  // rele mestre aquecimento

const int DRUM_RPM_MIN = 0;
const int DRUM_RPM_MAX = 60;

float calibration_factor = 199.0f;  // calibracao: ver README

// ---------------------------------------------------------------------------
//  Mapa de registradores (ver docs/REGISTER_MAP.md)
// ---------------------------------------------------------------------------
enum {  // INPUT REGISTERS (0x04) -- sensores
  IR_BT = 0, IR_ET, IR_INLET, IR_EXHAUST, IR_AMBIENT,
  IR_COLOR_R, IR_COLOR_G, IR_COLOR_B,
  IR_HEAT_ACT, IR_FAN_ACT, IR_COOLING_FAN,
  IR_DRUM_RPM, IR_AIRFLOW, IR_DOOR_LOAD, IR_DOOR_DROP, IR_WEIGHT,
  NUM_INPUT_REGS
};
enum {  // HOLDING REGISTERS (0x03/0x06/0x10) -- setpoints
  HR_DRUM_TARGET = 0, HR_POWER_TARGET, HR_TEMP_TARGET,
  HR_FAN_TARGET, HR_COOLING_TARGET,
  NUM_HOLDING_REGS
};
enum {  // COILS (0x01/0x05/0x0F) -- on/off
  CO_LOAD_CHUTE = 0, CO_DROP_DOOR, CO_COOLING_FAN,
  CO_AGITATOR, CO_DRUM_ENABLE, CO_HEAT_ENABLE,
  NUM_COILS
};

uint16_t inputRegisters[NUM_INPUT_REGS];
uint16_t holdingRegisters[NUM_HOLDING_REGS];
bool     coils[NUM_COILS];

Adafruit_MLX90614 mlx = Adafruit_MLX90614();
HX711 scale;
ModbusRTUSlave modbus(Serial);

// ===========================================================================
//  SENSORES  (troque os TODO pelo hardware real)
// ===========================================================================
float readBeanTemp()    { float t = mlx.readObjectTempC();  return isnan(t) ? 0.0f : t; }
float readAmbientTemp() { float t = mlx.readAmbientTempC(); return isnan(t) ? 0.0f : t; }
float readEnvTemp()     { return 0.0f; }   // TODO termopar
float readInletTemp()   { return 0.0f; }   // TODO
float readExhaustTemp() { return 0.0f; }   // TODO
void  readBeanColor(uint16_t &r, uint16_t &g, uint16_t &b) { r = 0; g = 0; b = 0; } // TODO TCS34725
float readAirflow()     { return analogRead(PIN_AIRFLOW) * (10.0f / 1023.0f); }     // TODO calibrar
int   readDrumRPM()     { return holdingRegisters[HR_DRUM_TARGET]; } // TODO tacometro
bool  readDoorLoadClosed() { return digitalRead(PIN_LIMIT_LOAD) == HIGH; }
bool  readDoorDropClosed() { return digitalRead(PIN_LIMIT_DROP) == HIGH; }

int readWeightGrams() {
  if (!scale.is_ready()) return inputRegisters[IR_WEIGHT];   // mantem ultimo
  float g = scale.get_units(1) / calibration_factor;
  return (g < 0) ? 0 : (int)g;
}

void updateSensors() {
  inputRegisters[IR_BT]      = (int16_t)(readBeanTemp()    * 10.0f);
  inputRegisters[IR_ET]      = (int16_t)(readEnvTemp()     * 10.0f);
  inputRegisters[IR_INLET]   = (int16_t)(readInletTemp()   * 10.0f);
  inputRegisters[IR_EXHAUST] = (int16_t)(readExhaustTemp() * 10.0f);
  inputRegisters[IR_AMBIENT] = (int16_t)(readAmbientTemp() * 10.0f);
  uint16_t r, g, b; readBeanColor(r, g, b);
  inputRegisters[IR_COLOR_R] = r;
  inputRegisters[IR_COLOR_G] = g;
  inputRegisters[IR_COLOR_B] = b;
  inputRegisters[IR_HEAT_ACT]    = holdingRegisters[HR_POWER_TARGET];
  inputRegisters[IR_FAN_ACT]     = holdingRegisters[HR_FAN_TARGET];
  inputRegisters[IR_COOLING_FAN] = coils[CO_COOLING_FAN] ? 1 : 0;
  inputRegisters[IR_DRUM_RPM]    = readDrumRPM();
  inputRegisters[IR_AIRFLOW]     = (uint16_t)(readAirflow() * 10.0f);
  inputRegisters[IR_DOOR_LOAD]   = readDoorLoadClosed() ? 1 : 0;
  inputRegisters[IR_DOOR_DROP]   = readDoorDropClosed() ? 1 : 0;
  inputRegisters[IR_WEIGHT]      = (uint16_t)readWeightGrams();
}

// ===========================================================================
//  ATUADORES
// ===========================================================================
uint8_t percentToPWM(uint16_t pct) {
  if (pct > 100) pct = 100;
  return (uint8_t)((pct * 255UL) / 100UL);
}

void applyActuators() {
  analogWrite(PIN_HEAT,     coils[CO_HEAT_ENABLE] ? percentToPWM(holdingRegisters[HR_POWER_TARGET]) : 0);
  analogWrite(PIN_EXHAUST,  percentToPWM(holdingRegisters[HR_FAN_TARGET]));
  analogWrite(PIN_AGITATOR, coils[CO_AGITATOR] ? percentToPWM(holdingRegisters[HR_COOLING_TARGET]) : 0);
  uint16_t rpm = holdingRegisters[HR_DRUM_TARGET];
  if (rpm > DRUM_RPM_MAX) rpm = DRUM_RPM_MAX;
  analogWrite(PIN_DRUM, coils[CO_DRUM_ENABLE] ? (uint8_t)map(rpm, DRUM_RPM_MIN, DRUM_RPM_MAX, 0, 255) : 0);
  digitalWrite(PIN_HEAT_ENABLE, coils[CO_HEAT_ENABLE] ? HIGH : LOW);
  digitalWrite(PIN_DRUM_ENABLE, coils[CO_DRUM_ENABLE] ? HIGH : LOW);
  digitalWrite(PIN_COOLING_FAN, coils[CO_COOLING_FAN] ? HIGH : LOW);
  digitalWrite(PIN_LOAD_CHUTE,  coils[CO_LOAD_CHUTE]  ? HIGH : LOW);
  digitalWrite(PIN_DROP_DOOR,   coils[CO_DROP_DOOR]   ? HIGH : LOW);
}

// ===========================================================================
//  SETUP / LOOP
// ===========================================================================
unsigned long lastSensorMs = 0;

void setup() {
  pinMode(PIN_HEAT, OUTPUT);       pinMode(PIN_EXHAUST, OUTPUT);
  pinMode(PIN_DRUM, OUTPUT);       pinMode(PIN_AGITATOR, OUTPUT);
  pinMode(PIN_COOLING_FAN, OUTPUT);pinMode(PIN_LOAD_CHUTE, OUTPUT);
  pinMode(PIN_DROP_DOOR, OUTPUT);  pinMode(PIN_DRUM_ENABLE, OUTPUT);
  pinMode(PIN_HEAT_ENABLE, OUTPUT);
  pinMode(PIN_LIMIT_LOAD, INPUT_PULLUP);
  pinMode(PIN_LIMIT_DROP, INPUT_PULLUP);
  applyActuators();               // estado seguro (tudo desligado)

  Wire.begin();
  mlx.begin();
  scale.begin(HX711_DT, HX711_SCK);
  scale.set_scale();
  if (scale.wait_ready_timeout(500)) scale.tare();  // nao trava se HX711 ausente

  modbus.configureCoils(coils, NUM_COILS);
  modbus.configureHoldingRegisters(holdingRegisters, NUM_HOLDING_REGS);
  modbus.configureInputRegisters(inputRegisters, NUM_INPUT_REGS);
  Serial.begin(BAUD);             // UART = Modbus
  modbus.begin(SLAVE_ID, BAUD, SERIAL_8N1);
}

void loop() {
  modbus.poll();

  applyActuators();

  if (millis() - lastSensorMs >= 250) {
    lastSensorMs = millis();
    updateSensors();
  }
}
