import paho.mqtt.client as mqtt
import time
import matplotlib.pyplot as plt
from queue import Queue

# ---------- MQTT ----------
MQTT_BROKER = "localhost"
MQTT_TOPIC_TEMP = "esp32/esp32-b/temperature"

# File d'attente pour transférer les mesures de MQTT vers matplotlib
data_queue = Queue()

# Instant de démarrage
start_time = time.monotonic()

# ---------- PLOT ----------
plt.ion()
figure, ax = plt.subplots(figsize=(10, 6))

x_data = []
y_data = []

(line,) = ax.plot(
    [], [],
    marker="o",
    linestyle="-",
    drawstyle="steps-post"
)

ax.set_title("Temperature ESP32-B")
ax.set_xlabel("Time (s)")
ax.set_ylabel("Temperature (°C)")
ax.grid(True)

ax.set_xlim(0, 10)

# ---------- MQTT CALLBACKS ----------
def on_connect(client, userdata, flags, reason_code, properties):
    if reason_code == 0:
        client.subscribe(MQTT_TOPIC_TEMP)
        print(f"Subscribed to {MQTT_TOPIC_TEMP}")
    else:
        print(f"Connection failed: {reason_code}")


def on_message(client, userdata, msg):
    try:
        temperature = float(msg.payload.decode("utf-8"))
        elapsed_time = time.monotonic() - start_time

        # Transfert de la mesure vers le thread principal
        data_queue.put((elapsed_time, temperature))

    except ValueError:
        print("Invalid temperature received")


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
        while not data_queue.empty():
            elapsed_time, temperature = data_queue.get()

            x_data.append(elapsed_time)
            y_data.append(temperature)

            print(f"{elapsed_time:.1f}s : {temperature:.2f}°C")

        current_time = time.monotonic() - start_time

        # Calcul des bornes de la fenêtre temporelle glissante
        window_start = max(0, current_time - WINDOW_SIZE)
        window_end = window_start + WINDOW_SIZE

        if y_data:
            # Maintien de la dernière mesure jusqu'à la réception de la suivante
            x_plot = x_data + [current_time]
            y_plot = y_data + [y_data[-1]]

            # Conservation des points pertinents pour la fenêtre,
            # y compris la dernière mesure précédant son début
            first_visible = 0
            while (first_visible + 1 < len(x_plot)
                   and x_plot[first_visible + 1] <= window_start):
                first_visible += 1

            x_plot = [window_start] + x_plot[first_visible + 1:]
            y_plot = [y_plot[first_visible]] + y_plot[first_visible + 1:]

            line.set_data(x_plot, y_plot)

            ax.relim()
            ax.autoscale_view(scalex=False, scaley=True)

        ax.set_xlim(window_start, window_end)

        figure.canvas.draw_idle()
        plt.pause(0.1)

except KeyboardInterrupt:
    print("Stopping...")

finally:
    client.loop_stop()
    client.disconnect()
    plt.close("all")