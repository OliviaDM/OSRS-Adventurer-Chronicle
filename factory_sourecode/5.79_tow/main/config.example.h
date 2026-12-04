#ifndef OSRS_CONFIG_H
#define OSRS_CONFIG_H

// Copy this file to config.h and replace the placeholder values.
// config.h is ignored by Git because it contains device credentials.

const char *CONFIG_WIFI_SSID = "replace-with-your-wifi-name";
const char *CONFIG_WIFI_PASSWORD = "replace-with-your-wifi-password";
const char *CONFIG_OSRS_PLAYER = "replace-with-your-osrs-player-name";

// Reserved for the authenticated DropTracker integration.
// Leave empty until a key has been issued.
const char *CONFIG_DROPTRACKER_API_KEY = "";

// Wise Old Man currently works without a key for the endpoints in use.
// This is reserved for future authenticated requests.
const char *CONFIG_WISE_OLD_MAN_API_KEY = "";

// YouTube Data API v3 key used for the homepage video notification.
const char *CONFIG_YOUTUBE_API_KEY = "";
const char *CONFIG_YOUTUBE_CHANNEL_HANDLES[] = {
  "@OldSchoolRuneScape"
};
const size_t CONFIG_YOUTUBE_CHANNEL_COUNT =
    sizeof(CONFIG_YOUTUBE_CHANNEL_HANDLES) / sizeof(CONFIG_YOUTUBE_CHANNEL_HANDLES[0]);

// Identify this display if it uses the OSRS Wiki API in the future.
const char *CONFIG_OSRS_WIKI_USER_AGENT = "OSRS-Adventurer-Chronicle/0.1";

#endif
