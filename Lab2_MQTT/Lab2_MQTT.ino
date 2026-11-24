#include <DHT11.h>
#include <WiFi.h> //Bibli pour donner a esp32 la connexion Wifi et le transport TCP utilisé entre publisher  et broker
#include <PubSubClient.h> // Bibli pour MQQT protocol, crée le client MQTT au dessus de la connexion TCP

const char *wifiSsid = "iPhone"; // Propre à chacun
const char *wifiPassword = "zakaria 123"; // Propre à chacun
//réseau Wi-Fi et mdp auquel ESP32 doit se connecter
const char *brokerIp = "10.66.124.150";  // Voir l'IP local du wifi dans les réglages Propre à chacun


DHT11 dht11(26); //Pin GPIO des données du DHT11

WiFiClient wifiClient; // Client TCP créé pour transporter données entre ESP et Mosquitto
PubSubClient mqtt(wifiClient); // Client MQTT créé et donne wifiClient comme transport --> On va manipuler cet objet mqtt tout le long de ce code. Il est associé à l'esp32 A/B

unsigned long lastMqttAttempt = 0; // temps de la dernière tentative de connexion MQTT
unsigned long lastReading = 0; //temps de la dernière tentative de lecture DHT11
// Mémorisent les instants distincts. 


//On met les topics dans des strings qu'on pointe
const char* MQTT_CLIENT_ID = "esp32-a";
const char* TEMP_TOPIC = "esp32/esp32-a/temperature";
const char* HUM_TOPIC = "esp32/esp32-a/humidity";


///Ajout supplémentaire 
//L'ajout est le suivant : Quand on appuye sur le bouton de A, la led de B s'allume, et vis versa
//On fait ça en créant deux topics : esp32/esp32-a/led, pour contrôler la led de A apd B, et vis versa

// Paramètres pour chacun des esp32 : 
//  esp32-a: "esp32-a", "esp32/esp32-a/led"
// esp32-b: "esp32-b", "esp32/esp32-b/led"
const char* LED_TOPIC = "esp32/esp32-a/led";                 // Topic auquel A s'abonne
const char* BUTTON_TARGET_TOPIC = "esp32/esp32-b/led";       // Le bouton de A commande B


const int buttonPin = 27;
const int ledPin=33;

int lastRawButtonState = LOW;
int stableButtonState = LOW;
unsigned long lastDebounceTime = 0;
const unsigned long debounceDelay = 20;

void callback(char* topic, byte* payload, unsigned int length) {
  if (length == 0) return;

  if (strcmp(topic, LED_TOPIC) == 0) {
    digitalWrite(ledPin, payload[0] == '1' ? HIGH : LOW);
  }
}



//Code initial pour setup le tout. On met les esp32 en mode wifi, on lance la connexion.
void setup() {
  Serial.begin(9600);

  pinMode(ledPin, OUTPUT);
  pinMode(buttonPin, INPUT_PULLDOWN);

  WiFi.mode(WIFI_STA); // Place ESP32 en mode station pour rejoindre le réseau WiFi
  WiFi.setAutoReconnect(true); // Reconnexion automatique si bug wifi
  WiFi.begin(wifiSsid, wifiPassword); // Lance la connexion

  mqtt.setServer(brokerIp, 1883); //enregistrement adresse et port broker dans le client MQTT
  mqtt.setCallback(callback); //La fonction setCallback continent callback, qui est une fonction qui dit quoi faire quand on reçoit un message
  Serial.println("Connexion au Wi-Fi...");
}

