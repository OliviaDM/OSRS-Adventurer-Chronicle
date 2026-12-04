#ifndef OSRS_API_H
#define OSRS_API_H

#include <Arduino.h>

struct OsrsPlayerStats {
  char playerName[32];
  int overallLevel;
  long overallXp;
  long overallRank;
  long weeklyXp;
  float weeklyEhp;
  long totalBossKills;
  long weeklyBossKills;
  long weeklyLootValue;
  char latestAchievement[64];
  char latestRecord[64];
  int combatLevel;
  float ehp;
  float ehb;
  int attackLevel;
  long attackXp;
  int defenceLevel;
  long defenceXp;
  int strengthLevel;
  long strengthXp;
  int rangedLevel;
  long rangedXp;
  int magicLevel;
  long magicXp;
  unsigned long fetchedAt;
  bool hiscoresOk;
  bool wiseOldManOk;
  bool weeklyStatsOk;
  bool dropTrackerOk;
};

struct YoutubeVideo {
  char channelName[32];
  char title[96];
  char publishedAt[24];
};

struct OsrsXpPoint {
  long xp;
  char date[24];
};

struct OsrsAchievementProgress {
  char name[48];
  long currentValue;
  long threshold;
  uint8_t percent;
  float relativeProgress;
};

struct OsrsCompletedAchievement {
  char name[48];
  char completedAt[24];
};

struct DropTrackerDrop {
  char itemName[32];
  char bossName[32];
  char dropRate[32];
  long bossId;
  long quantity;
  long totalValue;
  long receivedAt;
  bool isRare;
};

struct OsrsBossStats {
  char bossName[32];
  long kills;
  long weeklyKills;
  long rank;
  float ehb;
  long rankChange;
  bool ok;
};

void osrsApiReset(OsrsPlayerStats &stats);
bool osrsFetchDashboard(const char *playerName, OsrsPlayerStats &stats);
bool osrsFetchYoutubeLatest(const char *apiKey, const char *const *handles,
                            size_t handleCount, YoutubeVideo &video);
bool osrsFetchDropTrackerSummary(const char *playerName, const char *apiKey,
                                 long &weeklyLootValue, char *achievement,
                                 size_t achievementSize);
bool osrsFetchWiseOldManLatestRecord(const char *playerName, char *record,
                                     size_t recordSize);
bool osrsUpdateWiseOldMan(const char *playerName);
bool osrsFetchXpTimeline(const char *playerName, const char *period,
                         OsrsXpPoint *points, size_t maxPoints, size_t &pointCount);
bool osrsFetchLatestDrops(const char *playerName, const char *apiKey,
                          DropTrackerDrop *drops, size_t maxDrops, size_t &dropCount);
bool osrsEnrichDropRates(const char *bossName, DropTrackerDrop *drops,
                         size_t dropCount);
bool osrsCheckWiki();
bool osrsFetchAchievements(const char *playerName,
                           OsrsAchievementProgress *progress, size_t maxProgress,
                           size_t &progressCount,
                           OsrsCompletedAchievement *completed, size_t maxCompleted,
                           size_t &completedCount,
                           size_t &totalAchievementCount,
                           size_t &completedAchievementCount);
bool osrsFetchBossStats(const char *playerName, const char *bossMetric,
                        OsrsBossStats &stats);

#endif
