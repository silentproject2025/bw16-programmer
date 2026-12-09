#include "bw16.h"
#include "pins.h"
#include <LittleFS.h>

static const uint8_t ACK = 0x06, NAK = 0x15;
static const uint32_t BAUDS[] = {115200,128000,153600,230400,380400,460800,500000,921600,1000000,1382400,1444400,1500000};

/* ---------- Src ---------- */
bool Src::open() {
  pos = 0;
  if (mem) return true;
  File* f = new File(LittleFS.open(path, "r"));
  if (!*f) { delete f; return false; }
  len = f->size();
  fh = f;
  return true;
}
void Src::rewind() {
  pos = 0;
  if (fh) ((File*)fh)->seek(0);
}
size_t Src::read(uint8_t* dst, size_t n) {
  if (pos >= len) return 0;
  if (n > len - pos) n = len - pos;
  if (mem) memcpy_P(dst, mem + pos, n);
  else n = ((File*)fh)->read(dst, n);
  pos += n;
  return n;
}
void Src::close() {
  if (fh) { ((File*)fh)->close(); delete (File*)fh; fh = nullptr; }
}

/* ---------- low level ---------- */
void BW16::begin(Log log) {
  log_ = log;
  pinMode(dl_, INPUT);   // high-Z: PA7 juga LOG_TX BW16, jangan di-drive saat UART jalan
  pinMode(rst_, OUTPUT); digitalWrite(rst_, HIGH);
  s_.setRxBufferSize(4096);
  s_.begin(115200, SERIAL_8N1, rx_, tx_);
  cur_ = 115200;
}
void BW16::flushRx() { while (s_.available()) s_.read(); }

bool BW16::waitByte(uint8_t c, uint32_t to) {
  uint32_t t = millis();
  for (;;) {
    while (s_.available()) if ((uint8_t)s_.read() == c) return true;
    if (millis() - t > to) return false;
    delay(1);
  }
}
bool BW16::readN(uint8_t* b, size_t n, uint32_t to) {
  uint32_t t = millis();
  size_t got = 0;
  while (got < n) {
    if (s_.available()) { b[got++] = s_.read(); continue; }
    if (millis() - t > to) return false;
    delay(1);
  }
  return true;
}
bool BW16::cmd(const uint8_t* p, size_t n, uint8_t ack, uint32_t to) {
  flushRx();
  s_.write(p, n);
  s_.flush();
  return waitByte(ack, to);
}

/* ---------- reset / download mode (urutan sama dengan resetSeq di index.html) ---------- */
void BW16::enterDownload() {
  pinMode(dl_, OUTPUT);
  digitalWrite(dl_, HIGH);
  digitalWrite(rst_, LOW);  delay(T_RST_LOW);
  digitalWrite(dl_, LOW);
  digitalWrite(rst_, HIGH); delay(T_DL_HOLD);
  digitalWrite(dl_, HIGH);
  pinMode(dl_, INPUT);      // lepas PA7 supaya LOG_TX BW16 bebas kirim data
  delay(T_AFTER);
  flushRx();
}
void BW16::resetBoard() {
  pinMode(dl_, OUTPUT);
  digitalWrite(dl_, HIGH);  // PA7 HIGH saat reset = boot normal
  digitalWrite(rst_, LOW); delay(100);
  digitalWrite(rst_, HIGH); delay(50);
  pinMode(dl_, INPUT);      // lepas lagi
}

/* ---------- protokol AmebaD ---------- */
bool BW16::setBaud(uint32_t b) {
  if (cur_ == b) return true;
  uint8_t x = 0x0D;
  for (uint32_t e : BAUDS) { if (e >= b) { b = e; break; } x++; }
  uint8_t c[2] = {5, x};
  if (!cmd(c, 2, ACK, 2000)) { err = "set baud tidak di-ACK"; return false; }
  s_.end();
  s_.setRxBufferSize(4096);
  s_.begin(b, SERIAL_8N1, rx_, tx_);
  cur_ = b;
  delay(50);
  flushRx();
  return true;
}

bool BW16::rdReg(uint32_t a, uint8_t out[4]) {
  uint8_t c[5] = {0x31, (uint8_t)a, (uint8_t)(a >> 8), (uint8_t)(a >> 16), (uint8_t)(a >> 24)};
  flushRx();
  s_.write(c, 5); s_.flush();
  if (!waitByte(0x31, 1500)) return false;
  uint8_t d[5];
  if (!readN(d, 5, 500)) return false;
  if (d[4] != NAK) return false;
  memcpy(out, d, 4);
  return true;
}