void loop() {
  // Tant que le Wi-Fi n'est pas connecté, on ne peut pas joindre Mosquitto.
  if (WiFi.status() != WL_CONNECTED) {
    return;  // Termine ce passage de loop(). On va donc boucler ici encore et encore jusqu'à ce qu'on soit connecté 
  }

  // Temps écoulé depuis le démarrage de l'ESP32, en millisecondes.
  const unsigned long now = millis();

  // Si le client MQTT n'est pas connecté au broker...
  if (!mqtt.connected()) {

    // ...attendre au moins 5 secondes entre deux tentatives.
    if (now - lastMqttAttempt >= 5000) {
      // Mémoriser l'heure de cette tentative pour espacer la suivante.
      lastMqttAttempt = now;

      // Demander au broker une connexion MQTT avec l'identifiant "esp32-a".
      if (mqtt.connect(MQTT_CLIENT_ID)) {
        Serial.println("Connecte au broker MQTT");
        mqtt.subscribe(LED_TOPIC); //On s'abonne aussi au topic LED pour controler les leds
      } else {
        // Si la connexion échoue, afficher le code d'état de PubSubClient.
        Serial.print("Echec MQTT, code ");
        Serial.println(mqtt.state());
      }
    }

    // Tant qu'on n'est pas connecté, ne pas continuer vers la lecture
    // du capteur et la publication des mesures.
    return;
  }

  // Quand MQTT est connecté, il faudra appeler mqtt.loop()
  // pour entretenir la connexion et traiter le trafic MQTT.


  // Entretient la communication MQTT.
  // Cette fonction traite le trafic MQTT et les paquets de maintien de connexion.
  //C'est nécessaire, sinon la connexion va se couper.
  mqtt.loop();


//Ici on écrit sur le topic la valeur de notre bouton
int rawButtonState = digitalRead(buttonPin);

if (rawButtonState != lastRawButtonState) {
  lastDebounceTime = millis();
  lastRawButtonState = rawButtonState;
}

if (millis() - lastDebounceTime > debounceDelay &&
    rawButtonState != stableButtonState) {
  stableButtonState = rawButtonState;

  const char* message = (stableButtonState == HIGH) ? "1" : "0";
  mqtt.publish(BUTTON_TARGET_TOPIC, message);
}

  // Vérifie si cinq secondes se sont écoulées depuis la dernière lecture.
  // Si moins de cinq secondes sont passées, on ne continue pas, on refait la boucle --> On s'assure donc d'avoir un délais d'au moins 5 secondes
  // mqtt.loop() aura quand même été exécuté juste avant.
  if (now - lastReading < 5000) {
    return;
  }

  // Mémorise l'heure de cette lecture.
  // Le prochain essai aura lieu environ cinq secondes plus tard.
  lastReading = now;

  // Crée deux variables pour recevoir les mesures du capteur.
  int temperature = 0;
  int humidity = 0;

  // Demande au DHT11 de mesurer température et humidité.
  // La fonction remplit les deux variables et renvoie un code de résultat.
  const int result = dht11.readTemperatureHumidity(temperature, humidity);

//  int DHT11::readTemperatureHumidity(int &temperature, int &humidity)
//{
//  byte data[5];
//  int error = readRawData(data);
//  if (error != 0)
// {
//    return error;
//  }
//  humidity = data[0];
//  temperature = data[2];
//  return 0; // Indicate success
//}

//--> C'est la déf officielle de la fonction readTemperatureHumidity. On voit que ça retourne 0 si il n'y a pas d'erreur, 
//D'où le fait qu'on vérifie result avant de continuer.


  if (result != 0) {
    // Affiche une explication de l'erreur dans le moniteur série.
    Serial.println(DHT11::getErrorString(result));

    // Ne publie pas de mesures si le capteur n'a pas répondu correctement.
    return;
  }

  // Affiche les valeurs lues dans le moniteur série.
  // %d est remplacé par un nombre entier, %% affiche le symbole %,
  // et \n termine la ligne
  Serial.printf("DHT11 : %d C, %d %%\n", temperature, humidity);

  // Convertit les nombres en texte, car le payload MQTT est envoyé comme texte.
  const String temperatureText(temperature); 
  const String humidityText(humidity);

  // Publie la température.
  // Le premier argument est le topic, le second est le contenu du message.
  // c_str() fournit le texte dans le format attendu par publish().
  const bool temperatureSent =
      mqtt.publish(TEMP_TOPIC, temperatureText.c_str());

  // Publie l'humidité sur un topic distinct.
  const bool humiditySent =
      mqtt.publish(HUM_TOPIC, humidityText.c_str());

  // Vérifie si au moins une des deux publications a échoué côté client.
  if (!temperatureSent || !humiditySent) {
    Serial.println("Echec de publication MQTT");
  }
}

