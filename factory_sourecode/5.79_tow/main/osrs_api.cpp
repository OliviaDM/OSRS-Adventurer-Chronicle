#include "osrs_api.h"

#include <ArduinoJson.h>
#include <HTTPClient.h>
#include <WiFi.h>
#include <WiFiClientSecure.h>

namespace {
const char *kHiscoresUrl = "https://secure.runescape.com/m=hiscore_oldschool/index_lite.json?player=";
const char *kWiseOldManUrl = "https://api.wiseoldman.net/v2/players/";
const uint32_t kHttpTimeoutMs = 15000;

String urlEncode(const char *value) {
  String result;
  const char *hex = "0123456789ABCDEF";
  while (*value != '\0') {
    const unsigned char c = static_cast<unsigned char>(*value++);
    if ((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') ||
        (c >= '0' && c <= '9') || c == '-' || c == '_' || c == '.' || c == '~') {
      result += static_cast<char>(c);
    } else {
      result += '%';
      result += hex[(c >> 4) & 0x0F];
      result += hex[c & 0x0F];
    }
  }
  return result;
}

bool getJson(const String &url, JsonDocument &document) {
  WiFiClientSecure client;
  // Certificate pinning/root CA storage will be added before production use.
  client.setInsecure();

  HTTPClient http;
  http.setConnectTimeout(kHttpTimeoutMs);
  http.setTimeout(kHttpTimeoutMs);
  if (!http.begin(client, url)) {
    Serial.println("OSRS API: HTTP begin failed");
    return false;
  }
  http.addHeader("User-Agent", "OSRS-Adventurer-Chronicle/0.1");

  const int status = http.GET();
  if (status != HTTP_CODE_OK) {
    Serial.printf("OSRS API: HTTP status %d (%s)\n",
                  status, http.errorToString(status).c_str());
    http.end();
    return false;
  }

  // Read the complete response before parsing. This is more reliable with
  // the ESP32 HTTPClient stream, especially when the server uses chunked HTTPS.
  const String payload = http.getString();
  http.end();
  if (payload.length() == 0) {
    Serial.println("OSRS API: empty HTTP response");
    return false;
  }

  const DeserializationError error = deserializeJson(document, payload);
  if (error) {
    Serial.printf("OSRS API: JSON parse failed: %s\n", error.c_str());
    return false;
  }
  return true;
}

void parseHiscores(JsonDocument &document, OsrsPlayerStats &stats) {
  JsonArray skills = document["skills"].as<JsonArray>();
  for (JsonObject skill : skills) {
    const char *name = skill["name"] | "";
    const int level = skill["level"] | 0;
    const long xp = skill["xp"] | 0L;
    const long rank = skill["rank"] | -1L;
    if (strcmp(name, "Overall") == 0) {
      stats.overallLevel = level;
      stats.overallXp = xp;
      stats.overallRank = rank;
    } else if (strcmp(name, "Attack") == 0) {
      stats.attackLevel = level;
      stats.attackXp = xp;
    } else if (strcmp(name, "Defence") == 0) {
      stats.defenceLevel = level;
      stats.defenceXp = xp;
    } else if (strcmp(name, "Strength") == 0) {
      stats.strengthLevel = level;
      stats.strengthXp = xp;
    } else if (strcmp(name, "Ranged") == 0) {
      stats.rangedLevel = level;
      stats.rangedXp = xp;
    } else if (strcmp(name, "Magic") == 0) {
      stats.magicLevel = level;
      stats.magicXp = xp;
    }
  }
  stats.hiscoresOk = true;
}

void parseWiseOldMan(JsonDocument &document, OsrsPlayerStats &stats) {
  stats.combatLevel = document["combatLevel"] | 0;
  stats.ehp = document["ehp"] | 0.0f;
  stats.ehb = document["ehb"] | 0.0f;
  stats.wiseOldManOk = true;
}
}  // namespace

void osrsApiReset(OsrsPlayerStats &stats) {
  memset(&stats, 0, sizeof(stats));
  stats.overallRank = -1;
}

bool osrsFetchDashboard(const char *playerName, OsrsPlayerStats &stats) {
  osrsApiReset(stats);
  strncpy(stats.playerName, playerName, sizeof(stats.playerName) - 1);
  stats.playerName[sizeof(stats.playerName) - 1] = '\0';

  if (WiFi.status() != WL_CONNECTED) {
    Serial.println("OSRS API: Wi-Fi is not connected");
    return false;
  }

  const String encodedPlayer = urlEncode(playerName);
  DynamicJsonDocument hiscoresDocument(16384);
  DynamicJsonDocument wiseOldManDocument(24576);

  const bool hiscoresOk = getJson(String(kHiscoresUrl) + encodedPlayer, hiscoresDocument);
  if (hiscoresOk) {
    parseHiscores(hiscoresDocument, stats);
  }

  const bool wiseOldManOk = getJson(String(kWiseOldManUrl) + encodedPlayer, wiseOldManDocument);
  if (wiseOldManOk) {
    parseWiseOldMan(wiseOldManDocument, stats);
  }

  stats.fetchedAt = millis();
  return hiscoresOk || wiseOldManOk;
}
