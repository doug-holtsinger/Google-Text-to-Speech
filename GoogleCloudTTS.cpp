#include "GoogleCloudTTS.h"
#include "mbedtls/base64.h"

static const char* TTS_ENDPOINT = "https://texttospeech.googleapis.com/v1/text:synthesize?key=";
static const size_t WAV_HEADER_SIZE = 44;

GoogleCloudTTS::GoogleCloudTTS(const char* apiKey) : _apiKey(apiKey) {}

GoogleCloudTTS::~GoogleCloudTTS() {
  endSpeaker();
}

void GoogleCloudTTS::setLanguage(const String& languageCode) {
  _config.languageCode = languageCode;
}

void GoogleCloudTTS::setVoice(const String& voiceName) {
  _config.voiceName = voiceName;
}

void GoogleCloudTTS::setAudioEncoding(TTSAudioEncoding encoding) {
  _config.audioEncoding = encoding;
}

void GoogleCloudTTS::setSampleRate(int sampleRateHertz) {
  _config.sampleRateHertz = sampleRateHertz;
}

void GoogleCloudTTS::setSpeakingRate(float rate) {
  _config.speakingRate = constrain(rate, 0.25f, 4.0f);
}

void GoogleCloudTTS::setPitch(float pitch) {
  _config.pitch = constrain(pitch, -20.0f, 20.0f);
}

String GoogleCloudTTS::getLastError() const {
  return _lastError;
}

void* GoogleCloudTTS::allocAudioMem(size_t bytes) const {
  if (psramFound()) {
    void* p = ps_malloc(bytes);
    if (p != nullptr) return p;
  }
  return malloc(bytes);
}

void GoogleCloudTTS::freeAudioBuffer(uint8_t* buffer) {
  if (buffer != nullptr) {
    free(buffer);
  }
}

bool GoogleCloudTTS::beginSpeaker(const MAX98357APinConfig& pinConfig) {
  endSpeaker();
  _speakerConfig = pinConfig;
  _lastError = "";

  if (_speakerConfig.sdPin >= 0) {
    pinMode(_speakerConfig.sdPin, OUTPUT);
    digitalWrite(_speakerConfig.sdPin, HIGH);
  }

#if defined(ESP_PLATFORM) && (ESP_IDF_VERSION >= ESP_IDF_VERSION_VAL(5, 0, 0))
  i2s_chan_config_t chanCfg = I2S_CHANNEL_DEFAULT_CONFIG(
      (i2s_port_t)_speakerConfig.portNum, I2S_ROLE_MASTER);
  chanCfg.dma_desc_num = 6;
  chanCfg.dma_frame_num = 256;

  esp_err_t err = i2s_new_channel(&chanCfg, &_txHandle, nullptr);
  if (err != ESP_OK) {
    _lastError = "i2s_new_channel failed: " + String(esp_err_to_name(err));
    return false;
  }

  i2s_std_config_t txCfg = {
      .clk_cfg = I2S_STD_CLK_DEFAULT_CONFIG((uint32_t)_config.sampleRateHertz),
      .slot_cfg = I2S_STD_PHILIPS_SLOT_DEFAULT_CONFIG(
          I2S_DATA_BIT_WIDTH_16BIT, I2S_SLOT_MODE_MONO),
      .gpio_cfg = {
          .mclk = I2S_GPIO_UNUSED,
          .bclk = (gpio_num_t)_speakerConfig.bclkPin,
          .ws = (gpio_num_t)_speakerConfig.lrcPin,
          .dout = (gpio_num_t)_speakerConfig.dinPin,
          .din = I2S_GPIO_UNUSED,
          .invert_flags = {
              .mclk_inv = false,
              .bclk_inv = false,
              .ws_inv = false,
          },
      },
  };
  txCfg.slot_cfg.slot_mask = I2S_STD_SLOT_LEFT;

  err = i2s_channel_init_std_mode(_txHandle, &txCfg);
  if (err != ESP_OK) {
    _lastError = "i2s_channel_init_std_mode failed: " + String(esp_err_to_name(err));
    i2s_del_channel(_txHandle);
    _txHandle = nullptr;
    return false;
  }

  err = i2s_channel_enable(_txHandle);
  if (err != ESP_OK) {
    _lastError = "i2s_channel_enable failed: " + String(esp_err_to_name(err));
    i2s_del_channel(_txHandle);
    _txHandle = nullptr;
    return false;
  }

  _speakerInitialized = true;
  return true;
#else
  _lastError = "I2S TX requires ESP-IDF 5.x (ESP32 Arduino core 3.x)";
  return false;
#endif
}

