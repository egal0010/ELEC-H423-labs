#include <DHT11.h>
#include <WiFi.h> 
#include <PubSubClient.h> 

// Paramètres de connexion au réseau Wi-Fi et au broker MQTT
const char *wifiSsid = "PROPRE A CHACUN";
const char *wifiPassword = "PROPRE A CHACUN";
const char *brokerIp = "PROPRE A CHACUN";


DHT11 dht11(26); 

WiFiClient wifiClient; // Client TCP créé pour transporter les données entre ESP32 et Mosquitto
PubSubClient mqtt(wifiClient); // Client MQTT utilisant wifiClient comme couche de transport

unsigned long lastMqttAttempt = 0;
unsigned long lastReading = 0;

//---------------------------------------------------------------------------------
// Si on veut flasher ce code à l'esp32-b, il faut remplacer a par b et b par a /!\
//---------------------------------------------------------------------------------

// Identifiant du client MQTT et topics de publication des mesures
const char* MQTT_CLIENT_ID = "esp32-a";
const char* TEMP_TOPIC = "esp32/esp32-a/temperature";
const char* HUM_TOPIC = "esp32/esp32-a/humidity";


// Communication entre les deux ESP32 via MQTT :
// le bouton de A contrôle la LED de B, et vice versa.
const char* LED_TOPIC = "esp32/esp32-a/led";            // Topic auquel A s'abonne
const char* BUTTON_TARGET_TOPIC = "esp32/esp32-b/led";  // Le bouton de A commande B


const int buttonPin = 27;
const int ledPin=33;

// Paramètres de l'anti-rebond du bouton
int lastRawButtonState = LOW;
int stableButtonState = LOW;
unsigned long lastDebounceTime = 0;
const unsigned long debounceDelay = 20;


// Fonction se lançant lorsqu'on reçoit un nouveau message
void callback(char* topic, byte* payload, unsigned int length) {
  if (length == 0) return;

  if (strcmp(topic, LED_TOPIC) == 0) {
    digitalWrite(ledPin, payload[0] == '1' ? HIGH : LOW);
  }
}


void setup() {
  Serial.begin(9600);

  pinMode(ledPin, OUTPUT);
  pinMode(buttonPin, INPUT_PULLDOWN);

  WiFi.mode(WIFI_STA); // Place l'ESP32 en mode station
  WiFi.setAutoReconnect(true); // Reconnexion automatique en cas de perte du Wi-Fi
  WiFi.begin(wifiSsid, wifiPassword);

  mqtt.setServer(brokerIp, 1883);
  mqtt.setCallback(callback);
  Serial.println("Connexion au Wi-Fi...");
}


void loop() {
  // La connexion au broker nécessite une connexion Wi-Fi active
  if (WiFi.status() != WL_CONNECTED) {
    return;
  }

  const unsigned long now = millis();

  // Gestion de la connexion et de la reconnexion au broker MQTT
  if (!mqtt.connected()) {

    // Espacement des tentatives de connexion de cinq secondes
    if (now - lastMqttAttempt >= 5000) {
      lastMqttAttempt = now;

      if (mqtt.connect(MQTT_CLIENT_ID)) {
        Serial.println("Connecte au broker MQTT");
        mqtt.subscribe(LED_TOPIC); // Réabonnement après chaque connexion
      } else {
        Serial.print("Echec MQTT, code ");
        Serial.println(mqtt.state());
      }
    }

    return;
  }

  // Traitement du trafic MQTT et des paquets de maintien de connexion
  mqtt.loop();


  //---------------------------
  //Traitement du bouton
  //---------------------------

  // Détection des changements d'état du bouton 
  int rawButtonState = digitalRead(buttonPin);

  if (rawButtonState != lastRawButtonState) {
    lastDebounceTime = millis();
    lastRawButtonState = rawButtonState;
  }

  if (millis() - lastDebounceTime > debounceDelay &&
      rawButtonState != stableButtonState) {
    stableButtonState = rawButtonState;

    // Publication de l'état du bouton uniquement lors d'un changement stable (valeur précédente == valeur actuelle)
    const char* message = (stableButtonState == HIGH) ? "1" : "0";
    mqtt.publish(BUTTON_TARGET_TOPIC, message);
  }


  // Lecture et publication des mesures toutes les cinq secondes
  // sans bloquer le traitement du trafic MQTT entre deux acquisitions
  if (now - lastReading < 5000) {
    return;
  }

  lastReading = now;

  //---------------------------
  //Traitement du capteur DHT11
  //---------------------------

  int temperature = 0;
  int humidity = 0;

  const int result = dht11.readTemperatureHumidity(temperature, humidity);

  // Ne publie pas de mesures si la lecture du capteur a échoué
  if (result != 0) {
    Serial.println(DHT11::getErrorString(result));
    return;
  }

  Serial.printf("DHT11 : %d C, %d %%\n", temperature, humidity);

  const String temperatureText(temperature); 
  const String humidityText(humidity);

  //Publication Température + Humidité
  const bool temperatureSent =
      mqtt.publish(TEMP_TOPIC, temperatureText.c_str());

  const bool humiditySent =
      mqtt.publish(HUM_TOPIC, humidityText.c_str());

  if (!temperatureSent || !humiditySent) {
    Serial.println("Echec de publication MQTT");
  }
}