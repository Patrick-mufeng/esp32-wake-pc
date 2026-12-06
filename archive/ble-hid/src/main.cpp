// 【实验版】ESP32-WROOM-32 直接作为 BLE HID 键盘
//
// 触发：按板载 BOOT 键 → 通过 BLE 发送一次 F15 按键
//
// 注意：ESP32 的蓝牙是 BLE（低功耗蓝牙），只能被支持 BLE HID 的主机识别。
// Windows 侧需要先在"设置 → 蓝牙和其他设备"里配对一次。
// 配对后在 设备管理器 → 键盘 → 该设备 → 电源管理 里勾选"允许此设备唤醒计算机"。
// 如果该选项是灰的，说明你的蓝牙适配器不支持从睡眠唤醒，请改用 CH9329 方案。

#include <Arduino.h>
#include <BLEDevice.h>
#include <BLEServer.h>
#include <BLEUtils.h>
#include <BLEHIDDevice.h>
#include <HIDTypes.h>

#include "config.h"

namespace {

BLEServer       *gServer   = nullptr;
BLEHIDDevice    *gHid      = nullptr;
BLECharacteristic *gInput  = nullptr;
bool             gConnected = false;
bool             gRestartAdvertising = false;

uint32_t g_lastButtonMs   = 0;
uint32_t g_lastBlinkMs    = 0;
bool     g_ledState       = false;

// ---------------------------------------------------------------- HID report map
// 标准 8 字节键盘报告：修饰键(1) + 保留(1) + 6 个键值
const uint8_t REPORT_MAP[] = {
    0x05, 0x01,        // Usage Page (Generic Desktop)
    0x09, 0x06,        // Usage (Keyboard)
    0xA1, 0x01,        // Collection (Application)
    0x85, 0x01,        //   Report ID (1)
    0x05, 0x07,        //   Usage Page (Keyboard/Keypad)
    0x19, 0xE0,        //   Usage Minimum (0xE0)
    0x29, 0xE7,        //   Usage Maximum (0xE7)
    0x15, 0x00,        //   Logical Minimum (0)
    0x25, 0x01,        //   Logical Maximum (1)
    0x75, 0x01,        //   Report Size (1)
    0x95, 0x08,        //   Report Count (8)
    0x81, 0x02,        //   Input (Data, Variable, Absolute)  -- 修饰键位
    0x95, 0x01,        //   Report Count (1)
    0x75, 0x08,        //   Report Size (8)
    0x81, 0x01,        //   Input (Constant)                  -- 保留字节
    0x95, 0x06,        //   Report Count (6)
    0x75, 0x08,        //   Report Size (8)
    0x15, 0x00,        //   Logical Minimum (0)
    0x25, 0x65,        //   Logical Maximum (101)
    0x05, 0x07,        //   Usage Page (Keyboard/Keypad)
    0x19, 0x00,        //   Usage Minimum (0)
    0x29, 0x65,        //   Usage Maximum (101)
    0x81, 0x00,        //   Input (Data, Array)               -- 6 个键值
    0xC0               // End Collection
};

// ---------------------------------------------------------------- server callbacks
class ServerCallbacks : public BLEServerCallbacks {
    void onConnect(BLEServer *server) override {
        gConnected = true;
        Serial.println("[ble] host connected");
    }

    void onDisconnect(BLEServer *server) override {
        gConnected = false;
        gRestartAdvertising = true;
        Serial.println("[ble] host disconnected");
    }
};

// ---------------------------------------------------------------- helpers
void sendKeyOnce(uint8_t keycode) {
    if (!gConnected || gInput == nullptr) return;

    uint8_t down[8] = {0x00, 0x00, keycode, 0x00, 0x00, 0x00, 0x00, 0x00};
    uint8_t up[8]   = {0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00};

    gInput->setValue(down, sizeof(down));
    gInput->notify();
    delay(80);
    gInput->setValue(up, sizeof(up));
    gInput->notify();
}

void doWake() {
    Serial.println("[wake] sending BLE HID report (F15)");

    if (!gConnected) {
        Serial.println("[wake] no host connected; advertising...");
        gRestartAdvertising = true;
        return;
    }

    for (uint8_t i = 0; i < WAKE_REPEAT; i++) {
        sendKeyOnce(WAKE_KEYCODE);
        delay(300);
    }

    Serial.println("[wake] done");
}

void startAdvertising() {
    BLEAdvertising *adv = BLEDevice::getAdvertising();
    adv->setAppearance(HID_KEYBOARD);
    adv->addServiceUUID(gHid->hidService()->getUUID());
    adv->setScanResponse(true);
    adv->setMinPreferred(0x06);
    adv->setMinPreferred(0x12);
    BLEDevice::startAdvertising();
    Serial.println("[ble] advertising as " BLE_DEVICE_NAME);
}

} // namespace

void setup() {
    Serial.begin(115200);
    delay(200);

    pinMode(PIN_STATUS_LED, OUTPUT);
    pinMode(PIN_WAKE_BUTTON, INPUT_PULLUP);
    digitalWrite(PIN_STATUS_LED, LOW);

    Serial.println();
    Serial.println("=== ESP32 BLE WakeKey (experimental) ===");

    BLEDevice::init(BLE_DEVICE_NAME);
    BLEDevice::setEncryptionLevel(ESP_BLE_SEC_ENCRYPT_NO_MITM);

    gServer = BLEDevice::createServer();
    gServer->setCallbacks(new ServerCallbacks());

    gHid = new BLEHIDDevice(gServer);
    gHid->manufacturer("DIY");
    gHid->pnp(0x02, 0xE502, 0xA111, 0x0210);
    gHid->hidInfo(0x00, 0x02);

    gInput = gHid->inputReport(1);
    uint8_t zeroReport[8] = {0};
    gInput->setValue(zeroReport, sizeof(zeroReport));
    gInput->setNotifyProperty(true);

    gHid->reportMap((uint8_t *)REPORT_MAP, sizeof(REPORT_MAP));

    // 标准键盘输出报告（LED 状态），不处理也要创建，否则部分主机配对异常
    uint8_t outputReport[1] = {0};
    gHid->outputReport(1)->setValue(outputReport, sizeof(outputReport));

    gHid->startServices();
    startAdvertising();

    Serial.println("[ready] press BOOT key to send F15");
}

void loop() {
    // 长按检测（简单防抖：按下沿触发）
    static bool wasDown = false;
    bool down = (digitalRead(PIN_WAKE_BUTTON) == LOW);
    if (down && !wasDown && millis() - g_lastButtonMs > 800) {
        g_lastButtonMs = millis();
        doWake();
    }
    wasDown = down;

    if (gRestartAdvertising && !gConnected) {
        gRestartAdvertising = false;
        delay(200);
        startAdvertising();
    }

    // 空闲慢闪 / 连接常亮
    if (millis() - g_lastBlinkMs > 1000) {
        g_lastBlinkMs = millis();
        if (gConnected) {
            digitalWrite(PIN_STATUS_LED, HIGH);
        } else {
            g_ledState = !g_ledState;
            digitalWrite(PIN_STATUS_LED, g_ledState ? HIGH : LOW);
        }
    }

    delay(10);
}
