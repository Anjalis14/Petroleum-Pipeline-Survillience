#define BLYNK_TEMPLATE_ID "TMPL3R-w16UnD"
#define BLYNK_TEMPLATE_NAME "Petrol Pipeline Leakage Detection"
#define BLYNK_AUTH_TOKEN "cxKNmfiYGNiyRfOgkTOpZ-HJrqYT5IUh"

#include <WiFi.h>
#include <WiFiClientSecure.h>
#include <BlynkSimpleEsp32.h>
#include <Wire.h>
#include <OneWire.h>
#include <DallasTemperature.h>
#include <Adafruit_BMP280.h>
#include <HTTPClient.h>

/************* WIFI *************/
char ssid[] = "Realme";
char pass[] = "987654321";

/************* GOOGLE SHEET URL *************/
String sheetURL = "https://script.google.com/macros/s/AKfycbz0y7WY3VbCjseWVwIvtj5_ZzHhOS3vYbFs7e4jLd90Ly7C9LOH2kAGfqWrgQjaz_c/exec";

/************* FLOW SENSORS *************/
#define FLOW_SENSOR_1 34
#define FLOW_SENSOR_2 35

volatile int pulseCount1 = 0;
volatile int pulseCount2 = 0;

float flowSamples1[5] = {0};
float flowSamples2[5] = {0};

int sampleIndex = 0;
bool bufferFilled = false;

/************* TIMER *************/
unsigned long previousMillis = 0;
const unsigned long interval = 5000;

/************* THRESHOLDS *************/
const float SENSOR1_MIN_THRESHOLD = 1650.0;
const float NO_LEAK_THRESHOLD = 50.0;
const float NORMAL_THRESHOLD = 170.0;
const float MINOR_THRESHOLD = 320.0;

/************* FILTER *************/
const int MIN_PULSE_THRESHOLD = 3;
const float MIN_FLOW_THRESHOLD = 200;

/************* DS18B20 *************/
#define ONE_WIRE_BUS 4
OneWire oneWire(ONE_WIRE_BUS);
DallasTemperature ds18b20(&oneWire);

/************* BMP280 *************/
Adafruit_BMP280 bmp;

/************* MQ SENSORS *************/
#define MQ2_PIN 32
#define MQ3_PIN 33
#define MQ_THRESHOLD 3200

/************* INTERRUPTS *************/
void IRAM_ATTR pulseCounter1() { pulseCount1++; }
void IRAM_ATTR pulseCounter2() { pulseCount2++; }

/************* URL ENCODE *************/
String encodeURL(String txt) {
  txt.replace("%", "%25");
  txt.replace(" ", "%20");
  txt.replace("&", "%26");
  txt.replace("/", "%2F");
  txt.replace(":", "%3A");
  txt.replace("+", "%2B");
  txt.replace(",", "%2C");
  txt.replace("#", "%23");
  txt.replace("?", "%3F");
  txt.replace("=", "%3D");
  return txt;
}

/************* GOOGLE SHEET *************/
void sendToGoogleSheet(float f1, float f2, float leakP, float t1, float t2,
                       float press, int gas1, int gas2,
                       const char* status, const char* fire, const char* location) {

  if (WiFi.status() != WL_CONNECTED) {
    Serial.println("WiFi Disconnected");
    return;
  }

  WiFiClientSecure client;
  client.setInsecure();

  HTTPClient http;
  char url[950];

  String sStatus   = encodeURL(String(status));
  String sFire     = encodeURL(String(fire));
  String sLocation = encodeURL(String(location));

  snprintf(url, sizeof(url),
    "%s?flow1=%.2f&flow2=%.2f&leak=%.2f&temp1=%.2f&temp2=%.2f&pressure=%.2f&mq2=%d&mq3=%d&status=%s&fire=%s&location=%s",
    sheetURL.c_str(),
    f1, f2, leakP, t1, t2, press,
    gas1, gas2,
    sStatus.c_str(),
    sFire.c_str(),
    sLocation.c_str()
  );

  Serial.println("Sending to Google Sheet...");
  Serial.println(url);

  http.setFollowRedirects(HTTPC_FORCE_FOLLOW_REDIRECTS);
  http.setTimeout(15000);

  if (http.begin(client, url)) {

    int httpCode = http.GET();

    Serial.print("Google Sheet Response: ");
    Serial.println(httpCode);

    if (httpCode > 0) {
      String payload = http.getString();
      Serial.println(payload);
    } else {
      Serial.print("Error: ");
      Serial.println(http.errorToString(httpCode));
    }

    http.end();

  } else {
    Serial.println("http.begin() failed");
  }
}

void setup() {
  Serial.begin(115200);

  Blynk.begin(BLYNK_AUTH_TOKEN, ssid, pass);

  pinMode(FLOW_SENSOR_1, INPUT);
  pinMode(FLOW_SENSOR_2, INPUT);
  pinMode(MQ2_PIN, INPUT);
  pinMode(MQ3_PIN, INPUT);

  attachInterrupt(digitalPinToInterrupt(FLOW_SENSOR_1), pulseCounter1, RISING);
  attachInterrupt(digitalPinToInterrupt(FLOW_SENSOR_2), pulseCounter2, RISING);

  ds18b20.begin();
  Wire.begin(21, 22);

  if (!bmp.begin(0x76)) {
    Serial.println("BMP280 not detected");
    while (1);
  }

  Serial.println("System Started");
}

