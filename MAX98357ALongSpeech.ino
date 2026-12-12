#include <WiFi.h>
#include <GoogleCloudTTS.h>

const char* WIFI_SSID     = "WIFI_SSID_GOES_HERE";
const char* WIFI_PASSWORD = "WIFI_PASSWORD_GOES_HERE";
const char* GCP_API_KEY   = "API_KEY_GOES_HERE";

GoogleCloudTTS tts(GCP_API_KEY);

void setup() {
  Serial.begin(115200);
  delay(500);

  WiFi.begin(WIFI_SSID, WIFI_PASSWORD);
  Serial.print("Connecting to WiFi");
  while (WiFi.status() != WL_CONNECTED) {
    delay(500);
    Serial.print(".");
  }
  Serial.println("\nConnected.");

  // 16000 Hz LINEAR16 is supported natively by MAX98357A and keeps buffers compact
  tts.setLanguage("en-US");
  tts.setVoice("en-US-Neural2-F");
  tts.setAudioEncoding(TTSAudioEncoding::LINEAR16);
  tts.setSampleRate(16000);
  tts.setSpeakingRate(1.0f);

  MAX98357APinConfig spkCfg;
  spkCfg.bclkPin = 6;
  spkCfg.lrcPin  = 5;
  spkCfg.dinPin  = 7;
  spkCfg.sdPin   = 17; // Tie SD to 3.3V or a GPIO if you want hardware mute control
  spkCfg.portNum = 1;

  if (!tts.beginSpeaker(spkCfg)) {
    Serial.printf("Speaker init failed: %s\n", tts.getLastError().c_str());
    while (true) delay(1000);
  }

  const char* paragraph =
      "Sentence chunking breaks longer messages into smaller pieces before calling the TTS API. "
      "Each chunk is synthesized, played directly over I2S to the MAX98357A amplifier, and freed right away. "
      "That keeps memory usage predictable even on ESP32 boards without PSRAM.";

  Serial.println("Speaking long text...");
  if (!tts.speakLongText(paragraph, 200)) {
    Serial.printf("Playback failed: %s\n", tts.getLastError().c_str());
  } else {
    Serial.println("Finished speaking.");
  }
}

void loop() {
}
