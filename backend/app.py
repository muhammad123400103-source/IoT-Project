
from flask import Flask, request, jsonify, send_from_directory
from flask_cors import CORS
from datetime import datetime
from pathlib import Path
import time
import threading
import json
import paho.mqtt.client as mqtt

app = Flask(__name__)
CORS(app)

# ==========================================
# LOKASI PROYEK
# ==========================================

BASE_DIR = Path(__file__).resolve().parent.parent

# ==========================================
# KONFIGURASI MQTT
# ==========================================

MQTT_BROKER = "10.177.187.150"
MQTT_PORT = 1883
MQTT_TOPIC = "boat/sensor"

mqtt_client = mqtt.Client(
    mqtt.CallbackAPIVersion.VERSION2,
    client_id="Flask-IoT-Boat"
)

# ==========================================
# DATA SENSOR
# ==========================================

sensor_data = {
    "temperature": 0,
    "turbidity_adc": 0,
    "turbidity_voltage": 0,
    "turbidity": None,
    "timestamp": None
}

sensor_lock = threading.Lock()

# ==========================================
# DATA KONTROL MOTOR
# ==========================================

control_data = {
    "command": "stop",
    "speed": 0,
    "updated_at": None
}

last_command_time = 0
CONTROL_TIMEOUT = 3.0

control_lock = threading.Lock()

VALID_COMMANDS = [
    "forward",
    "backward",
    "left",
    "right",
    "stop"
]

# ==========================================
# MQTT: KETIKA TERHUBUNG
# ==========================================

def on_connect(client, userdata, flags, reason_code, properties):
    if reason_code.is_failure:
        print("MQTT gagal terhubung:", reason_code)
        return

    print("MQTT Broker berhasil terhubung!")

    client.subscribe(MQTT_TOPIC)

    print("Berlangganan topik:", MQTT_TOPIC)


# ==========================================
# MQTT: MENERIMA DATA ESP32
# ==========================================

def on_message(client, userdata, message):
    global sensor_data

    try:
        payload = message.payload.decode("utf-8")
        data = json.loads(payload)

        with sensor_lock:
            sensor_data = {
                "temperature": data.get("temperature", 0),
                "turbidity_adc": data.get("turbidity_adc", 0),
                "turbidity_voltage": data.get("turbidity_voltage", 0),
                "turbidity": data.get("turbidity", None),
                "timestamp": datetime.now().isoformat()
            }

        print("Data sensor MQTT diterima:", sensor_data)

    except Exception as e:
        print("Gagal membaca data MQTT:", e)


# Daftarkan fungsi MQTT
mqtt_client.on_connect = on_connect
mqtt_client.on_message = on_message


# ==========================================
# MEMULAI MQTT SUBSCRIBER
# ==========================================

def start_mqtt():
    print("Menghubungkan Flask ke MQTT Broker...")

    mqtt_client.connect_async(
        MQTT_BROKER,
        MQTT_PORT,
        keepalive=60
    )

    mqtt_client.loop_start()


# ==========================================
# MENAMPILKAN WEBSITE LOKAL
# ==========================================

@app.route("/")
def home():
    return send_from_directory(BASE_DIR, "index.html")


# ==========================================
# MENERIMA DATA SENSOR HTTP (CADANGAN)
# ==========================================

@app.route("/api/sensor", methods=["POST"])
def receive_sensor():
    global sensor_data

    data = request.get_json(silent=True)

    if not data:
        return jsonify({
            "status": "error",
            "message": "Data kosong"
        }), 400

    with sensor_lock:
        sensor_data = {
            "temperature": data.get("temperature", 0),
            "turbidity_adc": data.get("turbidity_adc", 0),
            "turbidity_voltage": data.get("turbidity_voltage", 0),
            "turbidity": data.get("turbidity", None),
            "timestamp": datetime.now().isoformat()
        }

    print("Data sensor HTTP diterima:", sensor_data)

    return jsonify({"status": "success"})


# ==========================================
# MENGIRIM DATA SENSOR KE WEBSITE
# ==========================================

@app.route("/api/sensor", methods=["GET"])
def get_sensor():

    with sensor_lock:
        return jsonify(sensor_data)


# ==========================================
# MENERIMA PERINTAH DARI WEBSITE
# ==========================================

@app.route("/api/control", methods=["POST"])
def receive_control():
    global control_data, last_command_time

    data = request.get_json(silent=True)

    if not data:
        return jsonify({
            "status": "error",
            "message": "Data perintah kosong"
        }), 400

    command = data.get("command")
    speed = data.get("speed", 180)

    if command not in VALID_COMMANDS:
        return jsonify({
            "status": "error",
            "message": "Perintah tidak valid"
        }), 400

    if isinstance(speed, bool) or not isinstance(speed, int):
        return jsonify({
            "status": "error",
            "message": "Kecepatan harus berupa bilangan bulat"
        }), 400

    if speed < 0 or speed > 255:
        return jsonify({
            "status": "error",
            "message": "Kecepatan harus antara 0 sampai 255"
        }), 400

    if command == "stop":
        speed = 0

    with control_lock:
        control_data = {
            "command": command,
            "speed": speed,
            "updated_at": datetime.now().isoformat()
        }

        last_command_time = time.monotonic()

    print("Perintah motor diterima:", control_data)

    return jsonify({
        "status": "success",
        "command": command,
        "speed": speed
    })


# ==========================================
# ESP32 MENGAMBIL PERINTAH MOTOR
# ==========================================

@app.route("/api/control", methods=["GET"])
def get_control():

    with control_lock:

        elapsed = time.monotonic() - last_command_time

        if last_command_time == 0 or elapsed > CONTROL_TIMEOUT:
            return jsonify({
                "command": "stop",
                "speed": 0,
                "active": False
            })

        return jsonify({
            "command": control_data["command"],
            "speed": control_data["speed"],
            "active": True,
            "updated_at": control_data["updated_at"]
        })


# ==========================================
# MENJALANKAN SERVER
# ==========================================

if __name__ == "__main__":

    print("================================")
    print("IOT BOAT MONITOR BACKEND")
    print("================================")

    # Mulai MQTT Subscriber
    start_mqtt()

    print("Server Flask berjalan di port 5000")

    try:
        app.run(
            host="0.0.0.0",
            port=5000,
            debug=False,
            threaded=True
        )

    finally:
        mqtt_client.disconnect()
        mqtt_client.loop_stop()
