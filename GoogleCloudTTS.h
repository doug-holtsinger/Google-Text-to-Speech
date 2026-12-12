#ifndef GOOGLE_CLOUD_TTS_H
#define GOOGLE_CLOUD_TTS_H

#include <Arduino.h>
#include <WiFiClientSecure.h>
#include <HTTPClient.h>
#include <vector>

#include <ESP_I2S.h>

enum class TTSAudioEncoding {
  LINEAR16, // Uncompressed 16-bit signed little-endian PCM (includes 44-byte WAV header)
  MP3,
  OGG_OPUS
};

struct MAX98357APinConfig {
  int bclkPin = 6; // I2S bit clock (BCLK)
  int lrcPin  = 5; // I2S word select / frame clock (LRC / LRCLK)
  int dinPin  = 7; // I2S serial audio data out from ESP32 to MAX98357A DIN
  int sdPin   = 17; // Optional GPIO for SD_MODE shutdown/enable (-1 if tied high or floating)
  int portNum = 1;  // I2S peripheral index (0 or 1)
};

struct TTSConfig {
  String languageCode = "en-US";
  String voiceName = "en-US-Standard-D";
  TTSAudioEncoding audioEncoding = TTSAudioEncoding::LINEAR16;
  int sampleRateHertz = 16000; // MAX98357A supports 8k, 16k, 32k, 44.1k, 48k, 88.2k, 96k
  float speakingRate = 1.0f;   // 0.25 to 4.0
  float pitch = 0.0f;          // -20.0 to 20.0 semitones
};

class GoogleCloudTTS {
public:
  explicit GoogleCloudTTS(const char* apiKey);
  ~GoogleCloudTTS();

  // Voice & Audio Configuration
  void setLanguage(const String& languageCode);
  void setVoice(const String& voiceName);
  void setAudioEncoding(TTSAudioEncoding encoding);
  void setSampleRate(int sampleRateHertz);
  void setSpeakingRate(float rate);
  void setPitch(float pitch);

  // Direct I2S Speaker Output (MAX98357A)
  bool beginSpeaker(const MAX98357APinConfig& pinConfig);
  void endSpeaker();
  bool playBuffer(const uint8_t* audioBuffer, size_t length);

  // Synthesizes a single text string into a caller-freed buffer
  int synthesize(const String& text, uint8_t** outBuffer, size_t* outLength);
  void freeAudioBuffer(uint8_t* buffer);

  // Splits long text into sentences, synthesizes each chunk, and plays over I2S
  bool speakLongText(const String& longText, size_t maxChunkChars = 220);

  // Utility exposed for testing or custom pipelines
  std::vector<String> splitIntoSentences(const String& text, size_t maxChunkChars = 220) const;

  String getLastError() const;

private:
  String _apiKey;
  TTSConfig _config;
  String _lastError;

  bool _speakerInitialized = false;
  MAX98357APinConfig _speakerConfig;

#if defined(ESP_PLATFORM) && (ESP_IDF_VERSION >= ESP_IDF_VERSION_VAL(5, 0, 0))
  i2s_chan_handle_t _txHandle = nullptr;
#endif

  void* allocAudioMem(size_t bytes) const;
  String buildRequestPayload(const String& text) const;
  String escapeJsonString(const String& input) const;
  String encodingToString(TTSAudioEncoding encoding) const;
  int extractAndDecodeAudio(const String& jsonResponse, uint8_t** outBuffer, size_t* outLength);
};

#endif // GOOGLE_CLOUD_TTS_H
