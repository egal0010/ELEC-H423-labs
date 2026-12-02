import base64
import hashlib
import hmac
import json
import time
from pathlib import Path
from queue import Queue, Empty

import matplotlib.pyplot as plt
import paho.mqtt.client as mqtt
from Crypto.Cipher import AES
from Crypto.Random import get_random_bytes
from Crypto.Util.Padding import pad, unpad

# ---------- MQTT ----------
MQTT_BROKER = "localhost"
DEVICES = ["esp32-a", "esp32-b"]
DEVICE_TO_SERVER = "device-to-server"
SERVER_TO_DEVICE = "server-to-device"

# Le bouton de chaque ESP32 commande la LED de l'autre (via le serveur)
PEER = {"esp32-a": "esp32-b", "esp32-b": "esp32-a"}

SENSOR_TOPICS = [f"esp32/{device}/{kind}" for device in DEVICES for kind in ("temperature", "humidity")]
BUTTON_TOPICS = [f"esp32/{device}/button" for device in DEVICES]

# ---------- KEYS ----------
AES_KEY = {}
HMAC_KEY = {}

for device in DEVICES:
    with open(Path(__file__).with_name(f"{device}_keys.json"), "r", encoding="utf-8") as file:
        keys = json.load(file)
    if keys.get("device_id") != device:
        raise ValueError(f"Wrong ID in key file for {device}")
    AES_KEY[device] = base64.b64decode(keys["aes_key_b64"])
    HMAC_KEY[device] = base64.b64decode(keys["hmac_key_b64"])


def load_counter(device, name):
    file = Path(__file__).with_name(f"{device}_{name}_counter.txt")
    if file.exists():
        return int(file.read_text())
    return 0


last_counter = {device: load_counter(device, "last") for device in DEVICES}
sent_counter = {device: load_counter(device, "sent") for device in DEVICES}


# ---------- SECURITY ----------
def verify_and_decrypt(topic, payload):
    """
    Message format: counter|IV|ciphertext|HMAC  (IV, ciphertext, HMAC in Base64)
    Returns the decrypted text if the message is authentic and new, else None.
    """
    device = topic.split("/")[1]
    try:
        counter_text, iv_b64, ciphertext_b64, tag_b64 = payload.decode("utf-8").split("|")
        counter = int(counter_text)
        iv = base64.b64decode(iv_b64, validate=True)
        ciphertext = base64.b64decode(ciphertext_b64, validate=True)
        received_tag = base64.b64decode(tag_b64, validate=True)

        signed_text = f"{device}|{DEVICE_TO_SERVER}|{topic}|{counter}|{iv_b64}|{ciphertext_b64}"
        expected_tag = hmac.new(HMAC_KEY[device], signed_text.encode("utf-8"), hashlib.sha256).digest()

        if not hmac.compare_digest(received_tag, expected_tag):
            print(f"REJECTED: invalid HMAC from {device}")
            return None

        if counter <= last_counter[device]:
            print(f"REJECTED: replayed counter {counter} from {device} (last accepted: {last_counter[device]})")
            return None

        plaintext = unpad(AES.new(AES_KEY[device], AES.MODE_CBC, iv).decrypt(ciphertext), AES.block_size).decode("utf-8")

    except ValueError:
        print("REJECTED: malformed message")
        return None

    last_counter[device] = counter
    Path(__file__).with_name(f"{device}_last_counter.txt").write_text(str(counter))
    return plaintext


def encrypt_and_sign(device, topic, plaintext):
    sent_counter[device] += 1
    counter = sent_counter[device]
    Path(__file__).with_name(f"{device}_sent_counter.txt").write_text(str(counter))

    iv = get_random_bytes(16)
    ciphertext = AES.new(AES_KEY[device], AES.MODE_CBC, iv).encrypt(pad(plaintext.encode("utf-8"), AES.block_size))
    iv_b64 = base64.b64encode(iv).decode("ascii")
    ciphertext_b64 = base64.b64encode(ciphertext).decode("ascii")

    signed_text = f"{device}|{SERVER_TO_DEVICE}|{topic}|{counter}|{iv_b64}|{ciphertext_b64}"
    tag = hmac.new(HMAC_KEY[device], signed_text.encode("utf-8"), hashlib.sha256).digest()
    tag_b64 = base64.b64encode(tag).decode("ascii")

    return f"{counter}|{iv_b64}|{ciphertext_b64}|{tag_b64}"


