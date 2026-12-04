#include <Arduino.h>
#include "EPD.h"
#include "Pic_boot_screen.h"
#include "pic_menu.h"
#include "pic_home.h"
#include "pic_description.h"
#include "pic_image.h"
#include "pic_scenario.h"

#include "FS.h"
#include "SD.h"
#include <WiFi.h>
#include <Preferences.h>
#include "osrs_api.h"
#include "config.h"

#define FILE_NAME "/book.txt"
#define SD_MOSI 40
#define SD_MISO 13
#define SD_SCK 39
#define SD_CS 10
SPIClass SD_SPI = SPIClass(HSPI);

#include "BLEDevice.h"              //BLE驱动库
#include "BLEServer.h"              //BLE蓝牙服务器库
#include "BLEUtils.h"               //BLE实用程序库
#include "BLE2902.h"                //特征添加描述符库
BLECharacteristic *pCharacteristic;
BLEServer *pServer;
BLEService *pService;
bool deviceConnected = false;
char BLEbuf[32] = {0};
uint32_t cnt = 0;

#define SERVICE_UUID           "6E400001-B5A3-F393-E0A9-E50E24DCCA9E" // UART service UUID
#define CHARACTERISTIC_UUID_RX "6E400002-B5A3-F393-E0A9-E50E24DCCA9E"
#define CHARACTERISTIC_UUID_TX "6E400003-B5A3-F393-E0A9-E50E24DCCA9E"

class MyServerCallbacks: public BLEServerCallbacks {
    void onConnect(BLEServer* pServer) {
      deviceConnected = true;
      Serial.println("------> BLE connect .");
    };

    void onDisconnect(BLEServer* pServer) {
      deviceConnected = false;
      Serial.println("------> BLE disconnect .");
      pServer->startAdvertising(); // restart advertising
      Serial.println("start advertising");
    }
};

class MyCallbacks: public BLECharacteristicCallbacks {
    void onWrite(BLECharacteristic *pCharacteristic) {
      std::string rxValue = pCharacteristic->getValue();

      if (rxValue.length() > 0) {
        Serial.print("------>Received Value: ");

        for (int i = 0; i < rxValue.length(); i++) {
          Serial.print(rxValue[i]);
        }
        Serial.println();

        if (rxValue.find("A") != -1) {
          Serial.print("Rx A!");
        }
        else if (rxValue.find("B") != -1) {
          Serial.print("Rx B!");
        }
        Serial.println();
      }
    }
};

//打印唤醒原因
void print_wakeup_reason() {
  esp_sleep_wakeup_cause_t wakeup_reason;

  wakeup_reason = esp_sleep_get_wakeup_cause();

  switch (wakeup_reason)
  {
    case ESP_SLEEP_WAKEUP_EXT0 : Serial.println("Wakeup caused by external signal using RTC_IO"); break;
    case ESP_SLEEP_WAKEUP_EXT1 : Serial.println("Wakeup caused by external signal using RTC_CNTL"); break;
    case ESP_SLEEP_WAKEUP_TIMER : Serial.println("Wakeup caused by timer"); break;
    case ESP_SLEEP_WAKEUP_TOUCHPAD : Serial.println("Wakeup caused by touchpad"); break;
    case ESP_SLEEP_WAKEUP_ULP : Serial.println("Wakeup caused by ULP program"); break;
    default : Serial.printf("Wakeup was not caused by deep sleep: %d\n", wakeup_reason); break;
  }
}

//主页键
#define HOME_KEY 2
//退出键
#define EXIT_KEY 1

//轮播开关
//上一页
#define PRV_KEY 6
//下一页
#define NEXT_KEY 4
//确认
#define OK_KEY 5

uint8_t ImageBW[27200];
int8_t prv_menu_pos;
uint8_t peg_pos;  //页游标
int8_t slide_pos; //界面游标
int8_t three_interface_flag; //三级界面标志
int8_t scenario_ctl;  //开关标志
int8_t scenario_ctl1;
int8_t scenario_ctl2;
int8_t scenario_ctl3;
int8_t scenario_ctl4;
int sleep_num; //进去睡眠计数
bool test_flag = false;
bool dashboard_mode = false;
// Keep DASHBOARD_DEBUG last. New screens should be inserted immediately before it.
enum DashboardScreen { DASHBOARD_HOME, DASHBOARD_XP, DASHBOARD_LOOT, DASHBOARD_ACHIEVEMENT,
                       DASHBOARD_DEBUG,
                       DASHBOARD_SCREEN_COUNT };
enum PageIcon : uint8_t {
  PAGE_ICON_HOME = 0,
  PAGE_ICON_XP,
  PAGE_ICON_BOSS,
  PAGE_ICON_ACHIEVEMENT,
  PAGE_ICON_DEBUG
};
enum XpGraphRange { XP_DAILY_WEEK, XP_WEEKLY_TWO_MONTHS, XP_MONTHLY_YEAR };
DashboardScreen dashboard_screen = DASHBOARD_HOME;
XpGraphRange xp_graph_range = XP_DAILY_WEEK;
OsrsPlayerStats dashboard_stats;
bool dashboard_request_ok = false;
YoutubeVideo youtube_video;
bool youtube_api_ok = false;
OsrsXpPoint xp_points[64];
size_t xp_point_count = 0;
bool xp_history_ok = false;
OsrsXpPoint xp_cache[3][64];
size_t xp_cache_count[3] = {0, 0, 0};
bool xp_cache_ok[3] = {false, false, false};
DropTrackerDrop latest_drops[16];
size_t latest_drop_count = 0;
bool droptracker_ok = false;
bool loot_cache_valid = false;
struct BossPage {
  char bossName[32];
  long bossId;
  long latestTimestamp;
  OsrsBossStats stats;
  bool statsOk;
  long dryRunKc;
};
BossPage boss_pages[3];
size_t boss_page_count = 0;
size_t boss_page_index = 0;
OsrsAchievementProgress achievement_progress[5];
size_t achievement_progress_count = 0;
OsrsCompletedAchievement completed_achievements[3];
size_t completed_achievement_count = 0;
size_t total_achievement_count = 0;
size_t completed_achievement_total = 0;
bool achievement_cache_valid = false;
bool debug_cache_valid = false;
const unsigned long kDashboardRefreshIntervalMs = 30UL * 60UL * 1000UL;
unsigned long wiseOldManLastUpdate = 0;
bool wiki_api_ok = false;
volatile uint32_t api_refresh_requests = 0;
volatile bool api_redraw_requested = false;
portMUX_TYPE api_request_mux = portMUX_INITIALIZER_UNLOCKED;
TaskHandle_t api_refresh_task_handle = nullptr;

void show_osrs_dashboard(const OsrsPlayerStats &stats, bool requestOk);
void show_xp_graph();
void handle_dashboard_key(uint8_t key);
void load_xp_graph(bool force = false);
void show_loot_screen();
void load_loot_screen(bool force = false);
void update_dry_run(size_t pageIndex);
void show_debug_screen();
void load_debug_screen(bool force = false);
void show_achievement_screen();
void load_achievement_screen(bool force = false);
void draw_navigation_icons();
void draw_filled_house(uint16_t centerX, uint16_t topY, uint8_t size);
void draw_filled_leaf(uint16_t centerX, uint16_t topY, uint8_t size);
void draw_navigation_page_icon(uint8_t icon, uint16_t centerX, uint16_t topY);
void draw_page_icon(uint8_t icon);
void EPD_ShowStringBold(uint16_t x, uint16_t y, const char *text,
                        uint16_t size, uint16_t color);
void EPD_ShowLabelValue(uint16_t x, uint16_t y, const char *label,
                        const char *value, uint16_t size, uint16_t color);
void refresh_dashboard_data();
void refresh_current_dashboard();
void show_current_dashboard_screen();
void request_api_refresh(DashboardScreen screen, bool force);
void api_refresh_task(void *parameter);
bool connect_osrs_wifi();
char val;
uint8_t KEY_NUM;
uint8_t KEY_SCAN()
{
  if (test_flag != false)
  {
    return 0;
  }

  KEY_NUM = 0;
  if (digitalRead(HOME_KEY) == 0)
  {
    delay(25);
    int i = 0;
    if (digitalRead(HOME_KEY) == 0)
    {
      Serial.println("HOME_KEY");
      sleep_num = 0;
      Serial.println("sleep now clear");
      while (digitalRead(HOME_KEY) == 0)  //长按5s清屏
      {
        i++;
        Serial.print("HOME_KEY KEEP ");
        Serial.println(i);
        delay(10);
        if (i == 500)
        {
          Serial.println("Display_Clear ....... ");
          //                    clear_all();
          //          EPD_ShowPicture(0, 0, 792, 272, gImage_white, WHITE);
          //          EPD_Display(ImageBW);
          //          EPD_FastMode1Init();
          //          EPD_Display_Clear();
          //          EPD_Update();
          //          EPD_Init();
          //          EPD_Display(gImage_white);
          //          EPD_Update();
          //                    EPD_DeepSleep();

          EPD_FastMode1Init();
          while (1)
          {
            EPD_Display_Clear();
            EPD_FastUpdate();
            EPD_DeepSleep();
          }
          return 0;
        }
      }
      KEY_NUM = 1;
    }
  }
  else if (digitalRead(EXIT_KEY) == 0)
  {
    delay(25);
    if (digitalRead(EXIT_KEY) == 0)
    {
      Serial.println("EXIT_KEY");
      KEY_NUM = 2;
    }
  }
  else if (digitalRead(PRV_KEY) == 0)
  {
    delay(25);
    if (digitalRead(PRV_KEY) == 0)
    {
      Serial.println("PRV_KEY");
      KEY_NUM = 3;
    }
  }
  else if (digitalRead(NEXT_KEY) == 0)
  {
    delay(25);
    if (digitalRead(NEXT_KEY) == 0)
    {
      Serial.println("NEXT_KEY");
      KEY_NUM = 4;
    }
  }
  else if (digitalRead(OK_KEY) == 0)
  {
    delay(25);
    if (digitalRead(OK_KEY) == 0)
    {
      Serial.println("OK_KEY");
      KEY_NUM = 5;
    }
  }

  return KEY_NUM;
}

void clear_all()
{
  EPD_FastMode1Init();
  EPD_Display_Clear();
  EPD_Update();
  //  EPD_Update();
  //  EPD_PartUpdate();
  //  EPD_FastUpdate();
  //  EPD_Clear_R26A6H();
  //  EPD_FastMode1Init();


  //  Paint_NewImage(ImageBW, EPD_W, EPD_H, Rotation, WHITE);
  //  Paint_Clear(WHITE);
  //  EPD_Display(ImageBW);

  //  EPD_FastMode1Init();
  //  EPD_Display_Clear();
  //  EPD_Update();
  //  EPD_PartUpdate();
  //  //  EPD_FastUpdate();
  //  EPD_Clear_R26A6H();

}