void loop() {

  Blynk.run();

  if (millis() - previousMillis >= interval) {
    previousMillis = millis();

    /************* FLOW READ *************/
    detachInterrupt(FLOW_SENSOR_1);
    detachInterrupt(FLOW_SENSOR_2);

    int count1 = pulseCount1;
    int count2 = pulseCount2;

    pulseCount1 = 0;
    pulseCount2 = 0;

    attachInterrupt(digitalPinToInterrupt(FLOW_SENSOR_1), pulseCounter1, RISING);
    attachInterrupt(digitalPinToInterrupt(FLOW_SENSOR_2), pulseCounter2, RISING);

    if (count1 < MIN_PULSE_THRESHOLD) count1 = 0;
    if (count2 < MIN_PULSE_THRESHOLD) count2 = 0;

    float flowRate1 = count1 / 7.5;
    float flowRate2 = count2 / 7.5;

    float flowML1 = flowRate1 * 1000.0;
    float flowML2 = flowRate2 * 1000.0;

    if (flowML1 < MIN_FLOW_THRESHOLD) flowML1 = 0;
    if (flowML2 < MIN_FLOW_THRESHOLD) flowML2 = 0;

    /************* MOVING AVERAGE *************/
    flowSamples1[sampleIndex] = flowML1;
    flowSamples2[sampleIndex] = flowML2;

    sampleIndex++;
    if (sampleIndex >= 5) {
      sampleIndex = 0;
      bufferFilled = true;
    }

    float avgFlow1 = flowML1;
    float avgFlow2 = flowML2;

    if (bufferFilled) {
      float sum1 = 0, sum2 = 0;

      for (int i = 0; i < 5; i++) {
        sum1 += flowSamples1[i];
        sum2 += flowSamples2[i];
      }

      avgFlow1 = sum1 / 5.0;
      avgFlow2 = sum2 / 5.0;
    }

    if (avgFlow2 > avgFlow1) avgFlow2 = avgFlow1;

    float diff = avgFlow1 - avgFlow2;
    float leakagePercent = (avgFlow1 > 0) ? (diff / avgFlow1) * 100.0 : 0;

    /************* LEAK STATUS *************/
    const char* leakStatus = "NO LEAK";

    if (diff <= NO_LEAK_THRESHOLD) leakStatus = "NO LEAK";
    else if (diff <= NORMAL_THRESHOLD) leakStatus = "NORMAL";
    else if (diff <= MINOR_THRESHOLD) leakStatus = "MINOR LEAK";
    else leakStatus = "MAJOR LEAK";

    /************* LEAK LOCATION *************/
    const char* leakLocation = "NONE";

    if (avgFlow1 < SENSOR1_MIN_THRESHOLD)
      leakLocation = "BEFORE SENSOR 1";
    else if (diff > NO_LEAK_THRESHOLD)
      leakLocation = "BETWEEN S1 & S2";

    /************* OTHER SENSORS *************/
    int mq2 = analogRead(MQ2_PIN);
    int mq3 = analogRead(MQ3_PIN);

    ds18b20.requestTemperatures();
    float insideTemp = ds18b20.getTempCByIndex(0);

    float outerTemp = bmp.readTemperature();
    float pressure = bmp.readPressure() / 100.0;

    bool fireDetected = (mq2 > MQ_THRESHOLD || mq3 > MQ_THRESHOLD);
    const char* fireStatus = fireDetected ? "DETECTED" : "SAFE";

    /************* SERIAL *************/
    Serial.println("\n===== DATA =====");
    Serial.print("Flow1: "); Serial.println(avgFlow1);
    Serial.print("Flow2: "); Serial.println(avgFlow2);
    Serial.print("Leak %: "); Serial.println(leakagePercent);
    Serial.print("Leak Status: "); Serial.println(leakStatus);
    Serial.print("Leak Location: "); Serial.println(leakLocation);
    Serial.print("Inside Temp: "); Serial.println(insideTemp);
    Serial.print("Outer Temp: "); Serial.println(outerTemp);
    Serial.print("Pressure: "); Serial.println(pressure);
    Serial.print("MQ2: "); Serial.println(mq2);
    Serial.print("MQ3: "); Serial.println(mq3);

    /************* BLYNK SEND *************/
    Blynk.virtualWrite(V0, avgFlow1);
    Blynk.virtualWrite(V1, avgFlow2);
    Blynk.virtualWrite(V2, leakagePercent);
    Blynk.virtualWrite(V3, insideTemp);
    Blynk.virtualWrite(V4, outerTemp);
    Blynk.virtualWrite(V5, pressure);
    Blynk.virtualWrite(V6, mq2);
    Blynk.virtualWrite(V7, mq3);
    Blynk.virtualWrite(V8, leakStatus);
    Blynk.virtualWrite(V9, fireDetected ? "⚠️ GAS / FIRE DETECTED" : "SAFE");
    Blynk.virtualWrite(V10, leakLocation);

    /************* GOOGLE SHEET SEND *************/
    sendToGoogleSheet(
      avgFlow1,
      avgFlow2,
      leakagePercent,
      insideTemp,
      outerTemp,
      pressure,
      mq2,
      mq3,
      leakStatus,
      fireStatus,
      leakLocation
    );

    /************* LOW MEMORY SAFETY *************/
    if (ESP.getFreeHeap() < 10000) {
      Serial.println("Low memory restarting...");
      ESP.restart();
    }
  }
}