# File d'attente pour transférer les mesures de MQTT vers matplotlib
data_queue = Queue()

# Instant de démarrage
start_time = time.monotonic()

# ---------- PLOT ----------
plt.ion()
figure, (ax_temp, ax_hum) = plt.subplots(2, 1, figsize=(10, 8), sharex=True)

# Une courbe par ESP32 et par grandeur
x_data = {}
y_data = {}
lines = {}

for device in DEVICES:
    for kind, ax in (("temperature", ax_temp), ("humidity", ax_hum)):
        topic = f"esp32/{device}/{kind}"
        x_data[topic] = []
        y_data[topic] = []

        (lines[topic],) = ax.plot(
            [], [],
            marker="o",
            linestyle="-",
            drawstyle="steps-post",
            label=device
        )

ax_temp.set_title("Temperature and humidity (authenticated and encrypted)")
ax_temp.set_ylabel("Temperature (°C)")
ax_hum.set_ylabel("Humidity (%)")
ax_hum.set_xlabel("Time (s)")

for ax in (ax_temp, ax_hum):
    ax.grid(True)
    ax.legend(loc="upper left")

ax_temp.set_xlim(0, 10)

# ---------- MQTT CALLBACKS ----------
def on_connect(client, userdata, flags, reason_code, properties):
    if reason_code == 0:
        for topic in SENSOR_TOPICS + BUTTON_TOPICS:
            client.subscribe(topic)
            print(f"Subscribed to {topic}")
    else:
        print(f"Connection failed: {reason_code}")


def on_message(client, userdata, msg):
    text = verify_and_decrypt(msg.topic, msg.payload)
    if text is not None:
        if msg.topic in BUTTON_TOPICS:
            # Le serveur retransmet la commande à l'autre ESP32
            sender = msg.topic.split("/")[1]
            target = PEER[sender]
            led_topic = f"esp32/{target}/led"
            client.publish(led_topic, encrypt_and_sign(target, led_topic, text))
            print(f"Button {text} : {sender} -> {target}")
        else:
            elapsed_time = time.monotonic() - start_time

            # Transfert de la mesure vers le thread principal
            data_queue.put((msg.topic, elapsed_time, float(text)))
            print(f"{msg.topic} : {elapsed_time:.1f}s : {float(text):.2f}")


# ---------- MQTT CLIENT ----------
client = mqtt.Client(mqtt.CallbackAPIVersion.VERSION2)

client.on_connect = on_connect
client.on_message = on_message

client.connect(MQTT_BROKER, 1883, 60)
client.loop_start()

plt.show(block=False)


# ---------- MAIN LOOP ----------
WINDOW_SIZE = 40

try:
    while plt.fignum_exists(figure.number):

        # Récupération des nouveaux messages MQTT disponibles
        while True:
            try:
                topic, elapsed_time, value = data_queue.get_nowait()
            except Empty:
                break

            x_data[topic].append(elapsed_time)
            y_data[topic].append(value)

        current_time = time.monotonic() - start_time

        # Calcul des bornes de la fenêtre temporelle glissante
        window_start = max(0, current_time - WINDOW_SIZE)
        window_end = window_start + WINDOW_SIZE

        for topic in SENSOR_TOPICS:
            if y_data[topic]:
                # Maintien de la dernière mesure jusqu'à la réception de la suivante
                x_plot = x_data[topic] + [current_time]
                y_plot = y_data[topic] + [y_data[topic][-1]]

                # Conservation des points pertinents pour la fenêtre,
                # y compris la dernière mesure précédant son début
                first_visible = 0
                while (first_visible + 1 < len(x_plot)
                       and x_plot[first_visible + 1] <= window_start):
                    first_visible += 1

                x_plot = [window_start] + x_plot[first_visible + 1:]
                y_plot = [y_plot[first_visible]] + y_plot[first_visible + 1:]

                lines[topic].set_data(x_plot, y_plot)

        for ax in (ax_temp, ax_hum):
            ax.relim()
            ax.autoscale_view(scalex=False, scaley=True)

        ax_temp.set_xlim(window_start, window_end)

        figure.canvas.draw_idle()
        plt.pause(0.1)
except KeyboardInterrupt:
    print("Stopping...")
finally:
    client.loop_stop()
    client.disconnect()
    plt.close("all")
