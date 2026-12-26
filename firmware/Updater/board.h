// Everything that touches the memory and the wifi of the board itself.
#pragma once

#include <stddef.h>
#include <stdint.h>

#include <string>

namespace board {

/// Reads why the updater runs. Call this first.
void begin();
/// Why RoomDeck did not start; empty if the user asked for the update.
const std::string& reason();
/// Picks the language chosen in RoomDeck.
const char* say(const char* english, const char* dutch);

/// Connects to the wifi chosen in RoomDeck. False = none known.
bool wifiStart();
bool wifiConnected();
void wifiRetry();
std::string wifiName();
std::string wifiAddress();

uint32_t randomNumber();
void wait(uint32_t ms);
/// Large block of memory for the whole file; nullptr if there is too little.
uint8_t* allocate(size_t bytes);
void release(uint8_t* block);
bool sha256(const uint8_t* data, size_t n, uint8_t out[32]);

/// Room for the RoomDeck program, in bytes.
size_t capacity();
/// From writeBegin until writeEnd the board always starts in this program.
bool writeBegin();
bool write(const uint8_t* data, size_t n);
bool writeEnd();

/// Starts RoomDeck. Only returns (false) if there is no complete version on the board.
bool startRoomDeck();

}  // namespace board
