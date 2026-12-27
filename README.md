# ELEC-H423-labs

Ce dépôt contient le laboratoire ELEC-H423 sur la sécurisation des communications MQTT entre deux cartes ESP32.

Le système rassemble les relevés de température et d’humidité, affiche les données sur un ordinateur et transmet les appuis de bouton d’une carte à la LED de l’autre. Il permet également de comparer plusieurs niveaux de sécurité des messages MQTT et de tester l’authentification du firmware au démarrage.

## Où trouver les informations

| Ressource | Contenu |
|---|---|
| [`lab/setup.md`](lab/setup.md) | Guide complet d’installation, de configuration, d’exécution et de démonstration |
| [`lab/results_secure_boot.md`](lab/results_secure_boot.md) | Résultats expérimentaux de l’authentification du firmware : essais, commandes et sorties série |
| [`lab/mqtt_lab/mqtt_lab.ino`](lab/mqtt_lab/mqtt_lab.ino) | Firmware principal des deux ESP32 : Wi-Fi, MQTT, capteur DHT11, bouton, LED et modes de sécurité |
| [`lab/mqtt_lab/mqtt_verif.ino`](lab/mqtt_lab/mqtt_verif.ino) | Vérification logicielle du firmware au démarrage |
| [`lab/mqtt_lab/firmware_signature.h`](lab/mqtt_lab/firmware_signature.h) | Clé de signature du firmware et politique d’application du contrôle |
| [`lab/data_real_time.py`](lab/data_real_time.py) | Serveur Python : réception MQTT, graphiques en temps réel et relais des boutons vers les LEDs |
| [`lab/key_manager.py`](lab/key_manager.py) | Génération des clés maîtresse, AES, HMAC et dérivation des clés |
| [`lab/sign_firmware.py`](lab/sign_firmware.py) | Création de la signature `fw.sig` du binaire ESP32 |
| [`lab/requirements.txt`](lab/requirements.txt) | Dépendances Python du laboratoire |

## Contenu du laboratoire

- Matériel requis : deux ESP32, deux DHT11, deux boutons poussoirs et deux LEDs.
- Installation du broker Mosquitto sur Windows, Linux ou macOS.
- Génération et installation des clés utilisées par les cartes et le serveur.
- Compilation, signature et programmation du firmware sur chaque carte.
- Lancement du serveur Python et capture du trafic MQTT avec Wireshark.
- Comparaison des quatre modes de sécurité : `NONE`, `COUNTER`, `HMAC` et `SECURE`.
- Test logiciel de l’authentification du firmware avant la connexion Wi-Fi/MQTT.

## Démarrer rapidement

Le guide pas à pas se trouve dans [`lab/setup.md`](lab/setup.md). Il contient notamment :

- les exigences matérielles et logicielles dans les sections **Requirements** et **Hardware** ;
- l’installation du broker Mosquitto dans **Mosquitto broker setup** ;
- la préparation des clés et du firmware dans **Python setup and key generation** et **Configure, build, sign and flash each ESP32** ;
- le lancement du système dans **Run the system** ;
- les démonstrations des modes MQTT dans **Demonstration of the security modes** ;
- la démonstration du contrôle du firmware dans **Demonstration of firmware authentication** ;
- les problèmes fréquents dans **Troubleshooting**.

> **Avertissement :** les fichiers `master_key.json`, `*_keys.json`, `*_counter.txt` et `fw.sig` sont générés localement et ne doivent pas être publiés ni utilisés hors d’un environnement de laboratoire.