void show_home_menu()
{
  EPD_HW_RESET();
  //  clear_all();
  EPD_ShowPicture(0, 0, 792, 272, gImage_menu, WHITE);
  EPD_Display(ImageBW);
  EPD_PartUpdate();
  EPD_DeepSleep();
}

void show_home_menu1()
{
  EPD_HW_RESET();
  //  clear_all();
  EPD_ShowPicture(0, 0, 792, 272, gImage_menu1, WHITE);
  EPD_Display(ImageBW);
  EPD_PartUpdate();
  EPD_DeepSleep();
}

void show_home_menu2()
{
  EPD_HW_RESET();
  //  clear_all();
  EPD_ShowPicture(0, 0, 792, 272, gImage_menu2, WHITE);
  EPD_Display(ImageBW);
  EPD_PartUpdate();
  EPD_DeepSleep();
}

void show_home_menu_pos(int8_t show_pos)
{
  switch (show_pos)
  {
    case 0:
      //      EPD_HW_RESET();
      //      EPD_ShowPicture(310, 90, 8, 90, gImage_menu, WHITE);  //选中第1项菜单
      //      EPD_Display(ImageBW);
      //      EPD_PartUpdate();
      //      EPD_DeepSleep();
      show_home_menu();
      break;
    case 1:
      //      EPD_HW_RESET();
      //      EPD_ShowPicture(310, 90, 8, 90, gImage_menu1, WHITE);  //选中第1项菜单
      //      EPD_Display(ImageBW);
      //      EPD_PartUpdate();
      //      EPD_DeepSleep();
      show_home_menu1();
      break;
    case 2:
      //      EPD_HW_RESET();
      //      EPD_ShowPicture(310, 90, 8, 90, gImage_menu2, WHITE);  //选中第1项菜单
      //      EPD_Display(ImageBW);
      //      EPD_PartUpdate();
      //      EPD_DeepSleep();
      show_home_menu2();
      break;
    default:
      break;
  }
}

void show_description(int8_t show_pos)
{
  if (show_pos == 0)
  {
    slide_pos = 0;
  }
  switch (show_pos)
  {
    case 0:
      //第一页介绍
      EPD_HW_RESET();
      EPD_ShowPicture(0, 0, 792, 272, gImage_description, WHITE);
      EPD_Display(ImageBW);
      //      EPD_PartUpdate();
      EPD_FastUpdate();
      EPD_DeepSleep();
      break;
    case 1:
      EPD_HW_RESET();
      EPD_ShowPicture(0, 0, 792, 272, gImage_description1, WHITE);
      EPD_Display(ImageBW);
      //      EPD_PartUpdate();
      EPD_FastUpdate();
      EPD_DeepSleep();
      break;
    case 2:
      EPD_HW_RESET();
      EPD_ShowPicture(0, 0, 792, 272, gImage_description2, WHITE);
      EPD_Display(ImageBW);
      //      EPD_PartUpdate();
      EPD_FastUpdate();
      EPD_DeepSleep();
      break;
    default:
      break;
  }
}

void show_image_example(int8_t show_pos)
{
  if (show_pos == 0)
  {
    slide_pos = 0;
  }
  switch (show_pos)
  {
    case 0:
      EPD_HW_RESET();
      EPD_ShowPicture(0, 0, 792, 272, gImage_image, WHITE);
      EPD_Display(ImageBW);
      //      EPD_PartUpdate();
      EPD_FastUpdate();
      EPD_DeepSleep();
      break;
    case 1:
      EPD_HW_RESET();
      EPD_ShowPicture(0, 0, 792, 272, gImage_image1, WHITE);
      EPD_Display(ImageBW);
      //      EPD_PartUpdate();
      EPD_FastUpdate();
      EPD_DeepSleep();
      break;
    case 2:
      EPD_HW_RESET();
      EPD_ShowPicture(0, 0, 792, 272, gImage_image2, WHITE);
      EPD_Display(ImageBW);
      //      EPD_PartUpdate();
      EPD_FastUpdate();
      EPD_DeepSleep();
      break;
    case 3:
      EPD_HW_RESET();
      EPD_ShowPicture(0, 0, 792, 272, gImage_image3, WHITE);
      EPD_Display(ImageBW);
      //      EPD_PartUpdate();
      EPD_FastUpdate();
      EPD_DeepSleep();
      break;
    case 4:
      EPD_HW_RESET();
      EPD_ShowPicture(0, 0, 792, 272, gImage_image4, WHITE);
      EPD_Display(ImageBW);
      //      EPD_PartUpdate();
      EPD_FastUpdate();
      EPD_DeepSleep();
      break;
    case 5:
      EPD_HW_RESET();
      EPD_ShowPicture(0, 0, 792, 272, gImage_image5, WHITE);
      EPD_Display(ImageBW);
      //      EPD_PartUpdate();
      EPD_FastUpdate();
      EPD_DeepSleep();
      break;
    case 6:
      EPD_HW_RESET();
      EPD_ShowPicture(0, 0, 792, 272, gImage_image6, WHITE);
      EPD_Display(ImageBW);
      //      EPD_PartUpdate();
      EPD_FastUpdate();
      EPD_DeepSleep();
      break;
    default:
      break;
  }
}

void show_scenario_example_pos(int8_t show_pos)  //scenario 显示游标
{
  if (show_pos == 0)
  {
    slide_pos = 0;
  }
  switch (show_pos)
  {
    case 0:
      EPD_HW_RESET();
      EPD_ShowPicture(60, 40, 8, 190, gImage_scenario_pos, WHITE);
      EPD_Display(ImageBW);
      EPD_PartUpdate();
      EPD_DeepSleep();
      break;
    case 1:
      EPD_HW_RESET();
      EPD_ShowPicture(60, 40, 8, 190, gImage_scenario_pos1, WHITE);
      EPD_Display(ImageBW);
      EPD_PartUpdate();
      EPD_DeepSleep();
      break;
    case 2:
      EPD_HW_RESET();
      EPD_ShowPicture(60, 40, 8, 190, gImage_scenario_pos2, WHITE);
      EPD_Display(ImageBW);
      EPD_PartUpdate();
      EPD_DeepSleep();
      break;
    case 3:
      EPD_HW_RESET();
      EPD_ShowPicture(60, 40, 8, 190, gImage_scenario_pos3, WHITE);
      EPD_Display(ImageBW);
      EPD_PartUpdate();
      EPD_DeepSleep();
      break;
    case 4:
      EPD_HW_RESET();
      EPD_ShowPicture(60, 40, 8, 190, gImage_scenario_pos4, WHITE);
      EPD_Display(ImageBW);
      EPD_PartUpdate();
      EPD_DeepSleep();
      break;
    default:
      break;
  }
}

void show_scenario_example_ctl(int8_t show_pos) //scenario 显示开关
{
  if (show_pos == 0)
  {
    slide_pos = 0;
  }

  switch (show_pos)
  {
    case 0:
      if (scenario_ctl == 0)
      {
        EPD_HW_RESET();
        EPD_ShowPicture(260, 40, 480, 30, gImage_scenario_ctl_on, WHITE);
        EPD_Display(ImageBW);
        EPD_PartUpdate();
        EPD_DeepSleep();
        scenario_ctl = 1;
      }
      else if (scenario_ctl == 1)
      {
        EPD_HW_RESET();
        EPD_ShowPicture(260, 40, 480, 30, gImage_scenario_ctl_off, WHITE);
        EPD_Display(ImageBW);
        EPD_PartUpdate();
        EPD_DeepSleep();
        scenario_ctl = 0;
      }
      break;
    case 1:
      if (scenario_ctl1 == 0)
      {
        EPD_HW_RESET();
        EPD_ShowPicture(260, 80, 480, 30, gImage_scenario_ctl_on, WHITE);
        EPD_Display(ImageBW);
        EPD_PartUpdate();
        EPD_DeepSleep();
        scenario_ctl1 = 1;
      }
      else if (scenario_ctl1 == 1)
      {
        EPD_HW_RESET();
        EPD_ShowPicture(260, 80, 480, 30, gImage_scenario_ctl_off, WHITE);
        EPD_Display(ImageBW);
        EPD_PartUpdate();
        EPD_DeepSleep();
        scenario_ctl1 = 0;
      }
      break;
    case 2:
      if (scenario_ctl2 == 0)
      {
        EPD_HW_RESET();
        EPD_ShowPicture(260, 120, 480, 30, gImage_scenario_ctl_on, WHITE);
        EPD_Display(ImageBW);
        EPD_PartUpdate();
        EPD_DeepSleep();
        scenario_ctl2 = 1;
      }
      else if (scenario_ctl2 == 1)
      {
        EPD_HW_RESET();
        EPD_ShowPicture(260, 120, 480, 30, gImage_scenario_ctl_off, WHITE);
        EPD_Display(ImageBW);
        EPD_PartUpdate();
        EPD_DeepSleep();
        scenario_ctl2 = 0;
      }
      break;
    case 3:
      if (scenario_ctl3 == 0)
      {
        EPD_HW_RESET();
        EPD_ShowPicture(260, 160, 480, 30, gImage_scenario_ctl_on, WHITE);
        EPD_Display(ImageBW);
        EPD_PartUpdate();
        EPD_DeepSleep();
        scenario_ctl3 = 1;
      }
      else if (scenario_ctl3 == 1)
      {
        EPD_HW_RESET();
        EPD_ShowPicture(260, 160, 480, 30, gImage_scenario_ctl_off, WHITE);
        EPD_Display(ImageBW);
        EPD_PartUpdate();
        EPD_DeepSleep();
        scenario_ctl3 = 0;
      }
      break;
    case 4:
      if (scenario_ctl4 == 0)
      {
        EPD_HW_RESET();
        EPD_ShowPicture(260, 200, 480, 30, gImage_scenario_ctl_on, WHITE);
        EPD_Display(ImageBW);
        EPD_PartUpdate();
        EPD_DeepSleep();
        scenario_ctl4 = 1;
      }
      else if (scenario_ctl4 == 1)
      {
        EPD_HW_RESET();
        EPD_ShowPicture(260, 200, 480, 30, gImage_scenario_ctl_off, WHITE);
        EPD_Display(ImageBW);
        EPD_PartUpdate();
        EPD_DeepSleep();
        scenario_ctl4 = 0;
      }
      break;
    default:
      break;
  }
}

