
#include <WiFi.h>
#include <HTTPClient.h>
#include <PubSubClient.h>
#include <OneWire.h>
#include <DallasTemperature.h>

// ================ WIFI ================
const char* ssid = "Cornvios";
const char* password = "123456789";

const char* server = "http://10.183.74.122:5000";

// ================ MQTT ================
const char* mqtt_server = "10.183.74.122";
const int mqtt_port = 1883;
const char* mqtt_topic = "boat/sensor";

WiFiClient espClient;
PubSubClient mqtt(espClient);

unsigned long lastMqttAttempt = 0;
const unsigned long MQTT_RECONNECT_INTERVAL = 2000;

// ================ SENSOR ================
#define DS18B20_PIN 4
#define TURBIDITY_PIN 5

OneWire oneWire(DS18B20_PIN);
DallasTemperature sensors(&oneWire);

// ================ L298N ================
#define ENA 6
#define IN1 7
#define IN2 15
#define IN3 16
#define IN4 17
#define ENB 18

// ================ TIMER ================
unsigned long lastControlTime = 0;
unsigned long lastSensorTime = 0;

const unsigned long CONTROL_INTERVAL = 200;
const unsigned long SENSOR_INTERVAL = 1000;
const unsigned long FAILSAFE_TIME = 3000;

String currentCommand = "stop";
int currentSpeed = 0;

// ================ MOTOR ================
void stopMotor() {
  analogWrite(ENA, 0);
  analogWrite(ENB, 0);

  digitalWrite(IN1, LOW);
  digitalWrite(IN2, LOW);
  digitalWrite(IN3, LOW);
  digitalWrite(IN4, LOW);

  currentCommand = "stop";
  currentSpeed = 0;
}

void setMotor(String command, int speedValue) {
  speedValue = constrain(speedValue, 0, 255);

  if (command == "forward") {
    digitalWrite(IN1, HIGH);
    digitalWrite(IN2, LOW);
    digitalWrite(IN3, HIGH);
    digitalWrite(IN4, LOW);
  }
  else if (command == "backward") {
    digitalWrite(IN1, LOW);
    digitalWrite(IN2, HIGH);
    digitalWrite(IN3, LOW);
    digitalWrite(IN4, HIGH);
  }
  else if (command == "left") {
    digitalWrite(IN1, LOW);
    digitalWrite(IN2, HIGH);
    digitalWrite(IN3, HIGH);
    digitalWrite(IN4, LOW);
  }
  else if (command == "right") {
    digitalWrite(IN1, HIGH);
    digitalWrite(IN2, LOW);
    digitalWrite(IN3, LOW);
    digitalWrite(IN4, HIGH);
  }
  else {
    stopMotor();
    return;
  }

  analogWrite(ENA, speedValue);
  analogWrite(ENB, speedValue);

  currentCommand = command;
  currentSpeed = speedValue;
}

// ================ WIFI ================
void connectWiFi() {
  WiFi.mode(WIFI_STA);
  WiFi.begin(ssid, password);

  Serial.print("Menghubungkan WiFi");

  while (WiFi.status() != WL_CONNECTED) {
    Serial.print(".");
    delay(500);
  }

  Serial.println();
  Serial.println("WiFi terhubung!");
  Serial.print("IP ESP32: ");
  Serial.println(WiFi.localIP());
}

// ================ MQTT ================
void connectMQTT() {
  if (WiFi.status() != WL_CONNECTED) return;
  if (mqtt.connected()) return;

  unsigned long now = millis();

  if (now - lastMqttAttempt < MQTT_RECONNECT_INTERVAL) {
    return;
  }

  lastMqttAttempt = now;

  Serial.print("Menghubungkan ke MQTT Broker...");

  String clientId = "ESP32Boat-";
  clientId += String((uint32_t)ESP.getEfuseMac(), HEX);

  if (mqtt.connect(clientId.c_str())) {
    Serial.println(" BERHASIL!");
    Serial.print("Topik MQTT: ");
    Serial.println(mqtt_topic);
  }
  else {
    Serial.print(" GAGAL. Status: ");
    Serial.println(mqtt.state());
  }
}

