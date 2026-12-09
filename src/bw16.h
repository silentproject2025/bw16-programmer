#pragma once
#include <Arduino.h>
#include <functional>

// Sumber data: dari memori (PROGMEM) atau dari file LittleFS.
struct Src {
  const uint8_t* mem = nullptr;
  String path;
  size_t len = 0;
  size_t pos = 0;
  void* fh = nullptr;
  bool open();
  void rewind();
  size_t read(uint8_t* dst, size_t n);
  void close();
};

class BW16 {
public:
  using Prog = std::function<void(size_t)>;
  using Log  = std::function<void(const String&)>;
  BW16(HardwareSerial& s, int rx, int tx, int rstPin, int dlPin) : s_(s), rx_(rx), tx_(tx), rst_(rstPin), dl_(dlPin) {}
  void begin(Log log);
  void enterDownload();                 // reset + PA7 LOW
  void resetBoard();                    // boot normal
  bool floader(uint32_t baud, Src& loader);
  bool erase(uint32_t addr, size_t size, Prog p);
  bool write(uint32_t addr, Src& src, Prog p);
  bool verify(uint32_t addr, Src& src, Prog p);
  bool setBaud(uint32_t b);
  bool setBaud115200() { return setBaud(115200); }
  String err;
private:
  HardwareSerial& s_;
  int rx_, tx_, rst_, dl_;
  uint32_t cur_ = 115200;
  Log log_;
  void flushRx();
  bool waitByte(uint8_t c, uint32_t to);
  bool readN(uint8_t* b, size_t n, uint32_t to);
  bool cmd(const uint8_t* p, size_t n, uint8_t ack, uint32_t to);
  bool rdReg(uint32_t a, uint8_t out[4]);
  bool xmd(Src& src, uint32_t off, Prog p);
};