void setup()
{
  sleep_num = 0;
  Serial.begin(115200);
  //POWER灯
  pinMode(41, OUTPUT);
  digitalWrite(41, HIGH);
  //屏电源
  pinMode(7, OUTPUT);
  digitalWrite(7, HIGH);

  pinMode(HOME_KEY, INPUT);
  pinMode(EXIT_KEY, INPUT);
  pinMode(PRV_KEY, INPUT);
  pinMode(NEXT_KEY, INPUT);
  pinMode(OK_KEY, INPUT);
  //GPIO输出模式
  pinMode(8, OUTPUT);
  pinMode(3, OUTPUT);
  pinMode(14, OUTPUT);
  pinMode(9, OUTPUT);
  pinMode(16, OUTPUT);
  pinMode(15, OUTPUT);
  pinMode(18, OUTPUT);
  pinMode(17, OUTPUT);
  pinMode(20, OUTPUT);
  pinMode(19, OUTPUT);
  pinMode(38, OUTPUT);
  pinMode(21, OUTPUT);
  pinMode(40, OUTPUT);
  pinMode(39, OUTPUT);

  //Print the wakeup reason for ESP32
  print_wakeup_reason();
  //First we configure the wake up source
  esp_sleep_enable_ext0_wakeup(GPIO_NUM_2, 0); //1 = High, 0 = Low

  //Go to sleep now
  //  Serial.println("Going to sleep now");
  //  esp_deep_sleep_start();

  //SD卡电源
  pinMode(42, OUTPUT);
  digitalWrite(42, HIGH);

  // Create the BLE Device
  BLEDevice::init("CrowPanel5-79");
  // 创建蓝牙服务器
  pServer = BLEDevice::createServer();
  pServer->setCallbacks(new MyServerCallbacks());
  // 创建广播服务的UUID
  pService = pServer->createService(SERVICE_UUID);
  //  //创建广播服务的UUID
  pCharacteristic = pService->createCharacteristic(CHARACTERISTIC_UUID_TX, BLECharacteristic::PROPERTY_NOTIFY);
  pCharacteristic->addDescriptor(new BLE2902());
  BLECharacteristic *pCharacteristic = pService->createCharacteristic(CHARACTERISTIC_UUID_RX, BLECharacteristic::PROPERTY_WRITE);
  pCharacteristic->setCallbacks(new MyCallbacks());
  //  pServer->getAdvertising()->start();

  EPD_GPIOInit();
  Paint_NewImage(ImageBW, EPD_W, EPD_H, Rotation, WHITE);
  Paint_Clear(WHITE);

  /************************快刷清屏工作在局刷模式************************/
  EPD_FastMode1Init();
  EPD_Display_Clear();
  EPD_Update();
  //  EPD_FastUpdate();
  //  EPD_Clear_R26A6H();

  //  EPD_Init();
  //  EPD_Display(gImage_boot_setup);
  //  EPD_Update();
  //  EPD_DeepSleep();


  //开机界面
  EPD_GPIOInit();
  EPD_FastMode1Init();
  // Factory boot splash removed; the OSRS dashboard is shown after startup.
  // Factory boot splash removed.

  //  EPD_FastMode1Init();
  //  EPD_Display_Clear();
  //  EPD_PartUpdate();
  //  EPD_Clear_R26A6H();

  EPD_GPIOInit();
  EPD_FastMode1Init();
  // Factory boot splash removed; the OSRS dashboard is shown after startup.
  //  EPD_PartUpdate();
  // Factory boot splash removed.

  //  EPD_FastMode1Init();
  //  EPD_Display_Clear();
  //  EPD_PartUpdate();
  //  EPD_Clear_R26A6H();

  EPD_GPIOInit();
  EPD_FastMode1Init();
  // Factory boot splash removed; the OSRS dashboard is shown after startup.
  //  EPD_PartUpdate();
  // Factory boot splash removed.


  prv_menu_pos = 0;
  peg_pos = 1;
  slide_pos = 0;
  three_interface_flag = 0;
  scenario_ctl = 0;
  scenario_ctl1 = 0;
  scenario_ctl2 = 0;
  scenario_ctl3 = 0;
  scenario_ctl4 = 0;

  osrsApiReset(dashboard_stats);
  dashboard_request_ok = false;
  if (connect_osrs_wifi())
  {
    osrsUpdateWiseOldMan(CONFIG_OSRS_PLAYER);
    wiseOldManLastUpdate = millis();
    dashboard_request_ok = osrsFetchDashboard(CONFIG_OSRS_PLAYER, dashboard_stats);
    dashboard_stats.dropTrackerOk = osrsFetchDropTrackerSummary(
        CONFIG_OSRS_PLAYER, CONFIG_DROPTRACKER_API_KEY,
        dashboard_stats.weeklyLootValue, dashboard_stats.latestAchievement,
        sizeof(dashboard_stats.latestAchievement));
    osrsFetchWiseOldManLatestRecord(CONFIG_OSRS_PLAYER,
                                     dashboard_stats.latestRecord,
                                     sizeof(dashboard_stats.latestRecord));
    youtube_api_ok = osrsFetchYoutubeLatest(CONFIG_YOUTUBE_API_KEY,
                                             CONFIG_YOUTUBE_CHANNEL_HANDLES,
                                             CONFIG_YOUTUBE_CHANNEL_COUNT,
                                             youtube_video);
  }
  else
  {
    strncpy(dashboard_stats.playerName, CONFIG_OSRS_PLAYER, sizeof(dashboard_stats.playerName) - 1);
  }
  show_osrs_dashboard(dashboard_stats, dashboard_request_ok);
  xTaskCreatePinnedToCore(api_refresh_task, "osrs_api", 16384, nullptr, 1,
                          &api_refresh_task_handle, 0);
  dashboard_mode = true;
  test_flag = false;

}

void draw_navigation_icons()
{
  const uint16_t x = 780;
  EPD_DrawLine(770, 0, 770, EPD_H - 1, BLACK);

  // Top physical button: small version of the supplied filled house SVG.
  draw_filled_house(x, 64, 16);

  DashboardScreen previousScreen = dashboard_screen == DASHBOARD_HOME
      ? DASHBOARD_DEBUG
      : static_cast<DashboardScreen>(dashboard_screen - 1);
  DashboardScreen nextScreen = dashboard_screen == DASHBOARD_DEBUG
      ? DASHBOARD_HOME
      : static_cast<DashboardScreen>(dashboard_screen + 1);
  auto iconForScreen = [](DashboardScreen screen) -> uint8_t {
    switch (screen)
    {
      case DASHBOARD_HOME: return PAGE_ICON_HOME;
      case DASHBOARD_XP: return PAGE_ICON_XP;
      case DASHBOARD_LOOT: return PAGE_ICON_BOSS;
      case DASHBOARD_ACHIEVEMENT: return PAGE_ICON_ACHIEVEMENT;
      default: return PAGE_ICON_DEBUG;
    }
  };

  // Rotary up/down: small silhouettes for the pages they will open.
  draw_navigation_page_icon(iconForScreen(previousScreen), x, 92);

  // Rotary click is only available for XP-range and boss-page selection.
  if (dashboard_screen == DASHBOARD_XP || dashboard_screen == DASHBOARD_LOOT)
    EPD_DrawCircle(x, 140, 6, BLACK, 1);

  draw_navigation_page_icon(iconForScreen(nextScreen), x, 176);

  // Bottom physical button: native raster equivalent of refresh-cw.svg.
  EPD_DrawLine(x - 6, 216, x - 6, 214, BLACK);
  EPD_DrawLine(x - 6, 214, x - 4, 211, BLACK);
  EPD_DrawLine(x - 4, 211, x - 1, 209, BLACK);
  EPD_DrawLine(x - 1, 209, x + 3, 209, BLACK);
  EPD_DrawLine(x + 3, 209, x + 6, 211, BLACK);
  EPD_DrawLine(x + 6, 211, x + 6, 214, BLACK);
  EPD_DrawLine(x + 6, 214, x + 3, 212, BLACK);
  EPD_DrawLine(x + 6, 214, x + 3, 216, BLACK);
  EPD_DrawLine(x + 6, 216, x + 6, 218, BLACK);
  EPD_DrawLine(x + 6, 218, x + 4, 221, BLACK);
  EPD_DrawLine(x + 4, 221, x + 1, 223, BLACK);
  EPD_DrawLine(x + 1, 223, x - 3, 223, BLACK);
  EPD_DrawLine(x - 3, 223, x - 6, 221, BLACK);
  EPD_DrawLine(x - 6, 221, x - 6, 218, BLACK);
  EPD_DrawLine(x - 6, 218, x - 3, 220, BLACK);
  EPD_DrawLine(x - 6, 218, x - 3, 216, BLACK);
}

void draw_filled_house(uint16_t centerX, uint16_t topY, uint8_t size)
{
  // Native raster equivalent of house-fill.svg: a pitched roof, solid body,
  // and a white doorway cut out of the black silhouette.
  const uint16_t roofHeight = size / 3;
  const uint16_t bodyTop = topY + roofHeight - 1;
  const uint16_t bottomY = topY + size - 1;
  const uint16_t bodyHalfWidth = (size * 3) / 8;
  for (uint16_t y = topY; y <= bodyTop; y++)
  {
    const uint16_t roofHalfWidth = ((y - topY) * bodyHalfWidth) / roofHeight;
    EPD_DrawLine(centerX - roofHalfWidth, y, centerX + roofHalfWidth, y, BLACK);
  }
  EPD_DrawRectangle(centerX - bodyHalfWidth, bodyTop,
                    centerX + bodyHalfWidth, bottomY, BLACK, 1);
  const uint16_t doorHalfWidth = size >= 16 ? 2 : 1;
  const uint16_t doorTop = topY + (size * 2) / 3;
  EPD_DrawRectangle(centerX - doorHalfWidth, doorTop,
                    centerX + doorHalfWidth, bottomY, WHITE, 1);
}

void draw_filled_leaf(uint16_t centerX, uint16_t topY, uint8_t size)
{
  // Native raster equivalent of leaf-fill.svg.
  const int16_t halfSize = size / 2;
  for (uint16_t row = 0; row < size; row++)
  {
    const int16_t diagonal = halfSize -
        (static_cast<int16_t>(row) * (size - 1)) / (size - 1);
    const int16_t halfWidth = row <= size / 2
        ? (static_cast<int16_t>(row) * halfSize) / (size / 2)
        : ((static_cast<int16_t>(size - 1) - row) * halfSize) /
          (size - 1 - size / 2);
    EPD_DrawLine(centerX + diagonal - halfWidth, topY + row,
                 centerX + diagonal + halfWidth, topY + row, BLACK);
  }
}