void GoogleCloudTTS::endSpeaker() {
#if defined(ESP_PLATFORM) && (ESP_IDF_VERSION >= ESP_IDF_VERSION_VAL(5, 0, 0))
  if (_txHandle != nullptr) {
    i2s_channel_disable(_txHandle);
    i2s_del_channel(_txHandle);
    _txHandle = nullptr;
  }
#endif
  if (_speakerInitialized && _speakerConfig.sdPin >= 0) {
    digitalWrite(_speakerConfig.sdPin, LOW);
  }
  _speakerInitialized = false;
}

bool GoogleCloudTTS::playBuffer(const uint8_t* audioBuffer, size_t length) {
#if defined(ESP_PLATFORM) && (ESP_IDF_VERSION >= ESP_IDF_VERSION_VAL(5, 0, 0))
  if (!_speakerInitialized || _txHandle == nullptr) {
    _lastError = "Speaker not initialized; call beginSpeaker() first";
    return false;
  }
  if (_config.audioEncoding != TTSAudioEncoding::LINEAR16) {
    _lastError = "Direct I2S playback requires TTSAudioEncoding::LINEAR16";
    return false;
  }
  if (audioBuffer == nullptr || length <= WAV_HEADER_SIZE) {
    _lastError = "Audio buffer is empty or missing PCM payload";
    return false;
  }

  // Skip the 44-byte RIFF/WAV header returned by Google Cloud LINEAR16
  const uint8_t* pcm = audioBuffer + WAV_HEADER_SIZE;
  size_t pcmLen = length - WAV_HEADER_SIZE;

  size_t offset = 0;
  while (offset < pcmLen) {
    size_t chunk = min((size_t)1024, pcmLen - offset);
    size_t written = 0;
    esp_err_t err = i2s_channel_write(
        _txHandle, pcm + offset, chunk, &written, pdMS_TO_TICKS(1000));
    if (err != ESP_OK || written == 0) {
      _lastError = "i2s_channel_write failed: " + String(esp_err_to_name(err));
      return false;
    }
    offset += written;
  }
  return true;
#else
  (void)audioBuffer;
  (void)length;
  _lastError = "I2S TX requires ESP-IDF 5.x";
  return false;
#endif
}

std::vector<String> GoogleCloudTTS::splitIntoSentences(const String& text, size_t maxChunkChars) const {
  std::vector<String> chunks;
  if (maxChunkChars < 20) maxChunkChars = 20;

  String current;
  current.reserve(maxChunkChars);

  for (size_t i = 0; i < text.length(); i++) {
    char c = text[i];
    if (c == '\r' || c == '\n') {
      c = ' ';
    }

    if (current.length() == 0 && c == ' ') {
      continue; // Trim leading whitespace
    }

    current += c;

    bool isSentenceEnd = (c == '.' || c == '!' || c == '?');
    // Avoid splitting inside decimal numbers like "3.14"
    if (c == '.' && (i + 1) < text.length() && isDigit(text[i + 1])) {
      isSentenceEnd = false;
    }

    if (isSentenceEnd || current.length() >= maxChunkChars) {
      if (!isSentenceEnd && current.length() >= maxChunkChars) {
        // Backtrack to last space so we don't split mid-word
        int lastSpace = current.lastIndexOf(' ');
        if (lastSpace > 10) {
          String remainder = current.substring(lastSpace + 1);
          current = current.substring(0, lastSpace);
          current.trim();
          if (current.length() > 0) chunks.push_back(current);
          current = remainder;
          current.trim();
          continue;
        }
      }
      current.trim();
      if (current.length() > 0) {
        chunks.push_back(current);
      }
      current = "";
    }
  }

  current.trim();
  if (current.length() > 0) {
    chunks.push_back(current);
  }

  return chunks;
}

bool GoogleCloudTTS::speakLongText(const String& longText, size_t maxChunkChars) {
  if (!_speakerInitialized) {
    _lastError = "Speaker not initialized; call beginSpeaker() first";
    return false;
  }

  std::vector<String> chunks = splitIntoSentences(longText, maxChunkChars);
  for (size_t i = 0; i < chunks.size(); i++) {
    uint8_t* buf = nullptr;
    size_t len = 0;
    int status = synthesize(chunks[i], &buf, &len);
    if (status != 200 || buf == nullptr) {
      freeAudioBuffer(buf);
      return false;
    }

    bool played = playBuffer(buf, len);
    freeAudioBuffer(buf); // Free immediately after playback finishes
    if (!played) {
      return false;
    }
  }
  return true;
}

