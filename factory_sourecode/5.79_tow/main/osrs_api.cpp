#include "osrs_api.h"

#include <ArduinoJson.h>
#include <HTTPClient.h>
#include <math.h>
#include <WiFi.h>
#include <WiFiClientSecure.h>
#include <stdlib.h>
#include <time.h>

namespace {
const char *kHiscoresUrl = "https://secure.runescape.com/m=hiscore_oldschool/index_lite.json?player=";
const char *kWiseOldManUrl = "https://api.wiseoldman.net/v2/players/";
const char *kDropTrackerUrl = "https://api.droptracker.io/v2/players/";
const char *kWikiApiUrl = "https://oldschool.runescape.wiki/api.php?action=parse&prop=wikitext&format=json&page=";
const char *kWikiStatusUrl = "https://oldschool.runescape.wiki/api.php?action=query&meta=siteinfo&format=json";
const char *kYoutubeChannelsUrl = "https://www.googleapis.com/youtube/v3/channels?part=contentDetails&forHandle=";
const char *kYoutubePlaylistItemsUrl = "https://www.googleapis.com/youtube/v3/playlistItems?part=snippet&maxResults=1&playlistId=";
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

const char *skipExpressionSpaces(const char *cursor) {
  while (*cursor == ' ' || *cursor == '\t' || *cursor == '\r' || *cursor == '\n') cursor++;
  return cursor;
}

bool parseExpression(const char *&cursor, double &value);

bool parseExpressionFactor(const char *&cursor, double &value) {
  cursor = skipExpressionSpaces(cursor);
  if (*cursor == '+' || *cursor == '-') {
    const char sign = *cursor++;
    if (!parseExpressionFactor(cursor, value)) return false;
    if (sign == '-') value = -value;
    return true;
  }
  if (*cursor == '(') {
    cursor++;
    if (!parseExpression(cursor, value)) return false;
    cursor = skipExpressionSpaces(cursor);
    if (*cursor != ')') return false;
    cursor++;
    return true;
  }
  char *end = nullptr;
  value = strtod(cursor, &end);
  if (end == cursor) return false;
  cursor = end;
  return true;
}

bool parseExpressionTerm(const char *&cursor, double &value) {
  if (!parseExpressionFactor(cursor, value)) return false;
  while (true) {
    cursor = skipExpressionSpaces(cursor);
    const char operation = *cursor;
    if (operation != '*' && operation != '/') break;
    cursor++;
    double right = 0.0;
    if (!parseExpressionFactor(cursor, right)) return false;
    if (operation == '*') value *= right;
    else {
      if (right == 0.0) return false;
      value /= right;
    }
  }
  return true;
}

bool parseExpression(const char *&cursor, double &value) {
  if (!parseExpressionTerm(cursor, value)) return false;
  while (true) {
    cursor = skipExpressionSpaces(cursor);
    const char operation = *cursor;
    if (operation != '+' && operation != '-') break;
    cursor++;
    double right = 0.0;
    if (!parseExpressionTerm(cursor, right)) return false;
    if (operation == '+') value += right;
    else value -= right;
  }
  return true;
}

bool evaluateWikiExpression(const String &raw, const String &wikiText,
                            double &value, uint8_t depth = 0) {
  if (depth > 4) return false;
  const int expressionStart = raw.indexOf("#expr:");
  if (expressionStart < 0) return false;
  String expression = raw.substring(expressionStart + 6);
  const int templateEnd = expression.lastIndexOf("}}");
  if (templateEnd >= 0) expression = expression.substring(0, templateEnd);
  const int optionEnd = expression.indexOf('|');
  if (optionEnd >= 0) expression = expression.substring(0, optionEnd);

  // Wiki formulas may reference variables defined earlier on the page, for
  // example {{#var:herbbase}} in the Alchemical Hydra herb table.
  while (true) {
    const int variableStart = expression.indexOf("{{#var:");
    if (variableStart < 0) break;
    const int nameEnd = expression.indexOf("}}", variableStart);
    if (nameEnd < 0) return false;
    const String variableName = expression.substring(variableStart + 7, nameEnd);
    const String definitionNeedle = String("{{#vardefine:") + variableName + "|";
    const int definitionStart = wikiText.indexOf(definitionNeedle);
    if (definitionStart < 0) return false;
    const int valueStart = definitionStart + definitionNeedle.length();
    const int valueEnd = wikiText.indexOf("}}", valueStart);
    if (valueEnd < 0) return false;
    const String definition = wikiText.substring(valueStart, valueEnd);
    double variableValue = 0.0;
    if (definition.indexOf("#expr:") >= 0) {
      if (!evaluateWikiExpression(definition, wikiText, variableValue, depth + 1))
        return false;
    } else {
      variableValue = strtod(definition.c_str(), nullptr);
    }
    expression = expression.substring(0, variableStart) +
                 String(variableValue, 12) + expression.substring(nameEnd + 2);
  }

  // MediaWiki's #expr supports rounding after the arithmetic expression.
  int roundDigits = -1;
  const int roundStart = expression.lastIndexOf(" round ");
  if (roundStart >= 0) {
    roundDigits = expression.substring(roundStart + 7).toInt();
    expression = expression.substring(0, roundStart);
  }
  expression.trim();
  if (expression.length() == 0) return false;

  const char *cursor = expression.c_str();
  if (!parseExpression(cursor, value)) return false;
  cursor = skipExpressionSpaces(cursor);
  if (*cursor != '\0' || !isfinite(value) || value <= 0.0) return false;
  if (roundDigits >= 0 && roundDigits <= 6) {
    const double multiplier = pow(10.0, roundDigits);
    value = round(value * multiplier) / multiplier;
  }
  return true;
}

bool getJson(const String &url, JsonDocument &document, JsonDocument *filter = nullptr) {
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

  const DeserializationError error = filter == nullptr
      ? deserializeJson(document, payload)
      : deserializeJson(document, payload, DeserializationOption::Filter(*filter));
  if (error) {
    Serial.printf("OSRS API: JSON parse failed: %s\n", error.c_str());
    return false;
  }
  return true;
}

bool parseTimeline(JsonDocument &document, OsrsXpPoint *points,
                   size_t maxPoints, size_t &pointCount) {
  pointCount = 0;
  JsonArray timeline = document.as<JsonArray>();
  for (JsonObject item : timeline) {
    if (pointCount >= maxPoints) break;
    points[pointCount].xp = item["value"] | 0L;
    const char *date = item["date"] | "";
    strncpy(points[pointCount].date, date, sizeof(points[pointCount].date) - 1);
    points[pointCount].date[sizeof(points[pointCount].date) - 1] = '\0';
    pointCount++;
  }

  // Wise Old Man may return the newest snapshot first. Sort by the ISO date
  // so the graph always runs from oldest (left) to newest (right).
  for (size_t i = 1; i < pointCount; i++) {
    OsrsXpPoint current = points[i];
    size_t position = i;
    while (position > 0 && strcmp(points[position - 1].date, current.date) > 0) {
      points[position] = points[position - 1];
      position--;
    }
    points[position] = current;
  }
  return pointCount > 0;
}

int findTemplateEnd(const String &text, int templateStart) {
  int depth = 0;
  for (int i = templateStart; i + 1 < text.length(); i++) {
    if (text[i] == '{' && text[i + 1] == '{') {
      depth++;
      i++;
    } else if (text[i] == '}' && text[i + 1] == '}') {
      depth--;
      if (depth == 0) return i;
      i++;
    }
  }
  return -1;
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
  JsonObject bosses = document["latestSnapshot"]["data"]["bosses"].as<JsonObject>();
  for (JsonPair entry : bosses) {
    const long kills = entry.value()["kills"] | 0L;
    if (kills > 0) stats.totalBossKills += kills;
  }
  stats.wiseOldManOk = true;
}

void parseWiseOldManGains(JsonDocument &document, OsrsPlayerStats &stats) {
  JsonObject overall = document["data"]["skills"]["overall"];
  stats.weeklyXp = overall["experience"]["gained"] | 0L;
  stats.weeklyEhp = overall["ehp"]["gained"] | 0.0f;
  JsonObject bosses = document["data"]["bosses"].as<JsonObject>();
  for (JsonPair entry : bosses) {
    const long kills = entry.value()["kills"]["gained"] | 0L;
    if (kills > 0) stats.weeklyBossKills += kills;
  }
  stats.weeklyStatsOk = true;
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
  DynamicJsonDocument gainsDocument(32768);

  const bool hiscoresOk = getJson(String(kHiscoresUrl) + encodedPlayer, hiscoresDocument);
  if (hiscoresOk) {
    parseHiscores(hiscoresDocument, stats);
  }

  const bool wiseOldManOk = getJson(String(kWiseOldManUrl) + encodedPlayer, wiseOldManDocument);
  if (wiseOldManOk) {
    parseWiseOldMan(wiseOldManDocument, stats);
  }

  const bool gainsOk = getJson(String(kWiseOldManUrl) + encodedPlayer +
                               "/gained?period=week", gainsDocument);
  if (gainsOk) parseWiseOldManGains(gainsDocument, stats);

  stats.fetchedAt = millis();
  return hiscoresOk || wiseOldManOk || gainsOk;
}

bool osrsFetchYoutubeLatest(const char *apiKey, const char *const *handles,
                            size_t handleCount, YoutubeVideo &video) {
  memset(&video, 0, sizeof(video));
  if (WiFi.status() != WL_CONNECTED || apiKey == nullptr || apiKey[0] == '\0' ||
      handles == nullptr || handleCount == 0) {
    return false;
  }

  bool found = false;
  for (size_t handleIndex = 0; handleIndex < handleCount; handleIndex++) {
    const char *handle = handles[handleIndex];
    if (handle == nullptr || handle[0] == '\0') continue;
    DynamicJsonDocument channelDocument(8192);
    const String channelUrl = String(kYoutubeChannelsUrl) + urlEncode(handle) +
                              "&key=" + urlEncode(apiKey);
    if (!getJson(channelUrl, channelDocument)) continue;

    const char *uploads = channelDocument["items"][0]["contentDetails"]
                              ["relatedPlaylists"]["uploads"] | "";
    if (uploads[0] == '\0') continue;

    DynamicJsonDocument playlistDocument(12288);
    const String playlistUrl = String(kYoutubePlaylistItemsUrl) + urlEncode(uploads) +
                               "&key=" + urlEncode(apiKey);
    if (!getJson(playlistUrl, playlistDocument)) continue;

    JsonObject snippet = playlistDocument["items"][0]["snippet"];
    const char *publishedAt = snippet["publishedAt"] | "";
    const char *title = snippet["title"] | "";
    const char *channelName = snippet["channelTitle"] | handle;
    if (publishedAt[0] == '\0' || title[0] == '\0') continue;
    if (found && strcmp(publishedAt, video.publishedAt) <= 0) continue;

    strncpy(video.channelName, channelName, sizeof(video.channelName) - 1);
    video.channelName[sizeof(video.channelName) - 1] = '\0';
    strncpy(video.title, title, sizeof(video.title) - 1);
    video.title[sizeof(video.title) - 1] = '\0';
    strncpy(video.publishedAt, publishedAt, sizeof(video.publishedAt) - 1);
    video.publishedAt[sizeof(video.publishedAt) - 1] = '\0';
    found = true;
  }
  Serial.printf("YouTube: %s (%s)\n", found ? "latest video found" : "request failed",
                found ? video.channelName : "no channel data");
  return found;
}

bool osrsFetchDropTrackerSummary(const char *playerName, const char *apiKey,
                                 long &weeklyLootValue, char *achievement,
                                 size_t achievementSize) {
  weeklyLootValue = 0;
  if (achievement != nullptr && achievementSize > 0) achievement[0] = '\0';
  if (WiFi.status() != WL_CONNECTED || apiKey == nullptr || apiKey[0] == '\0') {
    return false;
  }

  WiFiClientSecure client;
  client.setInsecure();
  HTTPClient http;
  http.setConnectTimeout(kHttpTimeoutMs);
  http.setTimeout(kHttpTimeoutMs);
  const String url = String(kDropTrackerUrl) + urlEncode(playerName) +
                     "?include=loot,drops,personal_bests";
  if (!http.begin(client, url)) return false;
  http.addHeader("Authorization", String("Bearer ") + apiKey);
  http.addHeader("User-Agent", "OSRS-Adventurer-Chronicle/0.1");
  const int status = http.GET();
  if (status != HTTP_CODE_OK) {
    Serial.printf("DropTracker: summary HTTP status %d\n", status);
    http.end();
    return false;
  }
  const String payload = http.getString();
  http.end();

  DynamicJsonDocument document(49152);
  if (deserializeJson(document, payload)) return false;
  JsonObject dropsObject = document["player"]["drops"];
  JsonArray drops = dropsObject["drops"].as<JsonArray>();
  const long newestTimestamp = dropsObject["to"] | 0L;
  const long cutoff = newestTimestamp > 0 ? newestTimestamp - (7L * 24L * 60L * 60L) : 0L;
  for (JsonObject item : drops) {
    const long receivedAt = item["received_at"] | 0L;
    if (newestTimestamp == 0 || receivedAt >= cutoff) {
      weeklyLootValue += item["total_value"] | 0L;
    }
  }

  JsonArray bests = document["player"]["personal_bests"]["bests"].as<JsonArray>();
  if (achievement != nullptr && achievementSize > 0 && bests.size() > 0) {
    const char *boss = bests[0]["npc_name"] | "Unknown boss";
    const long bestMs = bests[0]["best_ms"] | 0L;
    snprintf(achievement, achievementSize, "%s PB: %ld:%02ld",
             boss, bestMs / 60000L, (bestMs / 1000L) % 60L);
  }
  return true;
}

bool osrsFetchWiseOldManLatestRecord(const char *playerName, char *record,
                                     size_t recordSize) {
  if (record == nullptr || recordSize == 0) return false;
  record[0] = '\0';
  if (WiFi.status() != WL_CONNECTED || playerName == nullptr) return false;

  DynamicJsonDocument document(16384);
  const String url = String(kWiseOldManUrl) + urlEncode(playerName) + "/records";
  if (!getJson(url, document)) return false;

  JsonArray records = document.as<JsonArray>();
  const char *latestAnyUpdatedAt = "";
  JsonObject latestAny;
  for (JsonObject item : records) {
    const char *updatedAt = item["updatedAt"] | "";
    if (latestAnyUpdatedAt[0] == '\0' || strcmp(updatedAt, latestAnyUpdatedAt) > 0) {
      latestAny = item;
      latestAnyUpdatedAt = updatedAt;
    }
  }
  if (latestAny.isNull()) return false;

  const char *metric = latestAny["metric"] | "record";
  const char *period = latestAny["period"] | "";
  if (strcmp(metric, "ehp") == 0 || strcmp(metric, "ehb") == 0) {
    const float value = latestAny["value"] | 0.0f;
    snprintf(record, recordSize, "%s %s: %.1f", metric, period, value);
  } else {
    const long value = latestAny["value"] | 0L;
    snprintf(record, recordSize, "%s %s: %ld", metric, period, value);
  }
  return true;
}

bool osrsUpdateWiseOldMan(const char *playerName) {
  if (WiFi.status() != WL_CONNECTED) {
    Serial.println("Wise Old Man: Wi-Fi is not connected");
    return false;
  }

  WiFiClientSecure client;
  // Certificate pinning/root CA storage will be added before production use.
  client.setInsecure();
  HTTPClient http;
  http.setConnectTimeout(kHttpTimeoutMs);
  http.setTimeout(kHttpTimeoutMs);

  const String url = String(kWiseOldManUrl) + urlEncode(playerName);
  if (!http.begin(client, url)) {
    Serial.println("Wise Old Man: HTTP begin failed");
    return false;
  }
  http.addHeader("Content-Type", "application/json");
  http.addHeader("User-Agent", "OSRS-Adventurer-Chronicle/0.1");

  const int status = http.POST("");
  const bool ok = status == HTTP_CODE_OK || status == HTTP_CODE_CREATED;
  if (!ok) {
    Serial.printf("Wise Old Man: update failed with HTTP status %d (%s)\n",
                  status, http.errorToString(status).c_str());
  } else {
    Serial.println("Wise Old Man: player snapshot update requested");
  }
  http.end();
  return ok;
}

bool osrsFetchXpTimeline(const char *playerName, const char *period,
                         OsrsXpPoint *points, size_t maxPoints, size_t &pointCount) {
  pointCount = 0;
  if (WiFi.status() != WL_CONNECTED || points == nullptr || maxPoints == 0) return false;
  const String encodedPlayer = urlEncode(playerName);
  const bool filterTwoMonths = strcmp(period, "two-months") == 0;
  String url = String(kWiseOldManUrl) + encodedPlayer +
               "/snapshots/timeline?metric=overall&period=" +
               (filterTwoMonths ? "year" : period);
  DynamicJsonDocument document(32768);
  if (!getJson(url, document)) return false;
  if (!parseTimeline(document, points, maxPoints, pointCount)) return false;

  if (filterTwoMonths) {
    const time_t now = time(nullptr);
    if (now <= 1700000000) return pointCount > 0;
    struct tm startTime;
    const time_t start = now - (60 * 24 * 60 * 60);
    gmtime_r(&start, &startTime);
    char startDate[11];
    strftime(startDate, sizeof(startDate), "%Y-%m-%d", &startTime);

    size_t filteredCount = 0;
    for (size_t i = 0; i < pointCount; i++) {
      if (strcmp(points[i].date, startDate) >= 0)
        points[filteredCount++] = points[i];
    }
    pointCount = filteredCount;
  }
  return pointCount > 0;
}

bool osrsFetchLatestDrops(const char *playerName, const char *apiKey,
                          DropTrackerDrop *drops, size_t maxDrops, size_t &dropCount) {
  dropCount = 0;
  if (WiFi.status() != WL_CONNECTED || apiKey == nullptr || apiKey[0] == '\0' ||
      drops == nullptr || maxDrops == 0) {
    return false;
  }

  WiFiClientSecure client;
  client.setInsecure();
  HTTPClient http;
  http.setConnectTimeout(kHttpTimeoutMs);
  http.setTimeout(kHttpTimeoutMs);
  const String url = String(kDropTrackerUrl) + urlEncode(playerName) +
                     "?include=loot,drops";
  if (!http.begin(client, url)) {
    Serial.println("DropTracker: HTTP begin failed");
    return false;
  }
  http.addHeader("Authorization", String("Bearer ") + apiKey);
  http.addHeader("User-Agent", "OSRS-Adventurer-Chronicle/0.1");
  const int status = http.GET();
  if (status != HTTP_CODE_OK) {
    Serial.printf("DropTracker: HTTP status %d (%s)\n",
                  status, http.errorToString(status).c_str());
    http.end();
    return false;
  }
  const String payload = http.getString();
  http.end();

  DynamicJsonDocument document(32768);
  const DeserializationError error = deserializeJson(document, payload);
  if (error) {
    Serial.printf("DropTracker: JSON parse failed: %s\n", error.c_str());
    return false;
  }
  JsonArray source = document["player"]["drops"]["drops"].as<JsonArray>();
  for (JsonObject item : source) {
    if (dropCount >= maxDrops) break;
    strncpy(drops[dropCount].itemName, item["item_name"] | "Unknown item",
            sizeof(drops[dropCount].itemName) - 1);
    drops[dropCount].itemName[sizeof(drops[dropCount].itemName) - 1] = '\0';
    strncpy(drops[dropCount].bossName, item["npc_name"] | "Unknown boss",
            sizeof(drops[dropCount].bossName) - 1);
    drops[dropCount].bossName[sizeof(drops[dropCount].bossName) - 1] = '\0';
    drops[dropCount].bossId = item["npc_id"] | 0L;
    drops[dropCount].quantity = item["quantity"] | 0L;
    drops[dropCount].totalValue = item["total_value"] | 0L;
    drops[dropCount].receivedAt = item["received_at"] | 0L;
    strncpy(drops[dropCount].dropRate, "Wiki unavailable",
            sizeof(drops[dropCount].dropRate) - 1);
    drops[dropCount].dropRate[sizeof(drops[dropCount].dropRate) - 1] = '\0';
    drops[dropCount].isRare = false;
    dropCount++;
  }
  return dropCount > 0;
}

bool osrsEnrichDropRates(const char *bossName, DropTrackerDrop *drops,
                         size_t dropCount) {
  if (WiFi.status() != WL_CONNECTED || bossName == nullptr || drops == nullptr ||
      dropCount == 0) return false;

  DynamicJsonDocument document(32768);
  const String url = String(kWikiApiUrl) + urlEncode(bossName);
  if (!getJson(url, document)) return false;
  String wikiText = document["parse"]["wikitext"]["*"] | "";
  if (wikiText.length() == 0) return false;

  bool foundAny = false;
  for (size_t i = 0; i < dropCount; i++) {
    if (strcmp(drops[i].bossName, bossName) != 0) continue;
    const String nameNeedle = String("name=") + drops[i].itemName;
    int itemPosition = wikiText.indexOf(nameNeedle);
    int lineStart = -1;
    while (itemPosition >= 0) {
      lineStart = wikiText.lastIndexOf("{{DropsLine|", itemPosition);
      if (lineStart >= 0 && itemPosition - lineStart < 160) break;
      itemPosition = wikiText.indexOf(nameNeedle, itemPosition + nameNeedle.length());
    }
    if (itemPosition < 0) continue;

    const int lineEnd = findTemplateEnd(wikiText, lineStart);
    if (lineEnd < 0) continue;
    const String line = wikiText.substring(itemPosition, lineEnd);
    const int rarityStart = line.indexOf("|rarity=");
    if (rarityStart < 0) continue;
    int rarityEnd = line.indexOf('|', rarityStart + 8);
    if (rarityEnd < 0) rarityEnd = line.length();
    String rarity = line.substring(rarityStart + 8, rarityEnd);
    rarity.trim();
    if (rarity.indexOf("#expr") >= 0) {
      double chance = 0.0;
      const int expressionStart = rarity.indexOf("#expr:");
      const String prefix = rarity.substring(0, expressionStart);
      if (evaluateWikiExpression(rarity, wikiText, chance)) {
        // Some Wiki rows are written as 1/{{#expr:denominator}}, while
        // others put the complete probability inside #expr.
        if (prefix.indexOf("1/") >= 0)
          rarity = String("1/") + String(chance, 1);
        else
          rarity = String("1/") + String(1.0 / chance, 1);
      } else {
        rarity = "Wiki formula";
      }
    }
    strncpy(drops[i].dropRate, rarity.c_str(), sizeof(drops[i].dropRate) - 1);
    drops[i].dropRate[sizeof(drops[i].dropRate) - 1] = '\0';

    const int sectionStart = wikiText.lastIndexOf("===", itemPosition);
    if (sectionStart >= 0) {
      const int sectionEnd = wikiText.indexOf("===", sectionStart + 3);
      String section = wikiText.substring(sectionStart + 3,
                                          sectionEnd > 0 ? sectionEnd : itemPosition);
      section.toLowerCase();
      drops[i].isRare = section.indexOf("pre-roll") >= 0 ||
                        section.indexOf("tertiary") >= 0 ||
                        section.indexOf("unique") >= 0;
    }
    foundAny = true;
  }
  return foundAny;
}

bool osrsCheckWiki() {
  if (WiFi.status() != WL_CONNECTED) return false;
  DynamicJsonDocument document(4096);
  return getJson(kWikiStatusUrl, document);
}

bool osrsFetchAchievements(const char *playerName,
                           OsrsAchievementProgress *progress, size_t maxProgress,
                           size_t &progressCount,
                           OsrsCompletedAchievement *completed, size_t maxCompleted,
                           size_t &completedCount,
                           size_t &totalAchievementCount,
                           size_t &completedAchievementCount) {
  progressCount = 0;
  completedCount = 0;
  totalAchievementCount = 0;
  completedAchievementCount = 0;
  if (WiFi.status() != WL_CONNECTED || progress == nullptr || completed == nullptr ||
      maxProgress == 0 || maxCompleted == 0) return false;

  const String encodedPlayer = urlEncode(playerName);
  DynamicJsonDocument progressDocument(65536);
  DynamicJsonDocument completedDocument(49152);
  DynamicJsonDocument progressFilter(1024);
  progressFilter[0]["name"] = true;
  progressFilter[0]["relativeProgress"] = true;
  progressFilter[0]["legacy"] = true;
  const bool progressOk = getJson(String(kWiseOldManUrl) + encodedPlayer +
                                  "/achievements/progress", progressDocument,
                                  &progressFilter);
  const bool completedOk = getJson(String(kWiseOldManUrl) + encodedPlayer +
                                   "/achievements", completedDocument);

  if (progressOk) {
    JsonArray source = progressDocument.as<JsonArray>();
    for (JsonObject item : source) {
      if (!(item["legacy"] | false)) totalAchievementCount++;
      const float relative = item["relativeProgress"] | 0.0f;
      if (relative <= 0.0f || relative >= 1.0f) continue;
      size_t insertAt = progressCount;
      for (size_t i = 0; i < progressCount; i++) {
        if (relative > progress[i].relativeProgress) {
          insertAt = i;
          break;
        }
      }
      if (insertAt >= maxProgress && progressCount >= maxProgress) continue;
      if (progressCount < maxProgress) progressCount++;
      else progressCount = maxProgress;
      for (size_t i = progressCount - 1; i > insertAt; i--) progress[i] = progress[i - 1];
      strncpy(progress[insertAt].name, item["name"] | "Achievement",
              sizeof(progress[insertAt].name) - 1);
      progress[insertAt].name[sizeof(progress[insertAt].name) - 1] = '\0';
      progress[insertAt].currentValue = item["currentValue"] | 0L;
      progress[insertAt].threshold = item["threshold"] | 0L;
      progress[insertAt].relativeProgress = relative;
      progress[insertAt].percent = static_cast<uint8_t>(relative * 100.0f + 0.5f);
    }
  }

  if (completedOk) {
    JsonArray source = completedDocument.as<JsonArray>();
    for (JsonObject item : source) {
      const char *createdAt = item["createdAt"] | "";
      if (createdAt[0] == '\0' || (item["legacy"] | false)) continue;
      completedAchievementCount++;
      size_t insertAt = completedCount;
      for (size_t i = 0; i < completedCount; i++) {
        if (strcmp(createdAt, completed[i].completedAt) > 0) {
          insertAt = i;
          break;
        }
      }
      if (insertAt >= maxCompleted && completedCount >= maxCompleted) continue;
      if (completedCount < maxCompleted) completedCount++;
      else completedCount = maxCompleted;
      for (size_t i = completedCount - 1; i > insertAt; i--) completed[i] = completed[i - 1];
      strncpy(completed[insertAt].name, item["name"] | "Achievement",
              sizeof(completed[insertAt].name) - 1);
      completed[insertAt].name[sizeof(completed[insertAt].name) - 1] = '\0';
      strncpy(completed[insertAt].completedAt, createdAt,
              sizeof(completed[insertAt].completedAt) - 1);
      completed[insertAt].completedAt[sizeof(completed[insertAt].completedAt) - 1] = '\0';
    }
  }
  Serial.printf("Achievements: progress=%s completed=%s closest=%u done=%u total=%u\n",
                progressOk ? "OK" : "FAIL", completedOk ? "OK" : "FAIL",
                static_cast<unsigned int>(progressCount),
                static_cast<unsigned int>(completedAchievementCount),
                static_cast<unsigned int>(totalAchievementCount));
  return progressOk || completedOk;
}

bool osrsFetchBossStats(const char *playerName, const char *bossMetric,
                        OsrsBossStats &stats) {
  memset(&stats, 0, sizeof(stats));
  stats.rank = -1;
  if (WiFi.status() != WL_CONNECTED || bossMetric == nullptr || bossMetric[0] == '\0') {
    return false;
  }

  DynamicJsonDocument playerDocument(49152);
  const String playerUrl = String(kWiseOldManUrl) + urlEncode(playerName);
  if (!getJson(playerUrl, playerDocument)) return false;

  JsonObject boss = playerDocument["latestSnapshot"]["data"]["bosses"][bossMetric];
  if (boss.isNull()) return false;
  strncpy(stats.bossName, bossMetric, sizeof(stats.bossName) - 1);
  stats.bossName[sizeof(stats.bossName) - 1] = '\0';
  stats.kills = boss["kills"] | 0L;
  stats.weeklyKills = 0;
  stats.rank = boss["rank"] | -1L;
  stats.ehb = boss["ehb"] | 0.0f;
  stats.rankChange = 0;
  stats.ok = true;

  const String timelineUrl = String(kWiseOldManUrl) + urlEncode(playerName) +
                             "/snapshots/timeline?metric=" + bossMetric +
                             "&period=week";
  DynamicJsonDocument timelineDocument(8192);
  if (getJson(timelineUrl, timelineDocument)) {
    JsonArray timeline = timelineDocument.as<JsonArray>();
    if (timeline.size() >= 2) {
      const long newestKills = timeline[0]["value"] | -1L;
      const long oldestKills = timeline[timeline.size() - 1]["value"] | -1L;
      if (newestKills >= 0 && oldestKills >= 0) {
        stats.weeklyKills = newestKills - oldestKills;
      }
      const long newestRank = timeline[0]["rank"] | -1L;
      const long oldestRank = timeline[timeline.size() - 1]["rank"] | -1L;
      if (newestRank >= 0 && oldestRank >= 0) {
        // Positive means the player moved up the rankings.
        stats.rankChange = oldestRank - newestRank;
      }
    }
  }
  return true;
}
