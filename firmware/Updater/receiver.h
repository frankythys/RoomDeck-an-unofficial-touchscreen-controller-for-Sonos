// Receives a new version of RoomDeck from a computer.
// The whole file first goes to the working memory and is checked there; only then
// the old version is replaced.
#pragma once

#include <stddef.h>
#include <stdint.h>

#include <string>

namespace receiver {

constexpr const char* kName = "roomdeck";  // on the network: roomdeck.local

enum class Step { NoWifi, Connecting, Ready, Receiving, Writing, Done };

struct Status {
  Step step = Step::Connecting;
  int percent = 0;
  std::string code;     // six digits the computer has to send along
  std::string wifi;
  std::string address;
  std::string version;  // of the file that is coming in or is installed
  std::string error;    // why the previous attempt failed
};

Status status();
void begin();
/// Asks to start RoomDeck; if that fails, the reason is in Status::error.
void back();

/// Checks a file. Gives an empty text if it is good, otherwise the reason.
std::string check(const uint8_t* data, size_t n, std::string& version);

/// Handles one connection (socket).
void connection(int s);

}  // namespace receiver