void draw_navigation_page_icon(uint8_t icon, uint16_t x, uint16_t topY)
{
  if (icon == PAGE_ICON_HOME)
  {
    draw_filled_house(x, topY, 12);
  }
  else if (icon == PAGE_ICON_XP)
  {
    draw_filled_leaf(x, topY, 12);
  }
  else if (icon == PAGE_ICON_BOSS)
  {
    // Small filled sword silhouette.
    EPD_DrawLine(x + 5, topY, x + 7, topY, BLACK);
    EPD_DrawLine(x + 3, topY + 1, x + 7, topY + 1, BLACK);
    EPD_DrawLine(x + 2, topY + 2, x + 6, topY + 2, BLACK);
    EPD_DrawLine(x + 1, topY + 3, x + 5, topY + 3, BLACK);
    EPD_DrawLine(x, topY + 4, x + 4, topY + 4, BLACK);
    EPD_DrawLine(x - 1, topY + 5, x + 3, topY + 5, BLACK);
    EPD_DrawRectangle(x - 6, topY + 6, x + 1, topY + 7, BLACK, 1);
    EPD_DrawLine(x - 2, topY + 8, x + 2, topY + 8, BLACK);
    EPD_DrawRectangle(x, topY + 6, x + 2, topY + 9, BLACK, 1);
  }
  else if (icon == PAGE_ICON_ACHIEVEMENT)
  {
    // Small filled trophy silhouette.
    EPD_DrawRectangle(x - 4, topY + 2, x + 4, topY + 6, BLACK, 1);
    EPD_DrawLine(x - 6, topY + 2, x - 5, topY + 5, BLACK);
    EPD_DrawLine(x + 5, topY + 2, x + 6, topY + 5, BLACK);
    EPD_DrawRectangle(x - 1, topY + 6, x + 1, topY + 9, BLACK, 1);
    EPD_DrawRectangle(x - 4, topY + 9, x + 4, topY + 10, BLACK, 1);
  }
  else
  {
    // Small filled bug silhouette.
    EPD_DrawCircle(x, topY + 5, 4, BLACK, 1);
    EPD_DrawLine(x, topY + 1, x, topY + 9, WHITE);
    EPD_DrawLine(x - 4, topY + 3, x - 7, topY + 2, BLACK);
    EPD_DrawLine(x - 4, topY + 5, x - 7, topY + 5, BLACK);
    EPD_DrawLine(x - 4, topY + 7, x - 7, topY + 8, BLACK);
    EPD_DrawLine(x + 4, topY + 3, x + 7, topY + 2, BLACK);
    EPD_DrawLine(x + 4, topY + 5, x + 7, topY + 5, BLACK);
    EPD_DrawLine(x + 4, topY + 7, x + 7, topY + 8, BLACK);
  }
}

void draw_page_icon(uint8_t icon)
{
  const uint16_t x = 30;

  if (icon == PAGE_ICON_HOME)
  {
    draw_filled_house(x, 15, 20);
  }
  else if (icon == PAGE_ICON_XP)
  {
    draw_filled_leaf(x, 15, 20);
  }
  else if (icon == PAGE_ICON_BOSS)
  {
    // Filled sword silhouette based on sword-fill.svg.
    EPD_DrawLine(x + 8, 15, x + 10, 17, BLACK);
    EPD_DrawLine(x + 6, 16, x + 10, 20, BLACK);
    EPD_DrawLine(x + 4, 18, x + 9, 23, BLACK);
    EPD_DrawLine(x + 2, 20, x + 8, 26, BLACK);
    EPD_DrawLine(x, 22, x + 6, 28, BLACK);
    EPD_DrawLine(x - 2, 24, x + 4, 30, BLACK);
    EPD_DrawLine(x - 4, 26, x + 2, 32, BLACK);
    EPD_DrawLine(x - 6, 28, x, 34, BLACK);
    EPD_DrawRectangle(x - 9, 29, x - 2, 31, BLACK, 1);
    EPD_DrawLine(x - 4, 33, x + 1, 33, BLACK);
    EPD_DrawRectangle(x - 1, 31, x + 1, 35, BLACK, 1);
  }
  else if (icon == PAGE_ICON_ACHIEVEMENT)
  {
    // Filled trophy silhouette based on trophy-fill.svg.
    EPD_DrawRectangle(x - 6, 17, x + 6, 23, BLACK, 1);
    EPD_DrawLine(x - 9, 17, x - 9, 21, BLACK);
    EPD_DrawLine(x - 9, 21, x - 6, 24, BLACK);
    EPD_DrawLine(x + 9, 17, x + 9, 21, BLACK);
    EPD_DrawLine(x + 9, 21, x + 6, 24, BLACK);
    EPD_DrawRectangle(x - 2, 23, x + 2, 31, BLACK, 1);
    EPD_DrawRectangle(x - 7, 31, x + 7, 34, BLACK, 1);
  }
  else
  {
    // Filled bug silhouette based on bug-fill.svg.
    EPD_DrawLine(x - 4, 17, x - 8, 14, BLACK);
    EPD_DrawLine(x + 4, 17, x + 8, 14, BLACK);
    EPD_DrawCircle(x, 25, 7, BLACK, 1);
    EPD_DrawLine(x, 18, x, 32, WHITE);
    EPD_DrawLine(x - 7, 21, x - 12, 19, BLACK);
    EPD_DrawLine(x - 7, 25, x - 13, 25, BLACK);
    EPD_DrawLine(x - 7, 29, x - 12, 32, BLACK);
    EPD_DrawLine(x + 7, 21, x + 12, 19, BLACK);
    EPD_DrawLine(x + 7, 25, x + 13, 25, BLACK);
    EPD_DrawLine(x + 7, 29, x + 12, 32, BLACK);
  }
}

void EPD_ShowStringBold(uint16_t x, uint16_t y, const char *text,
                        uint16_t size, uint16_t color)
{
  while (*text != '\0')
  {
    EPD_ShowCharBold(x, y, *text, size, color);
    text++;
    x += size / 2;
  }
}

void EPD_ShowLabelValue(uint16_t x, uint16_t y, const char *label,
                        const char *value, uint16_t size, uint16_t color)
{
  EPD_ShowStringBold(x, y, label, size, color);
  EPD_ShowString(x + (strlen(label) * size / 2), y, value, size, color);
}

void test_title()
{
//  EPD_GPIOInit();
  Paint_NewImage(ImageBW, EPD_W, EPD_H, Rotation, WHITE);
  Paint_Clear(WHITE);
  EPD_FastMode1Init();
  EPD_Display_Clear();
  EPD_Update();
  EPD_Clear_R26A6H();
  EPD_ShowString(310, 120, "Test Program", 24, BLACK);
  EPD_Display(ImageBW);
  EPD_PartUpdate();
  EPD_DeepSleep();
}
void key_test()
{
  char command[64] = {0};   //串口收到的命令
  char count = 0;           //命令的长度
  while (1)
  {
    while (Serial.available())
    {
      val = Serial.read();
      Serial.print("read key com data: ");
      Serial.print(val);
      Serial.println("");
      command[count] = val;
      count++;
    }
    if (command[0] == 'c')
    {
      Serial.println("EXIT key test");
      break;
    }

    if (digitalRead(HOME_KEY) == 0)
    {
      delay(100);
      if (digitalRead(HOME_KEY) == 0)
      {
        Serial.println("HOME_KEY");
      }
    }
    else if (digitalRead(EXIT_KEY) == 0)
    {
      delay(100);
      if (digitalRead(EXIT_KEY) == 0)
      {
        Serial.println("EXIT_KEY");
      }
    }
    else if (digitalRead(PRV_KEY) == 0)
    {
      delay(100);
      if (digitalRead(PRV_KEY) == 0)
      {
        Serial.println("PRV_KEY");
      }
    }
    else if (digitalRead(NEXT_KEY) == 0)
    {
      delay(100);
      if (digitalRead(NEXT_KEY) == 0)
      {
        Serial.println("NEXT_KEY");
      }
    }
    else if (digitalRead(OK_KEY) == 0)
    {
      delay(100);
      if (digitalRead(OK_KEY) == 0)
      {
        Serial.println("OK_KEY");
      }
    }
  }
}

void wifi_test()
{
  Serial.print("Connecting to Wi-Fi: ");
  Serial.println(CONFIG_WIFI_SSID);
  WiFi.begin(CONFIG_WIFI_SSID, CONFIG_WIFI_PASSWORD);

  int timeout = 0;
  while (WiFi.status() != WL_CONNECTED)
  {
    delay(500);
    Serial.print(".");
    timeout++;
    if (timeout == 40)
    {
      Serial.println("\nConnection timeout exit");
      Serial.println("EXIT WIFI test");
      return;
    }
  }

  Serial.println("\nWiFi connected");
  Serial.print("IP address: ");
  Serial.println(WiFi.localIP());
  Serial.println("EXIT WIFI test");
}

void osrs_api_test()
{
  if (WiFi.status() != WL_CONNECTED)
  {
    Serial.println("OSRS API test: connect Wi-Fi first with command A");
    return;
  }

  OsrsPlayerStats stats;
  const bool requestOk = osrsFetchDashboard(CONFIG_OSRS_PLAYER, stats);
  Serial.printf("OSRS API test: %s\n", requestOk ? "PASS" : "FAIL");
  Serial.printf("Player: %s\n", stats.playerName);
  Serial.printf("Hiscores: %s | Wise Old Man: %s\n",
                stats.hiscoresOk ? "OK" : "FAIL",
                stats.wiseOldManOk ? "OK" : "FAIL");
  Serial.printf("Overall: level %d, XP %ld, rank %ld\n",
                stats.overallLevel, stats.overallXp, stats.overallRank);
  Serial.printf("Combat: %d | EHP: %.2f | EHB: %.2f\n",
                stats.combatLevel, stats.ehp, stats.ehb);
  show_osrs_dashboard(stats, requestOk);
}

bool connect_osrs_wifi()
{
  if (WiFi.status() == WL_CONNECTED)
  {
    return true;
  }

  Serial.print("Connecting to Wi-Fi: ");
  Serial.println(CONFIG_WIFI_SSID);
  WiFi.begin(CONFIG_WIFI_SSID, CONFIG_WIFI_PASSWORD);

  for (int attempt = 0; attempt < 40; ++attempt)
  {
    if (WiFi.status() == WL_CONNECTED)
    {
      Serial.print("Wi-Fi connected: ");
      Serial.println(WiFi.localIP());
      return true;
    }
    delay(500);
    Serial.print(".");
  }

  Serial.println("\nWi-Fi connection timed out");
  return false;
}

void refresh_dashboard_data()
{
  dashboard_request_ok = false;
  if (!connect_osrs_wifi()) return;

  osrsUpdateWiseOldMan(CONFIG_OSRS_PLAYER);
  wiseOldManLastUpdate = millis();
  dashboard_request_ok = osrsFetchDashboard(CONFIG_OSRS_PLAYER, dashboard_stats);
  dashboard_stats.dropTrackerOk = osrsFetchDropTrackerSummary(
      CONFIG_OSRS_PLAYER, CONFIG_DROPTRACKER_API_KEY,
      dashboard_stats.weeklyLootValue, dashboard_stats.latestAchievement,
      sizeof(dashboard_stats.latestAchievement));
  osrsFetchWiseOldManLatestRecord(CONFIG_OSRS_PLAYER,
                                  dashboard_stats.latestRecord,
                                  sizeof(dashboard_stats.latestRecord));
  youtube_api_ok = osrsFetchYoutubeLatest(CONFIG_YOUTUBE_API_KEY,
                                           CONFIG_YOUTUBE_CHANNEL_HANDLES,
                                           CONFIG_YOUTUBE_CHANNEL_COUNT,
                                           youtube_video);
}