int GoogleCloudTTS::synthesize(const String& text, uint8_t** outBuffer, size_t* outLength) {
  *outBuffer = nullptr;
  *outLength = 0;
  _lastError = "";

  if (_apiKey.isEmpty()) {
    _lastError = "API key is empty";
    return -1;
  }

  WiFiClientSecure client;
  client.setInsecure();

  HTTPClient http;
  String url = String(TTS_ENDPOINT) + _apiKey;

  if (!http.begin(client, url)) {
    _lastError = "Failed to initialize HTTPS connection";
    return -2;
  }

  http.addHeader("Content-Type", "application/json");
  http.setTimeout(15000);

  String payload = buildRequestPayload(text);
  int httpCode = http.POST(payload);

  if (httpCode != HTTP_CODE_OK) {
    String errBody = http.getString();
    _lastError = "HTTP " + String(httpCode) + ": " + errBody;
    http.end();
    return httpCode;
  }

  String response = http.getString();
  http.end();

  if (extractAndDecodeAudio(response, outBuffer, outLength) != 0) {
    return -3;
  }

  return HTTP_CODE_OK;
}

String GoogleCloudTTS::buildRequestPayload(const String& text) const {
  String json = "{";
  json += "\"input\":{\"text\":\"" + escapeJsonString(text) + "\"},";
  json += "\"voice\":{";
  json += "\"languageCode\":\"" + _config.languageCode + "\",";
  json += "\"name\":\"" + _config.voiceName + "\"";
  json += "},";
  json += "\"audioConfig\":{";
  json += "\"audioEncoding\":\"" + encodingToString(_config.audioEncoding) + "\",";
  json += "\"sampleRateHertz\":" + String(_config.sampleRateHertz) + ",";
  json += "\"speakingRate\":" + String(_config.speakingRate, 2) + ",";
  json += "\"pitch\":" + String(_config.pitch, 2);
  json += "}}";
  return json;
}

String GoogleCloudTTS::escapeJsonString(const String& input) const {
  String escaped;
  escaped.reserve(input.length() + 16);
  for (size_t i = 0; i < input.length(); i++) {
    char c = input[i];
    switch (c) {
      case '\"': escaped += "\\\""; break;
      case '\\': escaped += "\\\\"; break;
      case '\b': escaped += "\\b";  break;
      case '\f': escaped += "\\f";  break;
      case '\n': escaped += "\\n";  break;
      case '\r': escaped += "\\r";  break;
      case '\t': escaped += "\\t";  break;
      default:   escaped += c;      break;
    }
  }
  return escaped;
}

String GoogleCloudTTS::encodingToString(TTSAudioEncoding encoding) const {
  switch (encoding) {
    case TTSAudioEncoding::LINEAR16: return "LINEAR16";
    case TTSAudioEncoding::MP3:      return "MP3";
    case TTSAudioEncoding::OGG_OPUS: return "OGG_OPUS";
    default:                         return "LINEAR16";
  }
}

int GoogleCloudTTS::extractAndDecodeAudio(const String& jsonResponse, uint8_t** outBuffer, size_t* outLength) {
  const String key = "\"audioContent\":";
  int keyIndex = jsonResponse.indexOf(key);
  if (keyIndex < 0) {
    _lastError = "audioContent field missing in response";
    return -1;
  }

  int startQuote = jsonResponse.indexOf('\"', keyIndex + key.length());
  int endQuote = jsonResponse.indexOf('\"', startQuote + 1);
  if (startQuote < 0 || endQuote < 0) {
    _lastError = "Malformed audioContent string in JSON";
    return -2;
  }

  const char* b64Start = jsonResponse.c_str() + startQuote + 1;
  size_t b64Len = endQuote - (startQuote + 1);

  size_t decodedMaxLen = 0;
  mbedtls_base64_decode(nullptr, 0, &decodedMaxLen, (const unsigned char*)b64Start, b64Len);

  if (decodedMaxLen == 0) {
    _lastError = "Base64 decoded length is zero";
    return -3;
  }

  uint8_t* buffer = (uint8_t*)allocAudioMem(decodedMaxLen);
  if (buffer == nullptr) {
    _lastError = "Out of memory allocating " + String(decodedMaxLen) + " bytes";
    return -4;
  }

  size_t actualLen = 0;
  int ret = mbedtls_base64_decode(buffer, decodedMaxLen, &actualLen, (const unsigned char*)b64Start, b64Len);
  if (ret != 0) {
    free(buffer);
    _lastError = "mbedtls_base64_decode failed with code " + String(ret);
    return -5;
  }

  *outBuffer = buffer;
  *outLength = actualLen;
  return 0;
}
