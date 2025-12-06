from ultralytics import YOLO
import cv2
import socket
from playsound import playsound
import threading

# ==================================================
# UDP CONFIGURATION
# ==================================================
ESP32_IP = "10.57.89.2"   # Replace with your ESP32's IP
UDP_PORT = 8888
sock = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)

# ==================================================
# LOAD YOLOv8 MODELS
# ==================================================
model_face = YOLO(r"D:\aachi\best.pt")         # Main face (sleep/awake)
model_eyes = YOLO(r"D:\aachi\besteyes.pt")     # Eye detection

# ==================================================
# PLAY SOUND FUNCTION (runs in separate thread)
# ==================================================
def play_alarm():
    try:
        playsound(r"C:\Users\HP\OneDrive\Desktop\soundalarm\alarm.mp3")   # make sure alarm.mp3 is in same folder
    except Exception as e:
        print(f"⚠ Error playing sound: {e}")

# ==================================================
# OPEN WEBCAM
# ==================================================
cap = cv2.VideoCapture(0)
if not cap.isOpened():
    print("❌ Cannot open webcam")
    exit()

last_status = None
frame_count = 0

print("🚀 Drowsiness detection started... Press 'q' to quit.")

while True:
    ret, frame = cap.read()
    if not ret:
        print("❌ Failed to grab frame")
        break

    frame = cv2.flip(frame, 1)
    frame_small = cv2.resize(frame, (640, 480))

    # ==================================================
    # YOLO DETECTION
    # ==================================================
    results_face = model_face(frame_small, conf=0.5, verbose=False)
    if frame_count % 5 == 0:
        results_eyes = model_eyes(frame_small, conf=0.5, verbose=False)
    frame_count += 1

    status_text = "No Detection"
    status_color = (255, 255, 255)

    # FACE DETECTIONS
    for r in results_face:
        for box in r.boxes:
            x1, y1, x2, y2 = map(int, box.xyxy[0].tolist())
            conf = float(box.conf[0])
            cls_id = int(box.cls[0])
            label = model_face.names[cls_id]

            if label.lower() == "sleeping":
                status_text = "SLEEPING"
                status_color = (0, 0, 255)
                box_color = (0, 0, 255)
                text_color = (0, 0, 255)
            else:
                status_text = "AWAKE"
                status_color = (0, 255, 0)
                box_color = (0, 255, 0)
                text_color = (0, 255, 0)

            cv2.rectangle(frame, (x1, y1), (x2, y2), box_color, 2)
            cv2.putText(frame, f"{label} {conf:.2f}", (x1, y1 - 10),
                        cv2.FONT_HERSHEY_SIMPLEX, 0.8, text_color, 2)

    # EYE DETECTIONS
    if frame_count % 5 == 0:
        for r in results_eyes:
            for box in r.boxes:
                x1, y1, x2, y2 = map(int, box.xyxy[0].tolist())
                conf = float(box.conf[0])
                cls_id = int(box.cls[0])
                label = model_eyes.names[cls_id].lower()

                if "closed" in label or "drowsy" in label:
                    new_label = "Drowsy Eyes"
                    eye_color = (255, 255, 0)
                    cv2.rectangle(frame, (x1, y1), (x2, y2), eye_color, 2)
                    cv2.putText(frame, f"{new_label} {conf:.2f}", (x1, y1 - 10),
                                cv2.FONT_HERSHEY_SIMPLEX, 0.7, eye_color, 2)

    # ==================================================
    # SEND UDP + PLAY SOUND ON SLEEPING DETECTION
    # ==================================================
    if status_text in ["SLEEPING", "AWAKE"] and status_text != last_status:
        sock.sendto(status_text.encode(), (ESP32_IP, UDP_PORT))
        print(f"📡 Sent UDP: {status_text}")

        if status_text == "SLEEPING":
            print("🚨 ALERT: Drowsiness detected! Playing alarm...")
            threading.Thread(target=play_alarm, daemon=True).start()

        last_status = status_text

    # ==================================================
    # DISPLAY FRAME
    # ==================================================
    cv2.putText(frame, status_text, (20, 40),
                cv2.FONT_HERSHEY_SIMPLEX, 1.2, status_color, 3)
    cv2.imshow("🧠 Drowsiness + Eye Detection", frame)

    if cv2.waitKey(1) & 0xFF == ord('q'):
        break

# ==================================================
# CLEANUP
# ==================================================
cap.release()
cv2.destroyAllWindows()
sock.close()
print("🛑 Program ended.")
