In windows : 

First, you have to do these two things after installing Mosquitto 

1) You have to add the lines :

listener 1883
allow_anonymous true

at the end of the file mosquitto.conf (which is located in the C:\Program Files\Mosquitto folder in my case).
You have to add these lines as an administrator (It's a bit weird, but you have to launch notepad with ctrl+shift+enter)

2) You have to add a new rule on your firewall, s.t. you allow what enters through the 1883 port.

(Pare-feu Windows Defender > Paramètres avancés > Règles de trafic entrant > Nouvelle règle.
 Port > TCP > Port local spécifique : 1883 > Autoriser la connexion.)


In order to make the broker listen to the topic, you have to run PowerShell, as an administrator and be in the folder under the folder where the Mosquitto package is installed. (In my cases I have to be in the C:\Program Files\Mosquitto folder for it to work)

(so you have to cd your way through it)

Then, you have to execute these lines

To subscribe to the topic :
.\mosquitto_sub.exe -h localhost -t "esp32/esp32-a/#" -v 

To publish a message to the topic
.\mosquitto_pub.exe -h localhost -t "esp32/esp32-a/command" -m "message" that we want to send" 