void refresh_current_dashboard()
{
  request_api_refresh(dashboard_screen, true);
  show_current_dashboard_screen();
}

void show_current_dashboard_screen()
{
  if (dashboard_screen == DASHBOARD_HOME)
    show_osrs_dashboard(dashboard_stats, dashboard_request_ok);
  else if (dashboard_screen == DASHBOARD_XP)
    show_xp_graph();
  else if (dashboard_screen == DASHBOARD_LOOT)
    show_loot_screen();
  else if (dashboard_screen == DASHBOARD_ACHIEVEMENT)
    show_achievement_screen();
  else
    show_debug_screen();
}

void request_api_refresh(DashboardScreen screen, bool force)
{
  bool cached = false;
  if (screen == DASHBOARD_HOME)
    cached = dashboard_request_ok;
  else if (screen == DASHBOARD_XP)
    cached = xp_cache_ok[static_cast<size_t>(xp_graph_range)];
  else if (screen == DASHBOARD_LOOT)
    cached = loot_cache_valid;
  else if (screen == DASHBOARD_ACHIEVEMENT)
    cached = achievement_cache_valid;
  else
    cached = debug_cache_valid;

  if (force || !cached)
  {
    portENTER_CRITICAL(&api_request_mux);
    api_refresh_requests |= (1UL << static_cast<uint8_t>(screen));
    portEXIT_CRITICAL(&api_request_mux);
  }
}

void api_refresh_task(void *parameter)
{
  (void)parameter;
  for (;;)
  {
    portENTER_CRITICAL(&api_request_mux);
    const uint32_t requests = api_refresh_requests;
    api_refresh_requests = 0;
    portEXIT_CRITICAL(&api_request_mux);
    if (requests == 0)
    {
      vTaskDelay(pdMS_TO_TICKS(100));
      continue;
    }

    for (uint8_t screen = 0; screen < DASHBOARD_SCREEN_COUNT; screen++)
    {
      if ((requests & (1UL << screen)) == 0) continue;
      const DashboardScreen requestedScreen = static_cast<DashboardScreen>(screen);
      if (requestedScreen == DASHBOARD_HOME)
      {
        refresh_dashboard_data();
      }
      else if (requestedScreen == DASHBOARD_XP)
      {
        load_xp_graph(true);
      }
      else if (requestedScreen == DASHBOARD_LOOT)
      {
        const size_t selectedBoss = boss_page_index;
        load_loot_screen(true);
        if (boss_page_count > 0)
          boss_page_index = selectedBoss < boss_page_count ? selectedBoss : boss_page_count - 1;
      }
      else if (requestedScreen == DASHBOARD_ACHIEVEMENT)
      {
        load_achievement_screen(true);
      }
      else
      {
        refresh_dashboard_data();
        load_debug_screen(true);
      }
      wiseOldManLastUpdate = millis();
      api_redraw_requested = true;
    }
  }
}

void show_osrs_dashboard(const OsrsPlayerStats &stats, bool requestOk)
{
  char line[64];

  Paint_NewImage(ImageBW, EPD_W, EPD_H, Rotation, WHITE);
  Paint_Clear(WHITE);
  EPD_FastMode1Init();
  EPD_Display_Clear();
  EPD_Update();
  EPD_Clear_R26A6H();

  snprintf(line, sizeof(line), "Welcome %s!", stats.playerName);
  draw_page_icon(PAGE_ICON_HOME);
  EPD_ShowString(50, 12, line, 24, BLACK);
  EPD_DrawLine(20, 42, 760, 42, BLACK);
  snprintf(line, sizeof(line), "%d", stats.overallLevel);
  EPD_ShowLabelValue(20, 58, "Total level: ", line, 16, BLACK);
  snprintf(line, sizeof(line), "%ld", stats.weeklyXp);
  EPD_ShowLabelValue(270, 58, "XP this week: ", line, 16, BLACK);
  snprintf(line, sizeof(line), "%.1f", stats.weeklyEhp);
  EPD_ShowLabelValue(545, 58, "EHP this week: ", line, 16, BLACK);
  snprintf(line, sizeof(line), "%ld", stats.totalBossKills);
  EPD_ShowLabelValue(20, 90, "Total boss kills: ", line, 16, BLACK);
  snprintf(line, sizeof(line), "%ld gp", stats.weeklyLootValue);
  EPD_ShowLabelValue(270, 90, "Loot this week: ", line, 16, BLACK);

  EPD_DrawLine(20, 120, 760, 120, BLACK);
  EPD_ShowStringBold(20, 132, "A new video for you!", 16, BLACK);
  if (youtube_api_ok)
  {
    char videoLine[80];
    snprintf(videoLine, sizeof(videoLine), "%.24s: %.45s", youtube_video.channelName,
             youtube_video.title);
    EPD_ShowString(20, 156, videoLine, 16, BLACK);
    char releaseDate[11] = {0};
    strncpy(releaseDate, youtube_video.publishedAt, sizeof(releaseDate) - 1);
    snprintf(videoLine, sizeof(videoLine), "Released: %s", releaseDate);
    EPD_ShowString(20, 180, videoLine, 16, BLACK);
  }
  else
  {
    EPD_ShowString(20, 156, "No YouTube video available", 16, BLACK);
  }
  EPD_ShowLabelValue(20, 210, "Latest personal best: ",
                     stats.latestAchievement[0] != '\0' ?
                     stats.latestAchievement : "Unavailable", 16, BLACK);
  EPD_ShowLabelValue(20, 234, "Latest record: ",
                     stats.latestRecord[0] != '\0' ?
                     stats.latestRecord : "Unavailable", 16, BLACK);
  draw_navigation_icons();

  EPD_Display(ImageBW);
  EPD_PartUpdate();
  EPD_DeepSleep();
}

void load_xp_graph(bool force)
{
  const size_t cacheIndex = static_cast<size_t>(xp_graph_range);
  if (!force && xp_cache_ok[cacheIndex])
  {
    memcpy(xp_points, xp_cache[cacheIndex], sizeof(xp_points));
    xp_point_count = xp_cache_count[cacheIndex];
    xp_history_ok = true;
    return;
  }

  xp_point_count = 0;
  xp_history_ok = false;
  const char *period = "week";
  size_t targetPoints = 7;
  if (xp_graph_range == XP_WEEKLY_TWO_MONTHS)
  {
    period = "two-months";
    targetPoints = 9;
  }
  else if (xp_graph_range == XP_MONTHLY_YEAR)
  {
    period = "year";
    targetPoints = 12;
  }
  if (WiFi.status() == WL_CONNECTED)
  {
    xp_history_ok = osrsFetchXpTimeline(CONFIG_OSRS_PLAYER, period,
                                         xp_points, 64, xp_point_count);
    if (xp_history_ok && xp_point_count > targetPoints)
    {
      for (size_t i = 0; i < targetPoints; i++)
      {
        const size_t sourceIndex = (i * (xp_point_count - 1)) / (targetPoints - 1);
        xp_points[i] = xp_points[sourceIndex];
      }
      xp_point_count = targetPoints;
    }
    if (xp_history_ok)
    {
      memcpy(xp_cache[cacheIndex], xp_points, sizeof(xp_points));
      xp_cache_count[cacheIndex] = xp_point_count;
      xp_cache_ok[cacheIndex] = true;
    }
  }
}

void show_xp_graph()
{
  char line[64];
  const char *rangeName = "DAILY / 7 DAYS";
  if (xp_graph_range == XP_WEEKLY_TWO_MONTHS) rangeName = "WEEKLY / 2 MONTHS";
  else if (xp_graph_range == XP_MONTHLY_YEAR) rangeName = "MONTHLY / 1 YEAR";

  Paint_NewImage(ImageBW, EPD_W, EPD_H, Rotation, WHITE);
  Paint_Clear(WHITE);
  EPD_FastMode1Init();
  EPD_Display_Clear();
  EPD_Update();
  EPD_Clear_R26A6H();
  draw_page_icon(PAGE_ICON_XP);
  EPD_ShowString(50, 12, "XP PROGRESSION", 24, BLACK);
  EPD_ShowStringBold(500, 16, rangeName, 16, BLACK);
  EPD_DrawLine(20, 42, 760, 42, BLACK);

  // Keep the plot centered in the content area, leave a left margin for the
  // XP range labels, and leave room below it for dates.
  const uint16_t left = 100, top = 82, right = 700, bottom = 198;
  EPD_DrawLine(left, top, left, bottom, BLACK);
  EPD_DrawLine(left + 1, top, left + 1, bottom, BLACK);
  EPD_DrawLine(left, bottom, right, bottom, BLACK);
  EPD_DrawLine(left, bottom - 1, right, bottom - 1, BLACK);
  // Axis arrowheads show the direction of time and increasing XP.
  EPD_DrawLine(left, top, left - 5, top + 7, BLACK);
  EPD_DrawLine(left, top, left + 6, top + 7, BLACK);
  EPD_DrawLine(right, bottom, right - 7, bottom - 5, BLACK);
  EPD_DrawLine(right, bottom, right - 7, bottom + 5, BLACK);
  if (!xp_history_ok || xp_point_count == 0)
  {
    EPD_ShowString(230, 125, "NO WISE OLD MAN HISTORY", 16, BLACK);
  }
  else
  {
    long minXp = xp_points[0].xp, maxXp = xp_points[0].xp;
    for (size_t i = 1; i < xp_point_count; i++)
    {
      if (xp_points[i].xp < minXp) minXp = xp_points[i].xp;
      if (xp_points[i].xp > maxXp) maxXp = xp_points[i].xp;
    }
    if (maxXp == minXp) maxXp = minXp + 1;
    snprintf(line, sizeof(line), "%ld", maxXp);
    EPD_ShowString(20, top - 4, line, 16, BLACK);
    snprintf(line, sizeof(line), "%ld", minXp);
    EPD_ShowString(20, bottom - 8, line, 16, BLACK);
    for (size_t i = 1; i < xp_point_count; i++)
    {
      const uint16_t x1 = left + ((right - left) * (i - 1)) / (xp_point_count - 1);
      const uint16_t x2 = left + ((right - left) * i) / (xp_point_count - 1);
      const uint16_t y1 = bottom - ((bottom - top) * (xp_points[i - 1].xp - minXp)) / (maxXp - minXp);
      const uint16_t y2 = bottom - ((bottom - top) * (xp_points[i].xp - minXp)) / (maxXp - minXp);
      EPD_DrawLine(x1, y1, x2, y2, BLACK);
    }
    EPD_ShowString(20, 48, "XP totals over time", 16, BLACK);

    char startDate[11] = {0};
    char endDate[11] = {0};
    strncpy(startDate, xp_points[0].date, sizeof(startDate) - 1);
    strncpy(endDate, xp_points[xp_point_count - 1].date, sizeof(endDate) - 1);
    EPD_ShowString(left, 204, startDate, 16, BLACK);
    const uint16_t endDateX = right - (strlen(endDate) * 8);
    EPD_ShowString(endDateX, 204, endDate, 16, BLACK);

    const long xpGained = maxXp - minXp;
    const char *summaryLabel = "Total XP gained this week: ";
    if (xp_graph_range == XP_WEEKLY_TWO_MONTHS)
      summaryLabel = "Total XP gained over two months: ";
    else if (xp_graph_range == XP_MONTHLY_YEAR)
      summaryLabel = "Total XP gained this year: ";
    snprintf(line, sizeof(line), "%s%ld", summaryLabel, xpGained);
    const uint16_t summaryWidth = strlen(line) * 8;
    const uint16_t summaryX = summaryWidth < 740 ? (740 - summaryWidth) / 2 : 20;
    EPD_ShowStringBold(summaryX, 228, summaryLabel, 16, BLACK);
    EPD_ShowString(summaryX + (strlen(summaryLabel) * 8), 228,
                   line + strlen(summaryLabel), 16, BLACK);
  }
  draw_navigation_icons();
  EPD_Display(ImageBW);
  EPD_PartUpdate();
  EPD_DeepSleep();
}

