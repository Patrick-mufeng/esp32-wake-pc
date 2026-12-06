#include "ch9329.h"

namespace {
constexpr uint8_t HEAD1 = 0x57;
constexpr uint8_t HEAD2 = 0xAB;
constexpr uint8_t ADDR  = 0x00;

constexpr uint8_t CMD_GET_INFO        = 0x01;
constexpr uint8_t CMD_SEND_KB_GENERAL = 0x02;
constexpr uint8_t CMD_SEND_MS_REL     = 0x05;
} // namespace

void CH9329::begin(HardwareSerial &serial, uint32_t baud) {
    _serial = &serial;
    _baud   = baud;
}

void CH9329::drain() {
    if (!_serial) return;
    while (_serial->available()) _serial->read();
}

void CH9329::sendFrame(uint8_t cmd, const uint8_t *data, uint8_t len) {
    if (!_serial) return;

    uint8_t buf[16];
    uint8_t n = 0;
    buf[n++] = HEAD1;
    buf[n++] = HEAD2;
    buf[n++] = ADDR;
    buf[n++] = cmd;
    buf[n++] = len;

    uint8_t sum = 0;
    sum += HEAD1; sum += HEAD2; sum += ADDR; sum += cmd; sum += len;

    for (uint8_t i = 0; i < len; i++) {
        buf[n++] = data[i];
        sum += data[i];
    }
    buf[n++] = sum;

    _serial->write(buf, n);
    _serial->flush();
}

// CH9329 的应答：57 AB 00 (cmd|0x80) 01 status sum
bool CH9329::waitAck(uint8_t expectCmd, uint32_t timeoutMs) {
    if (!_serial) return false;

    uint8_t frame[8];
    uint8_t idx = 0;
    const uint32_t start = millis();

    while (millis() - start < timeoutMs) {
        while (_serial->available()) {
            uint8_t b = (uint8_t)_serial->read();
            if (idx < sizeof(frame)) frame[idx] = b;
            idx++;

            if (idx >= 6) {
                if (frame[0] == HEAD1 && frame[1] == HEAD2 &&
                    frame[3] == (uint8_t)(expectCmd | 0x80)) {
                    return frame[5] == 0x00;
                }
                // 不同步，丢掉首字节重来
                memmove(frame, frame + 1, 5);
                idx = 5;
            }
        }
    }
    return false;
}

bool CH9329::ping() {
    sendFrame(CMD_GET_INFO, nullptr, 0);
    return waitAck(CMD_GET_INFO, 300);
}

void CH9329::keyPress(uint8_t hidKeycode) {
    keyPress(0x00, hidKeycode);
}

void CH9329::keyPress(uint8_t mod, uint8_t hidKeycode) {
    // 8 字节：修饰键 + 保留 0x00 + 6 个键值
    uint8_t down[8] = {mod, 0x00, hidKeycode, 0x00, 0x00, 0x00, 0x00, 0x00};
    uint8_t up[8]   = {0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00};

    sendFrame(CMD_SEND_KB_GENERAL, down, 8);
    waitAck(CMD_SEND_KB_GENERAL, 200);

    delay(60);   // 按住一会儿，确保主机识别到

    sendFrame(CMD_SEND_KB_GENERAL, up, 8);
    waitAck(CMD_SEND_KB_GENERAL, 200);
}

void CH9329::mouseJiggle(int8_t dx, int8_t dy) {
    uint8_t data[5] = {0x01, 0x00, (uint8_t)dx, (uint8_t)dy, 0x00};
    sendFrame(CMD_SEND_MS_REL, data, 5);
    waitAck(CMD_SEND_MS_REL, 200);
}
