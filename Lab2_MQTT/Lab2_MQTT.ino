#include <DHT11.h>
#include <WiFi.h> //Bibli pour donner a esp32 la connexion Wifi et le transport TCP utilisé entre publisher  et broker
#include <PubSubClient.h> // Bibli pour MQQT protocol, crée le client MQTT au dessus de la connexion TCP

const char *wifiSsid = "WiFi-2.4-2F7D"; // Propre à chacun
const char *wifiPassword = "20AE42B852"; // Propre à chacun
//réseau Wi-Fi et mdp auquel ESP32 doit se connecter
const char *brokerIp = "192.168.1.31";  // Voir l'IP local du wifi dans les réglages Propre à chacun


DHT11 dht11(26); //Pin GPIO des données du DHT11
WiFiClient wifiClient; // Client TCP créé pour transporter données entre ESP et Mosquitto
PubSubClient mqtt(wifiClient); // Client MQTT créé et donne wifiClient comme transport

unsigned long lastMqttAttempt = 0; // temps de la dernière tentative de connexion MQTT
unsigned long lastReading = 0; //temps de la dernière tentative de lecture DHT11
// Mémorisent les instants distincts. 


//Code initial pour setup le tout. On met les esp32 en mode wifi, on lance la connexion.
void setup() {
  Serial.begin(9600);

  WiFi.mode(WIFI_STA); // Place ESP32 en mode station pour rejoindre le réseau WiFi
  WiFi.setAutoReconnect(true); // Reconnexion automatique si bug wifi
  WiFi.begin(wifiSsid, wifiPassword); // Lance la connexion

  mqtt.setServer(brokerIp, 1883); //enregistrement adresse et port broker dans le client MQTT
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
      if (mqtt.connect("esp32-a")) {
        Serial.println("Connecte au broker MQTT");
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
      mqtt.publish("esp32/esp32-a/temperature", temperatureText.c_str());

  // Publie l'humidité sur un topic distinct.
  const bool humiditySent =
      mqtt.publish("esp32/esp32-a/humidity", humidityText.c_str());

  // Vérifie si au moins une des deux publications a échoué côté client.
  if (!temperatureSent || !humiditySent) {
    Serial.println("Echec de publication MQTT");
  }
}