void load_loot_screen(bool force)
{
  if (!force && loot_cache_valid) return;
  boss_page_count = 0;
  boss_page_index = 0;
  latest_drop_count = 0;
  droptracker_ok = osrsFetchLatestDrops(CONFIG_OSRS_PLAYER,
                                       CONFIG_DROPTRACKER_API_KEY,
                                       latest_drops, 16, latest_drop_count);
  // Refresh Wise Old Man before reading boss KC so recent kills are included.
  if (WiFi.status() == WL_CONNECTED)
  {
    osrsUpdateWiseOldMan(CONFIG_OSRS_PLAYER);
  }
  if (!droptracker_ok || latest_drop_count == 0)
  {
    loot_cache_valid = true;
    return;
  }

  for (size_t i = 0; i < latest_drop_count && boss_page_count < 3; i++)
  {
    bool alreadyAdded = false;
    for (size_t j = 0; j < boss_page_count; j++)
    {
      if (strcmp(boss_pages[j].bossName, latest_drops[i].bossName) == 0)
      {
        alreadyAdded = true;
        break;
      }
    }
    if (!alreadyAdded)
    {
      BossPage &page = boss_pages[boss_page_count++];
      memset(&page, 0, sizeof(page));
      strncpy(page.bossName, latest_drops[i].bossName, sizeof(page.bossName) - 1);
      page.bossName[sizeof(page.bossName) - 1] = '\0';
      page.bossId = latest_drops[i].bossId;
      page.latestTimestamp = latest_drops[i].receivedAt;
    }
  }

  for (size_t pageIndex = 0; pageIndex < boss_page_count; pageIndex++)
  {
    BossPage &page = boss_pages[pageIndex];
    char metric[32] = {0};
    size_t metricLength = 0;
    for (const char *p = page.bossName;
         *p != '\0' && metricLength < sizeof(metric) - 1; p++)
    {
      const char c = *p;
      if ((c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9'))
      {
        metric[metricLength++] = (c >= 'A' && c <= 'Z') ? (c + ('a' - 'A')) : c;
      }
      else if (metricLength > 0 && metric[metricLength - 1] != '_')
      {
        metric[metricLength++] = '_';
      }
    }
    while (metricLength > 0 && metric[metricLength - 1] == '_')
      metric[--metricLength] = '\0';
    page.statsOk = osrsFetchBossStats(CONFIG_OSRS_PLAYER, metric, page.stats);
    wiki_api_ok = osrsEnrichDropRates(page.bossName, latest_drops, latest_drop_count) || wiki_api_ok;
    if (page.statsOk)
    {
      long observedLootKills = 0;
      long observedTimestamps[16] = {0};
      size_t observedTimestampCount = 0;
      for (size_t i = 0; i < latest_drop_count; i++)
      {
        if (strcmp(latest_drops[i].bossName, page.bossName) != 0) continue;
        bool alreadyCounted = false;
        for (size_t j = 0; j < observedTimestampCount; j++)
        {
          if (observedTimestamps[j] == latest_drops[i].receivedAt)
          {
            alreadyCounted = true;
            break;
          }
        }
        if (!alreadyCounted && observedTimestampCount < 16)
        {
          observedTimestamps[observedTimestampCount++] = latest_drops[i].receivedAt;
          observedLootKills++;
        }
      }
      // DropTracker can see a kill before the next Hiscores/WOM snapshot.
      if (observedLootKills > page.stats.weeklyKills)
        page.stats.weeklyKills = observedLootKills;
      update_dry_run(pageIndex);
    }
  }
  loot_cache_valid = true;
}

void update_dry_run(size_t pageIndex)
{
  BossPage &page = boss_pages[pageIndex];
  if (!page.statsOk || latest_drop_count == 0) return;

  char key[15];
  snprintf(key, sizeof(key), "r%ld", page.bossId);
  Preferences preferences;
  preferences.begin("osrs", false);
  long lastRareKc = preferences.getLong(key, -1);
  bool latestKillWasRare = false;
  for (size_t i = 0; i < latest_drop_count; i++)
  {
    if (strcmp(latest_drops[i].bossName, page.bossName) == 0 &&
        latest_drops[i].receivedAt == page.latestTimestamp && latest_drops[i].isRare)
    {
      latestKillWasRare = true;
      break;
    }
  }
  if (latestKillWasRare)
  {
    lastRareKc = page.stats.kills;
    preferences.putLong(key, lastRareKc);
  }
  preferences.end();

  // Before the first rare is observed locally, use the boss's total KC.
  if (lastRareKc < 0) lastRareKc = 0;
  page.dryRunKc = page.stats.kills - lastRareKc;
  if (page.dryRunKc < 0) page.dryRunKc = 0;
}

void show_loot_screen()
{
  char line[64];
  Paint_NewImage(ImageBW, EPD_W, EPD_H, Rotation, WHITE);
  Paint_Clear(WHITE);
  EPD_FastMode1Init();
  EPD_Display_Clear();
  EPD_Update();
  EPD_Clear_R26A6H();
  if (!droptracker_ok || latest_drop_count == 0)
  {
    draw_page_icon(PAGE_ICON_BOSS);
    EPD_ShowString(50, 12, "LAST BOSS LOOT", 24, BLACK);
    EPD_DrawLine(20, 42, 760, 42, BLACK);
    EPD_ShowString(245, 125, "NO DROPTRACKER DATA", 16, BLACK);
  }
  else
  {
    BossPage &page = boss_pages[boss_page_index];
    draw_page_icon(PAGE_ICON_BOSS);
    EPD_ShowString(50, 12, page.bossName, 24, BLACK);
    EPD_DrawLine(20, 42, 760, 42, BLACK);
    if (page.statsOk)
    {
      snprintf(line, sizeof(line), "%ld", page.stats.kills);
      EPD_ShowLabelValue(20, 50, "Total KC: ", line, 16, BLACK);
      snprintf(line, sizeof(line), "%ld", page.stats.weeklyKills);
      EPD_ShowLabelValue(300, 50, "Week KC: ", line, 16, BLACK);
      snprintf(line, sizeof(line), "%.1f", page.stats.ehb);
      EPD_ShowLabelValue(430, 50, "EHB: ", line, 16, BLACK);
      snprintf(line, sizeof(line), "%ld", page.stats.rank);
      EPD_ShowLabelValue(300, 74, "Rank: ", line, 16, BLACK);
      snprintf(line, sizeof(line), "%+ld", page.stats.rankChange);
      EPD_ShowLabelValue(430, 74, "Change: ", line, 16, BLACK);
      snprintf(line, sizeof(line), "%ld KC", page.dryRunKc);
      EPD_ShowLabelValue(560, 74, "Dry: ", line, 16, BLACK);
    }
    EPD_DrawLine(20, 98, 760, 98, BLACK);
    EPD_ShowStringBold(20, 106, "Latest tracked loot", 16, BLACK);
    EPD_ShowStringBold(20, 130, "Qty", 16, BLACK);
    EPD_ShowStringBold(80, 130, "Item", 16, BLACK);
    EPD_ShowStringBold(400, 130, "Drop rate", 16, BLACK);
    EPD_ShowStringBold(650, 130, "Value", 16, BLACK);
    uint16_t y = 154;
    long batchValue = 0;
    for (size_t i = 0; i < latest_drop_count && y < 220; i++)
    {
      if (strcmp(latest_drops[i].bossName, page.bossName) != 0 ||
          latest_drops[i].receivedAt != page.latestTimestamp) continue;
      snprintf(line, sizeof(line), "%ld", latest_drops[i].quantity);
      EPD_ShowString(20, y, line, 16, BLACK);
      EPD_ShowString(80, y, latest_drops[i].itemName, 16, BLACK);
      EPD_ShowString(400, y, latest_drops[i].dropRate, 16, BLACK);
      snprintf(line, sizeof(line), "%ld gp", latest_drops[i].totalValue);
      EPD_ShowString(650, y, line, 16, BLACK);
      batchValue += latest_drops[i].totalValue;
      y += 24;
    }
    snprintf(line, sizeof(line), "%ld gp", batchValue);
    EPD_ShowStringBold(500, 224, "Kill loot total:", 16, BLACK);
    EPD_ShowString(650, 224, line, 16, BLACK);
  }
  draw_navigation_icons();
  EPD_Display(ImageBW);
  EPD_PartUpdate();
  EPD_DeepSleep();
}

void load_debug_screen(bool force)
{
  if (!force && debug_cache_valid) return;
  wiki_api_ok = osrsCheckWiki();
  debug_cache_valid = true;
}

void load_achievement_screen(bool force)
{
  if (!force && achievement_cache_valid) return;
  OsrsAchievementProgress newProgress[5];
  OsrsCompletedAchievement newCompleted[3];
  size_t newProgressCount = 0;
  size_t newCompletedCount = 0;
  size_t newTotalCount = 0;
  size_t newCompletedTotal = 0;
  const bool requestOk = osrsFetchAchievements(
      CONFIG_OSRS_PLAYER, newProgress, 5, newProgressCount,
      newCompleted, 3, newCompletedCount,
      newTotalCount, newCompletedTotal);
  if (requestOk)
  {
    memcpy(achievement_progress, newProgress, sizeof(achievement_progress));
    memcpy(completed_achievements, newCompleted, sizeof(completed_achievements));
    achievement_progress_count = newProgressCount;
    completed_achievement_count = newCompletedCount;
    total_achievement_count = newTotalCount;
    completed_achievement_total = newCompletedTotal;
    achievement_cache_valid = true;
  }
  else if (!achievement_cache_valid)
  {
    achievement_progress_count = 0;
    completed_achievement_count = 0;
    total_achievement_count = 0;
    completed_achievement_total = 0;
  }
}

void show_achievement_screen()
{
  char line[80];
  Paint_NewImage(ImageBW, EPD_W, EPD_H, Rotation, WHITE);
  Paint_Clear(WHITE);
  EPD_FastMode1Init();
  EPD_Display_Clear();
  EPD_Update();
  EPD_Clear_R26A6H();
  draw_page_icon(PAGE_ICON_ACHIEVEMENT);
  EPD_ShowString(50, 12, "Achievements", 24, BLACK);
  EPD_DrawLine(20, 42, 760, 42, BLACK);
  EPD_ShowStringBold(330, 16, "Overall", 16, BLACK);
  const uint16_t overallBarWidth = 210;
  EPD_DrawRectangle(430, 12, 430 + overallBarWidth, 26, BLACK, 0);
  if (total_achievement_count > 0)
  {
    const uint16_t overallFill = (overallBarWidth - 2) * completed_achievement_total /
                                 total_achievement_count;
    if (overallFill > 0)
      EPD_DrawRectangle(431, 13, 431 + overallFill, 25, BLACK, 1);
    snprintf(line, sizeof(line), "%u%% (%u/%u)",
             static_cast<unsigned int>(100 * completed_achievement_total /
                                       total_achievement_count),
             static_cast<unsigned int>(completed_achievement_total),
             static_cast<unsigned int>(total_achievement_count));
  }
  else
  {
    snprintf(line, sizeof(line), "unknown");
  }
  EPD_ShowString(650, 16, line, 16, BLACK);
  EPD_ShowStringBold(20, 50, "Closest to completion", 16, BLACK);

  if (achievement_progress_count == 0)
  {
    EPD_ShowString(20, 82, "No achievement progress available", 16, BLACK);
  }
  else
  {
    for (size_t i = 0; i < achievement_progress_count; i++)
    {
      const uint16_t y = 72 + static_cast<uint16_t>(i * 18);
      char shortName[39] = {0};
      strncpy(shortName, achievement_progress[i].name, sizeof(shortName) - 1);
      EPD_ShowString(20, y, shortName, 16, BLACK);
      EPD_DrawRectangle(360, y - 2, 590, y + 12, BLACK, 0);
      const uint16_t fillWidth = (230 * achievement_progress[i].percent) / 100;
      if (fillWidth > 0) EPD_DrawRectangle(361, y - 1, 361 + fillWidth, y + 11, BLACK, 1);
      snprintf(line, sizeof(line), "%u%%", achievement_progress[i].percent);
      EPD_ShowString(610, y, line, 16, BLACK);
    }
  }

  EPD_DrawLine(20, 166, 760, 166, BLACK);
  EPD_ShowStringBold(20, 172, "Latest achievements", 16, BLACK);
  if (completed_achievement_count == 0)
  {
    EPD_ShowString(20, 194, "No completed achievements available", 16, BLACK);
  }
  else
  {
    for (size_t i = 0; i < completed_achievement_count; i++)
    {
      const uint16_t y = 194 + static_cast<uint16_t>(i * 18);
      snprintf(line, sizeof(line), "- %s", completed_achievements[i].name);
      EPD_ShowString(20, y, line, 16, BLACK);
      char date[11] = {0};
      strncpy(date, completed_achievements[i].completedAt, sizeof(date) - 1);
      EPD_ShowString(620, y, date, 16, BLACK);
    }
  }
  draw_navigation_icons();
  EPD_Display(ImageBW);
  EPD_PartUpdate();
  EPD_DeepSleep();
}

void show_debug_screen()
{
  Paint_NewImage(ImageBW, EPD_W, EPD_H, Rotation, WHITE);
  Paint_Clear(WHITE);
  EPD_FastMode1Init();
  EPD_Display_Clear();
  EPD_Update();
  EPD_Clear_R26A6H();
  draw_page_icon(PAGE_ICON_DEBUG);
  EPD_ShowString(50, 12, "API DEBUG", 24, BLACK);
  EPD_DrawLine(20, 42, 760, 42, BLACK);
  EPD_ShowStringBold(20, 64, "Jagex Hiscores", 16, BLACK);
  EPD_ShowString(300, 64, dashboard_stats.hiscoresOk ? "ONLINE" : "FAIL", 16, BLACK);
  EPD_ShowStringBold(20, 96, "Wise Old Man", 16, BLACK);
  EPD_ShowString(300, 96, dashboard_stats.wiseOldManOk ? "ONLINE" : "FAIL", 16, BLACK);
  EPD_ShowStringBold(20, 128, "DropTracker", 16, BLACK);
  EPD_ShowString(300, 128,
                 (dashboard_stats.dropTrackerOk || droptracker_ok) ? "ONLINE" : "FAIL",
                 16, BLACK);
  EPD_ShowStringBold(20, 160, "OSRS Wiki", 16, BLACK);
  EPD_ShowString(300, 160, wiki_api_ok ? "ONLINE" : "FAIL", 16, BLACK);
  EPD_ShowStringBold(20, 192, "YouTube", 16, BLACK);
  EPD_ShowString(300, 192, youtube_api_ok ? "ONLINE" : "FAIL", 16, BLACK);
  draw_navigation_icons();
  EPD_Display(ImageBW);
  EPD_PartUpdate();
  EPD_DeepSleep();
}

void handle_dashboard_key(uint8_t key)
{
  switch (key)
  {
    case 1:
      dashboard_screen = DASHBOARD_HOME;
      request_api_refresh(dashboard_screen, false);
      show_current_dashboard_screen();
      break;
    case 2:
      refresh_current_dashboard();
      break;
    case 3:
    case 4:
      if (key == 3)
        dashboard_screen = static_cast<DashboardScreen>(
            (dashboard_screen + DASHBOARD_SCREEN_COUNT - 1) % DASHBOARD_SCREEN_COUNT);
      else
        dashboard_screen = static_cast<DashboardScreen>(
            (dashboard_screen + 1) % DASHBOARD_SCREEN_COUNT);
      request_api_refresh(dashboard_screen, false);
      show_current_dashboard_screen();
      break;
    case 5:
      if (dashboard_screen == DASHBOARD_XP)
      {
        xp_graph_range = static_cast<XpGraphRange>((xp_graph_range + 1) % 3);
        request_api_refresh(dashboard_screen, false);
        show_xp_graph();
      }
      else if (dashboard_screen == DASHBOARD_LOOT)
      {
        if (boss_page_count > 0)
          boss_page_index = (boss_page_index + 1) % boss_page_count;
        show_loot_screen();
      }
      else if (dashboard_screen == DASHBOARD_ACHIEVEMENT)
      {
        request_api_refresh(dashboard_screen, true);
        show_achievement_screen();
      }
      else if (dashboard_screen == DASHBOARD_DEBUG)
      {
        request_api_refresh(dashboard_screen, true);
        show_debug_screen();
      }
      break;
    default:
      break;
  }
}

void ble_test()
{
  char command[64] = {0};   //串口收到的命令
  char count = 0;           //命令的长度
  // Create the BLE Device
  //  BLEDevice::init("CrowPanel-ESP32S3");
  //  // 创建蓝牙服务器
  //  BLEServer *pServer = BLEDevice::createServer();
  //  pServer->setCallbacks(new MyServerCallbacks());
  //  // 创建广播服务的UUID
  //  BLEService *pService = pServer->createService(SERVICE_UUID);
  //  //创建广播服务的UUID
  //  pCharacteristic = pService->createCharacteristic(CHARACTERISTIC_UUID_TX, BLECharacteristic::PROPERTY_NOTIFY);
  //  pCharacteristic->addDescriptor(new BLE2902());
  //  BLECharacteristic *pCharacteristic = pService->createCharacteristic(CHARACTERISTIC_UUID_RX, BLECharacteristic::PROPERTY_WRITE);
  //  pCharacteristic->setCallbacks(new MyCallbacks());
  // 开始蓝牙服务
  pService->start();
  // 开始广播
  pServer->getAdvertising()->start();
  Serial.println("Waiting a client connection to notify...");

  while (1)
  {
    while (Serial.available())
    {
      val = Serial.read();
      Serial.print("read ble com data: ");
      Serial.print(val);
      Serial.println("");
      command[count] = val;
      count++;
    }
    if (command[0] == 'b')
    {
      Serial.println("EXIT ble test");
      pServer->getAdvertising()->stop();//停止广播
      pService->stop();
      break;
    }

    if (deviceConnected) {//设备连接后，每秒钟发送txValue。
      memset(BLEbuf, 0, 32);
      memcpy(BLEbuf, (char*)"Hello BLE APP!", 32);
      pCharacteristic->setValue(BLEbuf);

      pCharacteristic->notify(); // Send the value to the app!
      Serial.print("*** Sent Value: ");
      Serial.print(BLEbuf);
      Serial.println(" ***");
    }
    delay(1000);
  }
}

//测试程序任务
void test_task()
{
  char command[64] = {0};   //串口收到的命令
  char count = 0;           //命令的长度
  while (Serial.available())
  {
    val = Serial.read();
    Serial.print("read com data: ");
    Serial.print(val);
    Serial.println("");
    command[count] = val;
    count++;
  }
  switch (command[0])
  {
    case 'T':
      Serial.println("Entry test");
      test_flag = true;
      test_title();
      break;
    case 'I':
      Serial.println("Exit test");
      test_flag = false;
      esp_restart();  //退出测试重启
      break;
    case 'U':
      if (test_flag == true)
      {
        Serial.println("Display test");
//        EPD_GPIOInit();
        Paint_NewImage(ImageBW, EPD_W, EPD_H, Rotation, WHITE);
        Paint_Clear(WHITE);
        EPD_FastMode1Init();
        EPD_Display_Clear();
        EPD_Update();
        EPD_Clear_R26A6H();
        EPD_ShowPicture(0, 0, 792, 272, gImage_image, WHITE); //显示一张图
        EPD_Display(ImageBW);
        EPD_PartUpdate();
        EPD_DeepSleep();
      }
      break;
    case 'u':
      if (test_flag == true)
      {
        Serial.println("Exit display test");
        test_title();
      }
      break;
    case 'C':
      if (test_flag == true)
      {
        Serial.println("Key test");
        key_test();
      }
      break;
    case 'P':
      if (test_flag == true)
      {
        Serial.println("GPIO test out high");
        //GPIO测试
        digitalWrite(8, HIGH);
        digitalWrite(3, HIGH);
        digitalWrite(14, HIGH);
        digitalWrite(9, HIGH);
        digitalWrite(16, HIGH);
        digitalWrite(15, HIGH);
        digitalWrite(18, HIGH);
        digitalWrite(17, HIGH);
        digitalWrite(20, HIGH);
        digitalWrite(19, HIGH);
        digitalWrite(38, HIGH);
        digitalWrite(21, HIGH);
        digitalWrite(40, HIGH);
        digitalWrite(39, HIGH);
      }
      break;
    case 'p':
      if (test_flag == true)
      {
        Serial.println("Exit gpio test out low");
        digitalWrite(8, LOW);
        digitalWrite(3, LOW);
        digitalWrite(14, LOW);
        digitalWrite(9, LOW);
        digitalWrite(16, LOW);
        digitalWrite(15, LOW);
        digitalWrite(18, LOW);
        digitalWrite(17, LOW);
        digitalWrite(20, LOW);
        digitalWrite(19, LOW);
        digitalWrite(38, LOW);
        digitalWrite(21, LOW);
        digitalWrite(40, LOW);
        digitalWrite(39, LOW);
      }
      break;
    case 'S':
      if (test_flag == true)
      {
        Serial.println("SD test");
        //        pinMode(42, OUTPUT);
        //        digitalWrite(42, HIGH);
        //        delay(1000);
        
        SD_SPI.begin(SD_SCK, SD_MISO, SD_MOSI);
        if (!SD.begin(SD_CS, SD_SPI, 80000000))
        {
          Serial.println(F("ERROR: File system mount failed!"));
        }
        else
        {
          Serial.printf("SD Size： %lluMB \n", SD.cardSize() / (1024 * 1024));
        }
      }
      break;
    case 's':
      if (test_flag == true)
      {
        //        pinMode(42, OUTPUT);
        //        digitalWrite(42, LOW);
        Serial.println("Exit SD test");
        SD.end();
      }
      break;
    case 'A':
      if (test_flag == true)
      {
        Serial.println("WIFI test");
        wifi_test();
      }
      break;
    case 'O':
      if (test_flag == true)
      {
        Serial.println("OSRS API test");
        osrs_api_test();
      }
      break;
    case 'B':
      if (test_flag == true)
      {
        Serial.println("BLE test");
        ble_test();
      }
      break;
    case 'L':
      if (test_flag == true)
      {
        Serial.println("LED test");
        digitalWrite(41, LOW);
      }
      break;
    case 'l':
      if (test_flag == true)
      {
        Serial.println("Exit LED test");
        digitalWrite(41, HIGH);
      }
      break;
    case 'G':
      if (test_flag == true)
      {
        Serial.println("Pressure test");
        // 开始蓝牙服务
        pService->start();
        // 开始广播
        pServer->getAdvertising()->start();
        if (!WiFi.softAP("CrowPanel5-79", "")) {
          return ;
        }
        bool out = false;
        while (1)
        {
          char command[64] = {0};   //串口收到的命令
          char count = 0;           //命令的长度
          while (Serial.available())
          {
            val = Serial.read();
            Serial.print("read com data: ");
            Serial.print(val);
            Serial.println("");
            command[count] = val;
            count++;
          }
          if (val == 'g')
          {
            Serial.println("Exit pressure test");
            pServer->getAdvertising()->stop();//停止广播
            pService->stop();
            //            delay(50);
            //            BLEDevice::stopAdvertising();
            //            BLEDevice::deinit();
            //            pService->executeDelete();

            digitalWrite(8, LOW);
            digitalWrite(3, LOW);
            digitalWrite(14, LOW);
            digitalWrite(9, LOW);
            digitalWrite(16, LOW);
            digitalWrite(15, LOW);
            digitalWrite(18, LOW);
            digitalWrite(17, LOW);
            digitalWrite(20, LOW);
            digitalWrite(19, LOW);
            digitalWrite(38, LOW);
            digitalWrite(21, LOW);
            digitalWrite(40, LOW);
            digitalWrite(39, LOW);
            return;
          }
          if (out == false)
          {
            digitalWrite(8, HIGH);
            digitalWrite(3, HIGH);
            digitalWrite(14, HIGH);
            digitalWrite(9, HIGH);
            digitalWrite(16, HIGH);
            digitalWrite(15, HIGH);
            digitalWrite(18, HIGH);
            digitalWrite(17, HIGH);
            digitalWrite(20, HIGH);
            digitalWrite(19, HIGH);
            digitalWrite(38, HIGH);
            digitalWrite(21, HIGH);
            digitalWrite(40, HIGH);
            digitalWrite(39, HIGH);
            out = true;
          }
          else
          {
            digitalWrite(8, LOW);
            digitalWrite(3, LOW);
            digitalWrite(14, LOW);
            digitalWrite(9, LOW);
            digitalWrite(16, LOW);
            digitalWrite(15, LOW);
            digitalWrite(18, LOW);
            digitalWrite(17, LOW);
            digitalWrite(20, LOW);
            digitalWrite(19, LOW);
            digitalWrite(38, LOW);
            digitalWrite(21, LOW);
            digitalWrite(40, LOW);
            digitalWrite(39, LOW);
            out = false;
          }
          delay(500);
        }
      }
      break;
    default:
      break;
  }

}

void loop()
{
  //测试串口检测
  test_task();
  if (dashboard_mode)
  {
    if (millis() - wiseOldManLastUpdate >= kDashboardRefreshIntervalMs)
    {
      refresh_current_dashboard();
    }
    if (api_redraw_requested)
    {
      api_redraw_requested = false;
      show_current_dashboard_screen();
    }
    const uint8_t key = KEY_SCAN();
    if (key != 0) handle_dashboard_key(key);
    delay(50);
    return;
  }
  if (KEY_SCAN() != 0 && test_flag == false)
  {
    sleep_num = 0;
    Serial.println("sleep now clear");
    //    Serial.println(KEY_NUM);
    switch (KEY_NUM)
    {
      case 1:
        //返回主页
        peg_pos = 1; //进入2级界面，功能页选择
        slide_pos = 0;
        prv_menu_pos = 0;
        three_interface_flag = 0;
        clear_all();
        EPD_Clear_R26A6H();
        show_home_menu();
        scenario_ctl = 0;
        scenario_ctl1 = 0;
        scenario_ctl2 = 0;
        scenario_ctl3 = 0;
        scenario_ctl4 = 0;
        break;
      case 2:
        if (peg_pos == 1 || peg_pos == 2)
        {
          //返回
          peg_pos = 1; //进入2级界面，功能页选择

          if (prv_menu_pos == 0)
          {
            slide_pos = 0;
            prv_menu_pos = 0;
            three_interface_flag = 0;
            scenario_ctl = 0;
            scenario_ctl1 = 0;
            scenario_ctl2 = 0;
            scenario_ctl3 = 0;
            scenario_ctl4 = 0;
            clear_all();
            EPD_Clear_R26A6H();
            show_home_menu();
          }
          else if (prv_menu_pos == 1)
          {
            slide_pos = 1;
            prv_menu_pos = 1;
            three_interface_flag = 0;
            scenario_ctl = 0;
            scenario_ctl1 = 0;
            scenario_ctl2 = 0;
            scenario_ctl3 = 0;
            scenario_ctl4 = 0;
            clear_all();
            EPD_Clear_R26A6H();
            show_home_menu1();
          }
          else if (prv_menu_pos == 2)
          {
            slide_pos = 2;
            prv_menu_pos = 2;
            three_interface_flag = 0;
            scenario_ctl = 0;
            scenario_ctl1 = 0;
            scenario_ctl2 = 0;
            scenario_ctl3 = 0;
            scenario_ctl4 = 0;
            clear_all();
            EPD_Clear_R26A6H();
            show_home_menu2();
          }
        }
        break;
      case 3:
        if (--slide_pos < 0)
        {
          slide_pos = 0;
          return ;
        }

        Serial.print("slide_pos : ");
        Serial.println(slide_pos);
        //2级界面上滑
        if (peg_pos == 1)
        {
          show_home_menu_pos(slide_pos);
        }
        //在3级界面上滑
        else if (peg_pos == 2)
        {
          if (three_interface_flag == 0)
          {
            show_description(slide_pos);
          }
          else if (three_interface_flag == 1)
          {
            show_image_example(slide_pos);
          }
          else if (three_interface_flag == 2)
          {
            show_scenario_example_pos(slide_pos);
          }
        }
        break;
      case 4:
        //2级界面下滑
        if (peg_pos == 1)
        {
          if (++slide_pos > 2)
          {
            slide_pos = 2;
            return ;
          }
          Serial.print("slide_pos : ");
          Serial.println(slide_pos);
          show_home_menu_pos(slide_pos);
        }
        //3级界面下滑
        else if (peg_pos == 2)
        {
          if (three_interface_flag == 0)
          {
            if (++slide_pos > 2)
            {
              slide_pos = 2;
              return ;
            }
            Serial.print("slide_pos : ");
            Serial.println(slide_pos);
            show_description(slide_pos);
          }
          else if (three_interface_flag == 1)
          {
            if (++slide_pos > 6)
            {
              slide_pos = 6;
              return ;
            }

            Serial.print("slide_pos : ");
            Serial.println(slide_pos);
            show_image_example(slide_pos);
          }
          else if (three_interface_flag == 2)
          {
            if (++slide_pos > 4)
            {
              slide_pos = 4;
              return ;
            }
            Serial.print("slide_pos : ");
            Serial.println(slide_pos);
            show_scenario_example_pos(slide_pos);
          }
        }
        break;
      case 5:
        //确定
        //2级界面确认
        if (peg_pos == 1)
        {
          Serial.println("ture into 2");
          if (slide_pos == 0)
          {
            Serial.println("into show description");
            clear_all();
            show_description(0);
            prv_menu_pos = 0;
            peg_pos = 2;
            three_interface_flag = 0;
          }
          else if (slide_pos == 1)
          {
            Serial.println("into show image example");
            clear_all();
            show_image_example(0);
            prv_menu_pos = 1;
            peg_pos = 2;
            three_interface_flag = 1;
          }
          else if (slide_pos == 2)
          {
            Serial.println("into show scenario example");
            clear_all();
            EPD_Clear_R26A6H();
            peg_pos = 2;
            three_interface_flag = 2;
            EPD_HW_RESET();
            EPD_ShowPicture(0, 0, 792, 272, gImage_scenario_home, WHITE);
            EPD_Display(ImageBW);
            EPD_PartUpdate();
            EPD_DeepSleep();
            slide_pos = 0;
            prv_menu_pos = 2;
          }
        }
        //3级界面确认
        else if (peg_pos == 2)
        {
          Serial.println("ture into 3");
          if (three_interface_flag == 2) //在灯光控制界面
          {
            if (slide_pos == 0)
            {
              show_scenario_example_ctl(slide_pos);
            }
            else if (slide_pos == 1)
            {
              show_scenario_example_ctl(slide_pos);
            }
            else if (slide_pos == 2)
            {
              show_scenario_example_ctl(slide_pos);
            }
            else if (slide_pos == 3)
            {
              show_scenario_example_ctl(slide_pos);
            }
            else if (slide_pos == 4)
            {
              show_scenario_example_ctl(slide_pos);
            }
          }
        }
        break;
      default:
        break;
    }
  }
  else if (KEY_SCAN() == 0 && test_flag == false)
  {
    delay(10);
    sleep_num++;
    if (sleep_num == 6000)
    {
      EPD_FastMode1Init();
      EPD_DeepSleep();
      //Go to sleep now
      Serial.println("Going to sleep now ....");
      esp_deep_sleep_start();
    }
  }
}
