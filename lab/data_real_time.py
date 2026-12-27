import base64
import hashlib
import hmac
import json
import os
import time
from pathlib import Path
from queue import Queue, Empty
import argparse
import matplotlib.pyplot as plt
import paho.mqtt.client as mqtt
from Crypto.Cipher import AES
from Crypto.Random import get_random_bytes
from Crypto.Util.Padding import pad, unpad

parser = argparse.ArgumentParser(
    description="ESP32 MQTT server"
)

parser.add_argument(
    "--mode",
    choices=["none", "counter", "hmac", "secure"],
    default=os.environ.get("SECURITY_MODE", "secure"),
    help="Security mode (default: secure)"
)

args = parser.parse_args()
SECURITY_MODE = args.mode.strip().lower()
if SECURITY_MODE not in ("none", "counter", "hmac", "secure"):
    parser.error(f"invalid security mode: {args.mode!r}")
    
USES_COUNTER = SECURITY_MODE in ("counter", "hmac", "secure")
USES_HMAC = SECURITY_MODE in ("hmac", "secure")
USES_AES = SECURITY_MODE == "secure"

print(f"Security mode: {SECURITY_MODE.upper()}")

# ---------- MQTT ----------
MQTT_BROKER = "localhost"
DEVICES = ["esp32-a", "esp32-b"]
DEVICE_TO_SERVER = "device-to-server"
SERVER_TO_DEVICE = "server-to-device"

# Le bouton de chaque ESP32 commande la LED de l'autre (via le serveur)
PEER = {"esp32-a": "esp32-b", "esp32-b": "esp32-a"}

SENSOR_TOPICS = [f"esp32/{device}/{kind}" for device in DEVICES for kind in ("temperature", "humidity")]
BUTTON_TOPICS = [f"esp32/{device}/button" for device in DEVICES]

# ---------- KEYS (only needed when HMAC / AES is used) ----------
AES_KEY = {}
HMAC_KEY = {}

# Each ESP32 has its own AES and HMAC keys.
# The server loads the corresponding key file so that it can authenticate messages from, and send protected messages to, each device.
# These files are only required in HMAC and SECURE modes.
if USES_HMAC:
    for device in DEVICES:
        with open(Path(__file__).with_name(f"{device}_keys.json"), "r", encoding="utf-8") as file:
            keys = json.load(file)
        if keys.get("device_id") != device:
            raise ValueError(f"Wrong ID in key file for {device}")
        AES_KEY[device] = base64.b64decode(keys["aes_key_b64"])
        HMAC_KEY[device] = base64.b64decode(keys["hmac_key_b64"])


# ---------- COUNTERS (persistent, only used when the mode needs them) ----------
# The server stores counters in files so that replay protection continues to work after the Python program is restarted
# "last" is the last accepted counter received from a device
# "sent" is the last counter used for messages sent to that device
def load_counter(device, name):
    file = Path(__file__).with_name(f"{device}_{name}_counter.txt")
    if file.exists():
        return int(file.read_text())
    return 0


if USES_COUNTER:
    last_counter = {device: load_counter(device, "last") for device in DEVICES}
    sent_counter = {device: load_counter(device, "sent") for device in DEVICES}
else:
    last_counter = {}
    sent_counter = {}


def parse_counter(text):
    """Strict parsing: ASCII digits only, fits in 32 bits (same rule as the ESP32)."""
    if not (text.isascii() and text.isdigit()) or len(text) > 10:
        raise ValueError("bad counter")
    value = int(text)
    if value > 0xFFFFFFFF:
        raise ValueError("bad counter")
    return value




# Only persist the counter after all applicable checks have succeeded.
def accept_counter(device, counter):
    last_counter[device] = counter
    Path(__file__).with_name(f"{device}_last_counter.txt").write_text(str(counter))


def compute_tag(device, direction, topic, counter, body):
    """
    HMAC-SHA256 over  device|direction|topic|counter|body
      - HMAC mode  : body = plaintext
      - SECURE mode: body = iv_b64|ciphertext_b64
    """
    signed_text = f"{device}|{direction}|{topic}|{counter}|{body}"
    return hmac.new(HMAC_KEY[device], signed_text.encode("utf-8"), hashlib.sha256).digest()


