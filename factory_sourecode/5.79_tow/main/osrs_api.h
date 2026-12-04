#ifndef OSRS_API_H
#define OSRS_API_H

#include <Arduino.h>

struct OsrsPlayerStats {
  char playerName[32];
  int overallLevel;
  long overallXp;
  long overallRank;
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
};

void osrsApiReset(OsrsPlayerStats &stats);
bool osrsFetchDashboard(const char *playerName, OsrsPlayerStats &stats);

#endif
