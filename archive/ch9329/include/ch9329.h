#pragma once
#include <Arduino.h>

// 极简 CH9329 驱动：只实现"发一个按键"和"晃一下鼠标"两条命令。
// 协议：0x57 0xAB | addr 0x00 | cmd | len | data... | sum(前面所有字节累加 mod 256)
class CH9329 {
public:
    void begin(HardwareSerial &serial, uint32_t baud);
    bool ping();                                   // 读版本/枚举状态
    void keyPress(uint8_t hidKeycode);             // 按一下再松开
    void keyPress(uint8_t mod, uint8_t hidKeycode);// 带修饰键
    void mouseJiggle(int8_t dx, int8_t dy);        // 相对鼠标移动

private:
    HardwareSerial *_serial = nullptr;
    uint32_t _baud = 9600;

    void sendFrame(uint8_t cmd, const uint8_t *data, uint8_t len);
    bool waitAck(uint8_t expectCmd, uint32_t timeoutMs);
    void drain();
};
