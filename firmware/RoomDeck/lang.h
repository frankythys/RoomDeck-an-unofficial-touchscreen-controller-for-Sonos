// Screen texts. The English text is the key; every other language is a table in
// lang.cpp. A text without a translation is simply shown in English.
#pragma once

#include <Arduino.h>

enum class Language : uint8_t { English, Dutch };
static const int kLanguages = 2;

/// Chosen language; set once at startup.
void setLanguage(Language language);
Language language();
const char* languageName(Language language);

const char* tr(const char* english);
/// Translates and fills in the first %s.
String trf(const char* english, const String& value);
/// Singular or plural; %s in the plural becomes the number.
String trn(int count, const char* one, const char* many);
