# OSRS API access

The first data path is confirmed against the public APIs below. The smoke test was run on 2026-12-04 with `zezima` as a known public test account.

| Source | Endpoint | Best use | Authentication |
| --- | --- | --- | --- |
| Jagex Hiscores | `https://secure.runescape.com/m=hiscore_oldschool/index_lite.json?player=<RSN>` | Current skill levels, XP, ranks, boss kills, and activity scores | None |
| Wise Old Man | `https://api.wiseoldman.net/v2/players/<RSN>` | Stored snapshot, account metadata, EHP/EHB, and historical tracking | None for normal use |
| Wise Old Man | `https://api.wiseoldman.net/v2/players/<RSN>/gained?period=week` | XP, level, rank, and boss/activity gains | None; requires stored snapshots |
| DropTracker | `https://api.droptracker.io/v2/players/<RSN>?include=identity,loot,loot_npcs,loot_items,clog,personal_bests,pets,deaths` | Personal loot history, boss-focused loot, collection-log summary, pets, deaths, and personal bests | Approved bearer API key |
| DropTracker | `https://api.droptracker.io/v2/npcs/<NPC_ID>` | Boss drop table, item IDs, quantities, rarities, and EHB reference data | Approved bearer API key |
| OSRS Wiki prices | `https://prices.runescape.wiki/api/v2/osrs/latest` | Optional item-value context only; not a core Ironman dashboard feature | None; identify the client with `User-Agent` |

## Verified responses

- Jagex Hiscores: HTTP 200, JSON response, 6,581 bytes.
- Wise Old Man player details: HTTP 200, JSON response, 9,076 bytes.
- Wise Old Man player search: HTTP 200, JSON response, 785 bytes.
- OSRS Wiki latest prices: HTTP 200, JSON response, approximately 344 KB; retained as an optional future feature only.
- OSRS Wiki item mapping: HTTP 200, JSON response, approximately 869 KB; not needed for the core Ironman dashboard.
- DropTracker health: public health endpoint documented; player/data endpoints require a bearer key.

## Integration decisions

1. Use Jagex Hiscores as the authoritative live snapshot.
2. Use Wise Old Man for history and derived metrics. It is not a guaranteed live source: a player must be tracked/imported, and its update endpoints should not be called on every display refresh.
3. There is no backend server in this project. The ESP32 display is the complete runtime client and must call the public APIs directly.
4. Do not deserialize the full price or mapping payload into large object trees. The responses are sizeable, but the ESP32 has 8 MB PSRAM: use `HTTPClient` plus a streaming JSON parser/filter, retain only configured item IDs, and cache the small selected result in flash/PSRAM.
5. The ESP32 already has Wi-Fi and HTTPS/JSON examples in `example/arduino/Examples/5.79_wifi_http`; the OSRS client can follow that transport pattern while keeping credentials and the player name in device configuration.
6. Add retry/backoff, a request timeout, and a cached-last-good display state. The display should remain useful when Wi-Fi or an upstream API is unavailable.

## Ironman and boss data

For this player profile, DropTracker should be treated as a first-class source rather than an optional enhancement. Its player endpoint can provide all-time/month loot totals, loot grouped by NPC or item, collection-log progress, pets, deaths, and personal bests. Its NPC endpoint also exposes Wiki-backed boss drop tables and EHB reference rates. The device should request only the sections needed for the current screen because DropTracker prices requests by section and returns `429` with `Retry-After` when limits are exceeded.

DropTracker API keys are free but must be requested and approved. The API requires `Authorization: Bearer <key>`; keys are not accepted as query parameters. Because this project has no backend, the key would need to be stored on the display, preferably through a setup flow and NVS rather than committed source code. Anyone who can extract firmware or flash storage may be able to recover it, so the display should use a narrowly scoped personal key and low request frequency.

The OSRS Wiki price API is intentionally not part of the core Ironman dashboard. GE prices are less meaningful for this account than item identity and boss-drop context. Prioritize DropTracker/Wiki drop data, collection-log completion, boss KC from Hiscores, personal loot history, pets, deaths, personal bests, and combat-achievement progress.

## Known limitations

- A player name is required; the dashboard should make it configurable rather than hard-coding the smoke-test account.
- Hiscores can return unavailable values for accounts or game modes that are not eligible for that table.
- Wise Old Man gains and timelines depend on snapshots being available; the first request may need to trigger an update separately.
- API response schemas and rate limits should be treated as external contracts and checked during development.

## Display-only request strategy

- Refresh Hiscores and Wise Old Man on a relatively slow schedule, such as once per hour or on manual refresh. Do not request them on every e-ink redraw.
- Request Wiki prices only for the small set of dashboard items, if the selected API endpoint supports item filtering; otherwise stream the all-item response and discard unrelated IDs while reading it.
- Fetch the Wiki mapping infrequently, retain only the configured item metadata, and avoid storing the complete mapping in the display's normal heap.
- Store the last successful compact dashboard payload and its timestamp locally so the display can show stale data with an age indicator when an API request fails.

## Smoke test

From PowerShell:

```powershell
.\tools\test-osrs-apis.ps1 -PlayerName zezima
```

## Firmware API test

The first firmware client is in `factory_sourecode/5.79_tow/main/osrs_api.cpp` and uses streamed HTTP responses. To exercise it on the display:

1. Enter the factory test program with serial command `T`.
2. Send `A`; the firmware uses the Wi-Fi constants configured in `main.ino`.
3. Send `O` to fetch the test account and print the parsed Hiscores/Wise Old Man values to serial.

The test account is currently configured as `CONFIG_OSRS_PLAYER` in `config.h`.

## Device configuration

The firmware includes `config.h`, which is intentionally ignored by Git. To configure a fresh clone:

1. Copy `factory_sourecode/5.79_tow/main/config.example.h` to `factory_sourecode/5.79_tow/main/config.h`.
2. Set `CONFIG_WIFI_SSID`, `CONFIG_WIFI_PASSWORD`, and `CONFIG_OSRS_PLAYER`.
3. Leave `CONFIG_DROPTRACKER_API_KEY` empty until a DropTracker key is issued.
4. Compile and upload `main.ino` normally.

The template is safe to commit; `config.h` is the local device-specific file and is excluded from Git.