# ---------- SECURITY ----------
def verify_and_decrypt(topic, payload):
    """
    Message format depends on SECURITY_MODE:
      none    : plaintext
      counter : counter|plaintext
      hmac    : counter|plaintext|HMAC
      secure  : counter|IV|ciphertext|HMAC     (IV, ciphertext, HMAC in Base64)
    Returns the plaintext if the message is acceptable, else None.
    """
    topic_parts = topic.split("/")
    if len(topic_parts) < 2 or topic_parts[1] not in DEVICES:
        print(f"REJECTED: unknown device in topic {topic}")
        return None
    device = topic_parts[1]
    try:
        raw = payload.decode("utf-8")
        if SECURITY_MODE == "none":
            return raw
        fields = raw.split("|")
        
        if SECURITY_MODE == "counter":
            if len(fields) != 2:
                raise ValueError("wrong field count")
            counter = parse_counter(fields[0])
            plaintext = fields[1]

        elif SECURITY_MODE == "hmac":
            if len(fields) != 3:
                raise ValueError("wrong field count")
            counter = parse_counter(fields[0])
            plaintext = fields[1]
            received_tag = base64.b64decode(fields[2], validate=True)
            # Recalculate the tag using the received message fields
            expected_tag = compute_tag(device, DEVICE_TO_SERVER, topic, counter, plaintext)
            if not hmac.compare_digest(received_tag, expected_tag):
                print(f"REJECTED: invalid HMAC from {device}")
                return None

        else:  # secure
            if len(fields) != 4:
                raise ValueError("wrong field count")
            counter_text, iv_b64, ciphertext_b64, tag_b64 = fields
            counter = parse_counter(counter_text)
            iv = base64.b64decode(iv_b64, validate=True)
            ciphertext = base64.b64decode(ciphertext_b64, validate=True)
            received_tag = base64.b64decode(tag_b64, validate=True)

            # HMAC is verified BEFORE any decryption
            expected_tag = compute_tag(device, DEVICE_TO_SERVER, topic, counter, f"{iv_b64}|{ciphertext_b64}")
            if not hmac.compare_digest(received_tag, expected_tag):
                print(f"REJECTED: invalid HMAC from {device}")
                return None

        # Replay protection (counter / hmac / secure)
        if counter <= last_counter[device]:
            print(f"REJECTED: replayed counter {counter} from {device} (last accepted: {last_counter[device]})")
            return None

        if USES_AES:
            plaintext = unpad(AES.new(AES_KEY[device], AES.MODE_CBC, iv).decrypt(ciphertext), AES.block_size).decode("utf-8")

    except ValueError:
        print("REJECTED: malformed message")
        return None

    accept_counter(device, counter)
    return plaintext


def encrypt_and_sign(device, topic, plaintext):
    """Builds the outgoing payload (server -> device) according to SECURITY_MODE."""
    if SECURITY_MODE == "none":
        return plaintext
    sent_counter[device] += 1
    counter = sent_counter[device]
    Path(__file__).with_name(f"{device}_sent_counter.txt").write_text(str(counter))
    if SECURITY_MODE == "counter":
        return f"{counter}|{plaintext}"
    if SECURITY_MODE == "hmac":
        tag_b64 = base64.b64encode(compute_tag(device, SERVER_TO_DEVICE, topic, counter, plaintext)).decode("ascii")
        return f"{counter}|{plaintext}|{tag_b64}"
    # secure
    iv = get_random_bytes(16)
    ciphertext = AES.new(AES_KEY[device], AES.MODE_CBC, iv).encrypt(pad(plaintext.encode("utf-8"), AES.block_size))
    iv_b64 = base64.b64encode(iv).decode("ascii")
    ciphertext_b64 = base64.b64encode(ciphertext).decode("ascii")

    tag = compute_tag(device, SERVER_TO_DEVICE, topic, counter, f"{iv_b64}|{ciphertext_b64}")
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

ax_temp.set_title(f"Temperature and humidity (security mode: {SECURITY_MODE.upper()})")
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
    try:
        text = verify_and_decrypt(msg.topic, msg.payload)
        if text is None:
            return

        if msg.topic in BUTTON_TOPICS:
            if text not in ("0", "1"):
                print(f"REJECTED: invalid button value on {msg.topic}")
                return
            # Le serveur retransmet la commande à l'autre ESP32
            sender = msg.topic.split("/")[1]
            target = PEER[sender]
            led_topic = f"esp32/{target}/led"
            client.publish(led_topic, encrypt_and_sign(target, led_topic, text))
            print(f"Button {text} : {sender} -> {target}")
        elif msg.topic in SENSOR_TOPICS:
            value = float(text)
            elapsed_time = time.monotonic() - start_time

            # Transfert de la mesure vers le thread principal
            data_queue.put((msg.topic, elapsed_time, value))
            print(f"{msg.topic} : {elapsed_time:.1f}s : {value:.2f}")
    except ValueError:
        print(f"REJECTED: invalid value on {msg.topic}")
    except Exception as error:
        print(f"ERROR while handling {msg.topic}: {error!r}")


# ---------- MQTT CLIENT ----------
client = mqtt.Client(mqtt.CallbackAPIVersion.VERSION2)

client.on_connect = on_connect
client.on_message = on_message

client.connect(MQTT_BROKER, 1883, 60)
client.loop_start()

plt.show(block=False)


# ---------- MAIN LOOP ----------
WINDOW_SIZE = 40
TIMEOUT = 10

try:
    while plt.fignum_exists(figure.number):

        # Récupération des nouveaux messages MQTT disponibles
        while True:
            try:
                topic, elapsed_time, value = data_queue.get_nowait()
            except Empty:
                break

            # Insert a gap if the previous measurement has expired
            if x_data[topic]:
                last_time = x_data[topic][-1]

                if elapsed_time - last_time >= TIMEOUT:
                    x_data[topic].append(last_time + TIMEOUT)
                    y_data[topic].append(float("nan"))

            # Store the new measurement
            x_data[topic].append(elapsed_time)
            y_data[topic].append(value)

        current_time = time.monotonic() - start_time

        # Calcul des bornes de la fenêtre temporelle glissante
        window_start = max(0, current_time - WINDOW_SIZE)
        window_end = window_start + WINDOW_SIZE

        for topic in SENSOR_TOPICS:
            if y_data[topic]:
                # Maintien de la dernière mesure pendant 10 secondes si aucune nouvelle mesure n'est reçue, après, on met NaN 
                last_time = x_data[topic][-1]
                last_value = y_data[topic][-1]

                if current_time - last_time >= TIMEOUT:
                    x_plot = x_data[topic] + [last_time + TIMEOUT, current_time]
                    y_plot = y_data[topic] + [float("nan"), float("nan")]
                else:
                    x_plot = x_data[topic] + [current_time]
                    y_plot = y_data[topic] + [last_value]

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