// ================ AMBIL KONTROL HTTP ================
void getControl() {
  if (WiFi.status() != WL_CONNECTED) {
    stopMotor();
    return;
  }

  HTTPClient http;
  String url = String(server) + "/api/control";

  http.begin(url);
  http.setTimeout(500);

  int response = http.GET();

  if (response == 200) {
    String payload = http.getString();

    String command = "stop";
    int speedValue = 0;

    int commandPos = payload.indexOf("\"command\"");
    if (commandPos >= 0) {
      int colon = payload.indexOf(':', commandPos);
      int firstQuote = payload.indexOf('"', colon);
      int secondQuote = payload.indexOf('"', firstQuote + 1);

      if (firstQuote >= 0 && secondQuote > firstQuote) {
        command = payload.substring(firstQuote + 1, secondQuote);
      }
    }

    int speedPos = payload.indexOf("\"speed\"");
    if (speedPos >= 0) {
      int colon = payload.indexOf(':', speedPos);
      if (colon >= 0) {
        speedValue = payload.substring(colon + 1).toInt();
      }
    }

    setMotor(command, speedValue);
    lastControlTime = millis();

    Serial.print("Perintah diterima: ");
    Serial.print(command);
    Serial.print(" | Kecepatan: ");
    Serial.println(speedValue);
  }
  else {
    Serial.printf("Gagal mengambil kontrol. HTTP: %d\n", response);
  }

  http.end();
}

// ================ KIRIM SENSOR MQTT ================
void sendSensor() {
  if (WiFi.status() != WL_CONNECTED) return;

  if (!mqtt.connected()) {
    Serial.println("MQTT belum terhubung. Data tidak dikirim.");
    return;
  }

  sensors.requestTemperatures();
  float temperature = sensors.getTempCByIndex(0);

  int adc = analogRead(TURBIDITY_PIN);

  float adcVoltage =
    analogReadMilliVolts(TURBIDITY_PIN) / 1000.0;

  float sensorVoltage = adcVoltage * 3.2;

  String json = "{";
  json += "\"temperature\":" + String(temperature, 2) + ",";
  json += "\"turbidity_adc\":" + String(adc) + ",";
  json += "\"turbidity_voltage\":" + String(sensorVoltage, 3);
  json += "}";

  bool published = mqtt.publish(mqtt_topic, json.c_str());

  Serial.print("Data sensor: ");
  Serial.println(json);

  if (published) {
    Serial.println("MQTT: Data berhasil dikirim");
  }
  else {
    Serial.println("MQTT: Gagal mengirim data");
  }
}

// ================ SETUP ================
void setup() {
  Serial.begin(115200);

  pinMode(ENA, OUTPUT);
  pinMode(ENB, OUTPUT);
  pinMode(IN1, OUTPUT);
  pinMode(IN2, OUTPUT);
  pinMode(IN3, OUTPUT);
  pinMode(IN4, OUTPUT);

  analogReadResolution(12);
  analogSetPinAttenuation(TURBIDITY_PIN, ADC_11db);

  stopMotor();

  sensors.begin();

  connectWiFi();

  mqtt.setServer(mqtt_server, mqtt_port);
  mqtt.setBufferSize(256);

  lastControlTime = millis();

  Serial.println("IoT Boat Monitor siap.");
}

// ================ LOOP ================
void loop() {
  unsigned long now = millis();

  if (WiFi.status() != WL_CONNECTED) {
    stopMotor();
  }

  // Koneksi MQTT
  connectMQTT();

  if (mqtt.connected()) {
    mqtt.loop();
  }

  // Pengaman motor
  if (now - lastControlTime > FAILSAFE_TIME) {
    stopMotor();
  }

  // Kontrol motor tetap menggunakan HTTP
  if (now - lastControlTime >= CONTROL_INTERVAL) {
    getControl();
  }

  // Kirim sensor melalui MQTT setiap 1 detik
  if (now - lastSensorTime >= SENSOR_INTERVAL) {
    lastSensorTime = now;
    sendSensor();
  }

  delay(5);
}