bool BW16::xmd(Src& src, uint32_t off, Prog prog) {
  uint8_t one = 7;
  if (!cmd(&one, 1, ACK, 2000)) { err = "CMD_XMD tidak dijawab. Board belum di download mode?"; return false; }
  static uint8_t p[8 + 1024];
  uint8_t seq = 1;
  size_t pos = 0, total = src.len;
  src.rewind();
  while (pos < total) {
    size_t rem = total - pos;
    size_t ps = rem <= 128 ? 128 : 1024;
    size_t n = rem < ps ? rem : ps;
    p[0] = ps == 128 ? 1 : 2;
    p[1] = seq;
    p[2] = 255 - seq;
    p[3] = off; p[4] = off >> 8; p[5] = off >> 16; p[6] = off >> 24;
    memset(p + 7, 0xFF, ps);
    if (src.read(p + 7, n) != n) { err = "gagal baca data sumber"; return false; }
    uint32_t sum = 0;
    for (size_t i = 3; i < 7 + ps; i++) sum += p[i];
    p[7 + ps] = sum & 255;
    bool ok = false;
    for (int t = 0; t < 4 && !ok; t++) ok = cmd(p, 8 + ps, ACK, 3000);
    if (!ok) { err = "Paket XMODEM gagal di 0x" + String(off, HEX); return false; }
    seq++;
    off += ps;
    pos += n;
    if (prog) prog(n);
  }
  uint8_t eot = 4;
  if (!cmd(&eot, 1, ACK, 2000)) { err = "EOT tidak di-ACK"; return false; }
  return true;
}

bool BW16::floader(uint32_t baud, Src& loader) {
  if (!setBaud(baud)) { if (err.isEmpty()) err = "Set baud gagal"; return false; }
  uint8_t r[4];
  bool have = rdReg(0x82000, r) && r[0] == 33 && r[1] == 32 && r[2] == 8 && r[3] == 0;
  if (have) { if (log_) log_("Loader sudah ada di RAM."); return true; }
  if (log_) log_("Mengirim loader ke SRAM 0x82000...");
  if (!xmd(loader, 0x82000, nullptr)) return false;
  delay(300);
  flushRx();
  if (!setBaud(baud)) { err = "Set baud setelah loader gagal"; return false; }
  return true;
}

bool BW16::erase(uint32_t addr, size_t size, Prog prog) {
  uint32_t o0 = addr & 0xfff000;
  size_t n = (size + 4095) / 4096;
  if (log_) log_("Erase " + String((unsigned)n) + " sektor dari 0x" + String(o0, HEX));
  for (size_t i = 0; i < n; i++) {
    uint32_t o = o0 + i * 4096;
    uint8_t c[6] = {0x17, (uint8_t)o, (uint8_t)(o >> 8), (uint8_t)(o >> 16), 1, 0};
    if (!cmd(c, 6, ACK, 5000)) { err = "Erase gagal di 0x" + String(o, HEX); return false; }
    if (prog) prog(4096);
  }
  return true;
}

bool BW16::write(uint32_t addr, Src& src, Prog prog) {
  return xmd(src, ((addr & 0xffffff) | 0x08000000), prog);
}

bool BW16::verify(uint32_t addr, Src& src, Prog prog) {
  uint32_t off = addr & 0xffffff;
  size_t size = src.len, count = (size + 4095) / 4096;
  uint8_t c[6] = {0x20, (uint8_t)off, (uint8_t)(off >> 8), (uint8_t)(off >> 16), (uint8_t)count, (uint8_t)(count >> 8)};
  flushRx();
  s_.write(c, 6); s_.flush();
  src.rewind();
  static uint8_t d[1025], ref[1024];
  size_t pos = 0;
  for (size_t i = 0; i < count * 4; i++) {
    if (!waitByte(2, 3000)) { err = "Header blok baca tidak datang"; return false; }
    uint8_t h[2];
    if (!readN(h, 2, 1000) || h[0] != ((i + 1) & 255) || (uint8_t)(h[0] ^ 255) != h[1]) { err = "Header blok salah"; return false; }
    if (!readN(d, 1025, 3000)) { err = "Data blok tidak lengkap"; return false; }
    uint32_t s = 0;
    for (int k = 0; k < 1024; k++) s += d[k];
    if ((s & 255) != d[1024]) { uint8_t x = 0x18; s_.write(&x, 1); err = "Checksum blok salah di 0x" + String(off + pos, HEX); return false; }
    size_t left = size - pos;
    size_t m = left > 1024 ? 1024 : left;
    src.read(ref, m);
    if (memcmp(ref, d, m) != 0) {
      size_t k = 0; while (ref[k] == d[k]) k++;
      uint8_t x = 0x18; s_.write(&x, 1);
      err = "Verifikasi gagal di offset 0x" + String(addr + pos + k, HEX);
      return false;
    }
    if (left > 1024) { uint8_t a = ACK; s_.write(&a, 1); pos += 1024; if (prog) prog(1024); }
    else { uint8_t x = 0x18; s_.write(&x, 1); if (prog) prog(left); break; }
  }
  return true;
}
