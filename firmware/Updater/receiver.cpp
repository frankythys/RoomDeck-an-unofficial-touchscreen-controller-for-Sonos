#include "receiver.h"

#include <ctype.h>
#include <errno.h>
#include <netinet/in.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/socket.h>
#include <sys/time.h>
#include <unistd.h>

#include <atomic>
#include <mutex>

#include "board.h"

using board::say;

namespace receiver {

static const int kPort = 80;
static const size_t kSmallest = 100 * 1024;  // RoomDeck is never this small: then it is another file
static const int kWaitSec = 15;              // the computer may be silent this long
static const int kMisses = 5;                // after this many wrong codes there is a new one

static std::mutex g_mutex;
static Status g_status;
static std::atomic<bool> g_back{false};
static int g_misses = 0;

Status status() {
  std::lock_guard<std::mutex> lock(g_mutex);
  return g_status;
}

static void set(Step step, int percent = 0) {
  std::lock_guard<std::mutex> lock(g_mutex);
  g_status.step = step;
  g_status.percent = percent;
}

static void setError(const std::string& error) {
  std::lock_guard<std::mutex> lock(g_mutex);
  g_status.error = error;
}

static void newCode() {
  char code[8];
  snprintf(code, sizeof(code), "%06u", (unsigned)(board::randomNumber() % 1000000));
  std::lock_guard<std::mutex> lock(g_mutex);
  g_status.code = code;
  g_misses = 0;
}

void back() { g_back = true; }

// ---- Checking the file ----

std::string check(const uint8_t* d, size_t n, std::string& version) {
  if (n < kSmallest || d[0] != 0xE9) return say("This is not firmware for wifi", "Dit is geen firmware voor wifi");
  if ((d[12] | (d[13] << 8)) != 9) return say("This is firmware for another board", "Dit is firmware voor een ander bord");
  // At the end is a checksum of all the rest.
  uint8_t sum[32];
  if (d[23] != 1 || !board::sha256(d, n - 32, sum) || memcmp(sum, d + n - 32, 32) != 0)
    return say("The file is damaged", "Het bestand is beschadigd");
  // RoomDeck carries this mark with its version behind it.
  static const char mark[] = "ROOMDECK-FIRMWARE:";
  const size_t length = sizeof(mark) - 1;
  const uint8_t* end = d + n - 32;
  for (const uint8_t* p = d; p + length < end; p++) {
    p = (const uint8_t*)memchr(p, mark[0], end - p - length);
    if (p == nullptr) break;
    if (memcmp(p, mark, length) != 0) continue;
    for (p += length; p < end && version.size() < 12 && (isalnum(*p) || *p == '.' || *p == '_'); p++) version += (char)*p;
    if (!version.empty()) return "";  // without a version it is this updater itself
  }
  return say("This is not RoomDeck", "Dit is niet RoomDeck");
}

// ---- Connection with the computer ----

static void answer(int s, int code, const std::string& text) {
  char head[160];
  snprintf(head, sizeof(head), "HTTP/1.1 %d %s\r\nContent-Type: text/plain; charset=utf-8\r\nContent-Length: %u\r\nConnection: close\r\n\r\n",
           code, code == 200 ? "OK" : "Error", (unsigned)text.size() + 2);
  std::string all = head + text + "\r\n";
  send(s, all.data(), all.size(), 0);
  shutdown(s, SHUT_WR);
  // Read away what the computer was still sending, or it does not see our answer.
  char rest[512];
  for (int i = 0; i < 400 && recv(s, rest, sizeof(rest), 0) > 0; i++) {
  }
}

/// Value of a header line, or empty.
static std::string field(const std::string& head, const char* name) {
  size_t length = strlen(name);
  for (size_t at = head.find("\r\n"); at != std::string::npos; at = head.find("\r\n", at)) {
    at += 2;
    if (strncasecmp(head.c_str() + at, name, length) != 0 || head[at + length] != ':') continue;
    size_t from = at + length + 1, to = head.find("\r\n", at);
    while (from < to && head[from] == ' ') from++;
    while (to > from && head[to - 1] == ' ') to--;
    return head.substr(from, to - from);
  }
  return "";
}

static void failed(int s, int code, const std::string& error) {
  setError(error);
  set(Step::Ready);
  answer(s, code, std::string(say("FAILED: ", "MISLUKT: ")) + error);
}

static void receive(int s, const std::string& head, const char* begin, size_t have) {
  if (field(head, "X-Code") != status().code) {
    if (++g_misses >= kMisses) newCode();
    return answer(s, 403, say("FAILED: the code is wrong. Look at the screen.", "MISLUKT: de code klopt niet. Kijk op het scherm."));
  }
  size_t n = strtoul(field(head, "Content-Length").c_str(), nullptr, 10);
  if (n < kSmallest || have > n) return failed(s, 400, say("This is not firmware for wifi", "Dit is geen firmware voor wifi"));
  if (n > board::capacity()) return failed(s, 413, say("The file is too large for the board", "Het bestand is te groot voor het bord"));
  uint8_t* data = board::allocate(n);
  if (data == nullptr) return failed(s, 500, say("Not enough memory", "Te weinig geheugen"));

  setError("");
  set(Step::Receiving);
  if (strcasecmp(field(head, "Expect").c_str(), "100-continue") == 0) send(s, "HTTP/1.1 100 Continue\r\n\r\n", 25, 0);
  memcpy(data, begin, have);
  while (have < n) {
    int r = recv(s, data + have, n - have < 16384 ? n - have : 16384, 0);
    if (r <= 0) break;
    have += r;
    set(Step::Receiving, (int)((uint64_t)have * 100 / n));
  }
  std::string version;
  std::string error = have < n ? say("The connection was lost", "De verbinding viel weg") : check(data, n, version);
  if (!error.empty()) {
    board::release(data);
    return failed(s, 400, error);
  }

  {
    std::lock_guard<std::mutex> lock(g_mutex);
    g_status.version = version;
  }
  set(Step::Writing);
  bool ok = board::writeBegin();
  for (size_t at = 0; ok && at < n; at += 16384) {
    ok = board::write(data + at, n - at < 16384 ? n - at : 16384);
    set(Step::Writing, (int)((uint64_t)at * 100 / n));
  }
  ok = ok && board::writeEnd();
  board::release(data);
  if (!ok) return failed(s, 500, say("Saving failed. Send the file again", "Opslaan lukte niet. Stuur het bestand opnieuw"));
  set(Step::Done, 100);
  answer(s, 200, std::string(say("DONE: the board now restarts with version ", "GELUKT: het bord start nu opnieuw met versie ")) + version);
}

void connection(int s) {
  timeval slow = {kWaitSec, 0}, quick = {5, 0};
  setsockopt(s, SOL_SOCKET, SO_RCVTIMEO, &quick, sizeof(quick));
  setsockopt(s, SOL_SOCKET, SO_SNDTIMEO, &slow, sizeof(slow));
  std::string in;
  size_t end;
  char block[1024];
  while ((end = in.find("\r\n\r\n")) == std::string::npos) {
    int r = in.size() > 4096 ? 0 : recv(s, block, sizeof(block), 0);
    if (r <= 0) {
      close(s);
      return;
    }
    in.append(block, r);
  }
  std::string head = in.substr(0, end + 2);
  if (head.compare(0, 13, "POST /update ") == 0) {
    setsockopt(s, SOL_SOCKET, SO_RCVTIMEO, &slow, sizeof(slow));
    receive(s, head, in.data() + end + 4, in.size() - end - 4);
  } else {
    answer(s, 404, say("Use upload_wifi.bat to send a new version.", "Gebruik upload_wifi.bat om een nieuwe versie te sturen."));
  }
  close(s);
}

// ---- Task on core 0 ----

static int openServer() {
  int s = socket(AF_INET, SOCK_STREAM, 0);
  if (s < 0) return -1;
  int on = 1;
  setsockopt(s, SOL_SOCKET, SO_REUSEADDR, &on, sizeof(on));
  sockaddr_in address = {};
  address.sin_family = AF_INET;
  address.sin_port = htons(kPort);
  address.sin_addr.s_addr = htonl(INADDR_ANY);
  if (bind(s, (sockaddr*)&address, sizeof(address)) != 0 || listen(s, 2) != 0) {
    close(s);
    return -1;
  }
  timeval moment = {0, 300000};  // accept() returns this often, so we can look at the wifi
  setsockopt(s, SOL_SOCKET, SO_RCVTIMEO, &moment, sizeof(moment));
  return s;
}

static void task(void*) {
  bool known = board::wifiStart();
  {
    std::lock_guard<std::mutex> lock(g_mutex);
    g_status.wifi = board::wifiName();
    g_status.step = known ? Step::Connecting : Step::NoWifi;
  }
  int server = -1, turns = 0;
  while (true) {
    if (g_back.exchange(false) && !board::startRoomDeck())
      setError(say("There is no complete version on the board", "Er staat geen volledige versie op het bord"));
    if (!known) {
      board::wait(200);
      continue;
    }
    if (!board::wifiConnected()) {
      set(Step::Connecting);
      if (++turns % 75 == 0) board::wifiRetry();  // every 15 s
      board::wait(200);
      continue;
    }
    turns = 0;
    if (server < 0 && (server = openServer()) < 0) {
      board::wait(1000);
      continue;
    }
    {
      std::lock_guard<std::mutex> lock(g_mutex);
      g_status.address = board::wifiAddress();
      g_status.step = Step::Ready;
    }
    int s = accept(server, nullptr, nullptr);
    if (s < 0) continue;
    connection(s);
    if (status().step == Step::Done) {
      board::wait(1500);
      board::startRoomDeck();
    }
  }
}

}  // namespace receiver

#ifdef ESP_PLATFORM
#include <freertos/FreeRTOS.h>
#include <freertos/task.h>
void receiver::begin() {
  newCode();
  xTaskCreatePinnedToCore(task, "receiver", 10240, nullptr, 1, nullptr, 0);
}
#else  // simulator on a computer
#include <thread>
void receiver::begin() {
  newCode();
  std::thread(task, nullptr).detach();
}
#endif
