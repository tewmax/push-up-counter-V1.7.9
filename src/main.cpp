// ==========================================================================================
// PUSH-UP COUNTER FIRMWARE v1.7.9 [🔧 FIXED: SCREEN WAKE-UP BUG]
// ระบบเครื่องนับจำนวนครั้งการวิดพื้นและคำนวณแคลอรีอัตโนมัติ (ESP32 + OLED + External EEPROM)
// ------------------------------------------------------------------------------------------
// 🌟 แก้ไขล่าสุด: 
// 1. แก้ beepComplete() ให้ใช้ silence slot แทน delay()
// 2. แก้ isLaserError loop ให้ใช้ millis() แทน delay()
// 3. เพิ่ม Runtime Threshold Validation
// 4. ปรับ validateThresholds() ให้ Non-Blocking
// 5. แก้ Queue Overflow ให้รองรับ silence slot
// 6. แก้ Warning ซ้อนทับหน้าจอ
// 7. แก้ validateThresholds() เขียน EEPROM ซ้ำ
// 8. 🔧 FIXED: Screen Wake-up Bug (จอดับแล้วติดวูบ ต้องกดซ้ำ)
// ==========================================================================================

#include <FS.h>                 // เรียกใช้งานไลบรารีระบบจัดการไฟล์ภายในแฟลช (SPIFFS)
#include <Arduino.h>            // ไลบรารีมาตรฐานของระบบโครงสร้าง Arduino ESP32
#include <Wire.h>               // ไลบรารีสถาปัตยกรรม I2C สำหรับคุยกับจอ OLED, EEPROM และ VL53L0X
#include <Adafruit_GFX.h>       // ไลบรารีกราฟิกหลักสำหรับวาดรูปทรงและจัดการแบบอักษรบนหน้าจอ
#include <Adafruit_SSD1306.h>   // ไลบรารีขับชิปควบคุมหน้าจอ OLED SSD1306 ขนาด 128x64 
#include <Adafruit_VL53L0X.h>   // 🆕 ไลบรารีควบคุมเซนเซอร์เลเซอร์วัดระยะ Time-of-Flight VL53L0X

#include <WiFi.h>               // ไลบรารีการเชื่อมต่อเครือข่ายไร้สาย WiFi
#include <AsyncTCP.h>           // ไลบรารีช่วยจัดการส่งข้อมูลโปรโตคอล TCP แบบไม่บล็อกการทำงานลูป
#include <ESPAsyncWebServer.h>  // ไลบรารีสร้างเว็บเซิร์ฟเวอร์แบบอะซิงโครนัสเพื่อตรวจสอบสถิติผ่านหน้าเว็บ
#include <ESPAsyncWiFiManager.h>// ไลบรารีจัดการหน้าล็อกอินตั้งค่ารหัสผ่าน WiFi อัตโนมัติ (Captive Portal)

#define SCREEN_WIDTH 128        // กำหนดขนาดความกว้างของจอแสดงผล OLED เป็น 128 พิกเซล
#define SCREEN_HEIGHT 64        // กำหนดขนาดความสูงของจอแสดงผล OLED เป็น 64 พิกเซล
#define OLED_RESET -1           // ใช้ขา Reset ร่วมกับบอร์ด ESP32 (ไม่ได้แยกขาเดี่ยว)
Adafruit_SSD1306 display(SCREEN_WIDTH, SCREEN_HEIGHT, &Wire, OLED_RESET); // ประกาศตัวแปรควบคุมจอภาพ OLED

#define EEPROM_I2C_ADDR 0x50    // ตำแหน่ง Address บนบัส I2C ของชิปหน่วยความจำภายนอก AT24C256
Adafruit_VL53L0X lox = Adafruit_VL53L0X(); // 🆕 ประกาศตัวแปรควบคุมเซนเซอร์เลเซอร์ VL53L0X (Address ปกติคือ 0x29 อัตโนมัติ)

// กำหนดตำแหน่งการจดจำตำแหน่งข้อมูลภายในชิปหน่วยความจำถาวร (ห่างบล็อกละ 4 ไบต์)
#define ADDR_REPS        0      // เก็บค่ายอดเป้าหมายจำนวนครั้งของการวิดพื้นต่อเซ็ต (Target per Set)
#define ADDR_SETS        4      // เก็บค่ายอดเป้าหมายจำนวนเซ็ตทั้งหมดที่ต้องเล่น (Total Sets)
#define ADDR_TH_DOWN     8      // เก็บค่าระยะทางขอบเขตล่างสุดของการก้มตัวลงไปวิดพื้น (Threshold Down)
#define ADDR_TH_UP       12     // เก็บค่าระยะทางขอบเขตบนสุดของการดันตัวขึ้นสุด (Threshold Up)
#define ADDR_WEIGHT      16     // เก็บค่าน้ำหนักตัวของผู้ใช้งานเพื่อเอาไปคิดแคลอรี (Body Weight)
#define ADDR_REST_TM     20     // เก็บค่าเวลาพักระหว่างเซ็ต (Rest Duration in Seconds)
#define ADDR_COOLDOWN    24     // เก็บค่าเวลาบล็อกการนับซ้ำ (Cooldown Milliseconds)
#define ADDR_INTERVAL    28     // เก็บค่าความถี่รอบเวลารอการอ่านค่าเซนเซอร์ (Sensor Interval)
#define ADDR_SCR_TIMEOUT 32     // เก็บค่าเวลาพักหน้าจอดับ (Screen Timeout in Minutes โดย 0 = ไม่ดับเลย)

// กำหนดหมายเลขขา GPIO ของบอร์ด ESP32 ที่เชื่อมต่อกับอุปกรณ์ภายนอก (ขาปุ่มคงเดิมทั้งหมด)
#define BUZZER_PIN  19          // ขาสัญญาณขับเสียงออกลำโพงบัซเซอร์ (Buzzer)
#define BTN_TARGET  39          // ปุ่มกดตั้งค่าเป้าหมายจำนวนครั้ง (Target) / ค่าบวกเพิ่ม (+)
#define BTN_SET     36          // ปุ่มกดตั้งค่าจำนวนเซ็ต (Set) / ค่าลบลง (-)
#define BTN_RESET   35          // ปุ่มกดรีเซ็ตเคลียร์สถิติใหม่ / กดค้างเพื่อตั้งค่าน้ำหนักตัว
#define BTN_START   33          // ปุ่มกดเริ่มหรือหยุดชั่วคราว (Start / Pause) / ปุ่มตกลงยืนยันค่า
#define SWITCH_MODE 32          // สวิตช์แบบโยกเลือกสลับระหว่างโหมด Online (WiFi) หรือโหมด Offline
#define BTN_TIMER   34          // ปุ่มกดสำหรับสลับหน้าจอโหมดดูเวลาและตั้งค่าระยะเซนเซอร์ (Timer/Mode)

#define FW_VERSION "V1.7.9"     // เลขรหัสประจำเวอร์ชันซอฟต์แวร์เฟิร์มแวร์รุ่น Non-Blocking สมบูรณ์
#define FW_DATE    "2026-06-22" // วันที่อัปเดต: แก้ไข Screen Wake-up Bug

// ตัวแปรควบคุมระบบสถานะของการออกกำลังกาย (State Machine)
enum WorkoutState { STATE_IDLE, STATE_RUNNING, STATE_RESTING, STATE_COMPLETE };
WorkoutState workoutState = STATE_IDLE; // ตั้งค่าสถานะเริ่มต้นให้ระบบจอดนิ่ง (IDLE)

int restDurationSec = 3;        // ตัวแปรเวลาพักระหว่างเซ็ตเริ่มต้น (วินาที) ตั้งค่าได้ 0-60 วินาที
unsigned long restStartTime = 0;   // แสตมป์เวลาเริ่มต้นเข้าสู่ช่วงพักเหนื่อย
int lastRestCountdown = -1;     // ตัวเลขนับถอยหลังช่วงเวลาพักเหนื่อยรอบล่าสุด

int count = 0;                  // จำนวนครั้งวิดพื้นปัจจุบันที่ทำได้ในเซ็ตนี้
int totalCount = 0;             // จำนวนครั้งวิดพื้นสะสมรวมทั้งหมดทุกเซ็ต
int targetPerSet = 10;          // เป้าหมายจำนวนครั้งที่ต้องทำให้ครบใน 1 เซ็ต
int currentSet = 1;             // หมายเลขลำดับเซ็ตปัจจุบันที่กำลังทำอยู่
int totalSets = 1;              // เป้าหมายจำนวนเซ็ตทั้งหมดที่วางแผนไว้
bool isDown = false;            // แฟล็กตรวจสอบลоจิกว่าระยะร่างกายก้มลงไปถึงเกณฑ์ขอบเขตล่างแล้วหรือยัง
bool isOnlineMode = true;       // แฟล็กเก็บสถานะการทำงานระบบเครือข่าย WiFi 

unsigned long lastCountTime = 0; // แสตมป์เวลาล่าสุดที่มีการนับครั้งสำเร็จ

int countCooldownMs = 400;      // เวลาบล็อกไม่ให้นับเบิ้ล (ค่าตั้งต้น) 400
int sensorIntervalMs = 60;      // ความถี่การรอบการดึงสัญญาณของเซนเซอร์เลเซอร์ (ค่าตั้งต้น)เดิมค่า 60

int threshDown = 15;            // ระยะทางเริ่มต้นที่ตรวจจับว่าก้มสุด (หน่วยเป็นเซนติเมตร)
int threshUp = 25;              // ระยะทางเริ่มต้นที่ตรวจจับว่าดันตัวขึ้นสุด (หน่วยเป็นเซนติเมตร)

float bodyWeight = 70.0;        // น้ำหนักตัวผู้ใช้งานเริ่มต้น (ใช้คำนวณอัตราเผาผลาญพลังงาน)
float caloriesBurned = 0.0;     // ยอดสะสมจำนวนพลังงานความร้อนที่ถูกเผาผลาญออกไป (กิโลแคลอรี)

unsigned long lastDebounceTime = 0; // ตัวแปรเวลาช่วยป้องกันสัญญาณกวนกระชากขาปุ่มกด (Debounce)
unsigned long lastMeasureTime = 0;     // แสตมป์รอบความถี่จังหวะส่งข้อมูลวัดระยะของเซนเซอร์เลเซอร์
unsigned long resetPressStartTime = 0; // ตัวจับเวลาวินาทีกดปุ่ม RESET ค้างเอาไว้เพื่อตรวจสอบ
bool resetButtonPressed = false;       // แฟล็กจดจำสภาวะการกดค้างของปุ่มรีเซ็ต

unsigned long comboPressStartTime = 0; // ตัวจับเวลาเมื่อผู้ใช้งานกดสองปุ่มพร้อมกันค้างไว้
bool comboActive = false;              // แฟล็กช่วยจำสถานะการกดปุ่มคู่สอดประสาน

unsigned long targetBtnPressStart = 0; // เวลาเริ่มต้นกดปุ่ม Target ค้าง
bool targetBtnActive = false;          // สภาวะทำงานปุ่มเพิ่มค่าทำงานค้างอยู่
unsigned long setBtnPressStart = 0;    // เวลาเริ่มต้นกดปุ่ม Set ค้าง
bool setBtnActive = false;             // สภาวะทำงานปุ่มลดค่าทำงานค้างอยู่
unsigned long lastRepeatTime = 0;      // ช่วงความเร็วในการเลื่อนเพิ่มหรือลดตัวเลขอัตโนมัติ (Auto-Repeat)

unsigned long workoutStartTime = 0;    // เวลาเริ่มต้นวินาทีแรกที่เริ่มออกกำลังกายในระบบ
unsigned long totalElapsedTime = 0;    // ยอดสะสมเวลาที่บวกช่วงที่กำลังวิดพื้นจริง (ไม่นับรวมตอนหยุดพักชั่วคราว)
unsigned long lastTimerUpdate = 0;     // แสตมป์ความถี่การอัปเดตตัวเลขหลักวินาทีขึ้นแสดงบนหน้าจอ OLED

// ตัวแปรควบคุมระบบพักหน้าจออัตโนมัติ
unsigned long lastActivityTime = 0;    // จดจำเวลาที่มีกิจกรรมล่าสุด (กดปุ่มหรือเซนเซอร์ขยับ)
int screenTimeoutMin = 2;              // ตัวแปรเก็บเวลาพักหน้าจอ (หน่วย: นาที) ตั้งค่าได้ 0 - 60 นาที (0 = ไม่ดับเลย)
bool isScreenSleeping = false;         // แฟล็กตรวจสอบว่าปัจจุบันหน้าจอกำลังหลับอยู่หรือไม่

// 🔧 NEW: ตัวแปรช่วยจัดการ Wake-up แบบ Non-Blocking
bool wakeupPending = false;            // แฟล็กบอกว่ากำลังอยู่ในกระบวนการตื่นหน้าจอ
unsigned long wakeupStartTime = 0;     // เวลาที่เริ่มกระบวนการตื่นหน้าจอ

// โครงสร้าง Enum คุมการเปลี่ยนหน้าเมนูเมื่อกดปุ่ม BTN_TIMER
enum TimerDisplayMode { 
  DISPLAY_NORMAL,                      // หน้าหลักนับจำนวนครั้ง
  DISPLAY_WORKOUT_TM,                  // หน้าจับเวลารวมที่ใช้ออกกำลังกาย
  DISPLAY_SYSTEM_UPTM,                 // หน้าแสดงเวลาตั้งแต่เปิดเครื่อง
  DISPLAY_THRESH_DOWN,                 // หน้าปรับเกณฑ์ระยะก้มต่ำสุด
  DISPLAY_THRESH_UP,                   // หน้าปรับเกณฑ์ระยะยืดตัวสูงสุด
  DISPLAY_REST_TIME,                   // หน้าปรับเวลาพักเหนื่อยระหว่างเซ็ต
  DISPLAY_SCR_TIMEOUT                  // โหมดแสดงผลหน้าตั้งค่าเวลาดับหน้าจอ
};
TimerDisplayMode currentDisplayMode = DISPLAY_NORMAL; // ค่าเริ่มต้นให้เป็นหน้าจอหลัก

unsigned long timerPressStartTime = 0; // ตัวแปรเวลาจับจังหวะการกดปล่อยปุ่มสลับโหมดหน้าจอ
bool timerButtonPressed = false;       // แฟล็กเก็บสภาวะแท้จริงของการกดปุ่มโหมดตัวจับเวลา

bool isEEPROMError = false;            // แฟล็กตรวจวัดความผิดพลาดของชิปความจำภายนอกหลุดหรือเสียหาย
bool isLaserError = false;             // 🆕 แฟล็กตรวจวัดความผิดพลาดกรณีบอร์ดหาเซนเซอร์เลเซอร์ไม่เจอ

// ตัวแปรสำหรับ EEPROM Error แบบ Non-Blocking
unsigned long lastEEPROMCheckTime = 0;
bool eepromErrorHandling = false;

// 🆕 ตัวแปรสำหรับ Laser Error แบบ Non-Blocking
unsigned long lastLaserCheckTime = 0;
bool laserErrorHandling = false;

// 🆕 ตัวแปรสำหรับแสดงข้อความแจ้งเตือน Threshold
bool thresholdWarningActive = false;
unsigned long thresholdWarningStartTime = 0;

// โครงสร้างระบบสถาปัตยกรรมทำงานคิวเสียงบัซเซอร์ (Buzzer Queue แบบ Non-Blocking ไม่หน่วงลูป)
struct BeepJob { int frequency; int duration; }; 
BeepJob beepQueue[8];            // 🆕 เพิ่มจาก 6 เป็น 8 ช่อง (เผื่อเสียง silence slot)
int queueHead = 0;              // ดัชนีตำแหน่งหัวคิวงานที่จะดึงออกไปขับเสียง
int queueTail = 0;              // ดัชนีตำแหน่งท้ายคิวงานที่จะเพิ่มงานเข้ามาต่อท้าย
int queueCount = 0;             // ตัวเลขยอดรวมงานคิวเสียงที่คงค้างอยู่ ณ ปัจจุบัน
unsigned long buzzerEndTime = 0; // ขีดจำกัดเวลาแสตมป์ที่จะหมดจังหวะความถี่เสียงรอบนั้น ๆ
bool isBuzzerActive = false;     // แฟล็กเช็คสถานะการจ่ายความถี่ออกขาลำโพง

// 🆕 ตัวแปรสำหรับ Error Beep แบบ Non-Blocking
bool errorBeepActive = false;
int errorBeepPhase = 0;
unsigned long errorBeepTimer = 0;

AsyncWebServer server(80);      // ประกาศตัวแปรตั้งเซิร์ฟเวอร์เปิดพอร์ตเครือข่าย HTTP มาตรฐานพอร์ต 80
DNSServer dns;                  // ตัวแปรเซิร์ฟเวอร์กระจายชื่อโดเมนหลักระบบเครือข่ายจำลองภายใน

// ------------------------------------------------------------------------------------------
// ประกาศฟังก์ชันล่วงหน้า (Forward Declaration)
// ------------------------------------------------------------------------------------------
void updateDisplay();
void triggerBeep(int frequency, int duration_ms);
void triggerStartPause();
void triggerReset();
void validateThresholds();
void showThresholdWarning();

// ==========================================================================================
// ฟังก์ชันเสียงแยกตามประเภท (Non-Blocking ทั้งหมด ไม่มี delay)
// ==========================================================================================
void beepIncrease() {
    triggerBeep(1800, 35);  // เสียงสูง ชัดเจน สำหรับกดเพิ่มค่า
}

void beepDecrease() {
    triggerBeep(1300, 30);  // เสียงต่ำ ทุ้ม สำหรับกดลดค่า
}

void beepConfirm() {
    triggerBeep(2000, 100);  // เสียงยืนยันการทำงาน
}

void beepClick() {
    triggerBeep(2200, 20);  // เสียงคลิกสั้นๆ สำหรับนับวิดพื้น
}

void beepStartStop() {
    triggerBeep(2000, 100); // เสียงเริ่ม/หยุด
}

// 🆕 beepComplete() แบบ Non-Blocking ใช้ silence slot
void beepComplete() {
    triggerBeep(2000, 200);   // เสียงที่ 1
    triggerBeep(0, 60);       // เงียบ 60ms (silence slot)
    triggerBeep(2500, 200);   // เสียงที่ 2
    triggerBeep(0, 60);       // เงียบ 60ms
    triggerBeep(3000, 350);   // เสียงที่ 3
}

// 🆕 ฟังก์ชัน Error Beep แบบ Non-Blocking (ไม่มี delay)
void beepError() {
    if (!errorBeepActive) {
        errorBeepActive = true;
        errorBeepPhase = 0;
        errorBeepTimer = millis();
        triggerBeep(800, 100);
    }
}

// 🆕 ฟังก์ชันตรวจสอบ Error Beep (เรียกใน loop)
void checkErrorBeep() {
    if (!errorBeepActive) return;
    
    unsigned long elapsed = millis() - errorBeepTimer;
    
    if (errorBeepPhase == 0 && elapsed > 180) { // 100ms เสียง + 80ms เงียบ
        errorBeepPhase = 1;
        errorBeepTimer = millis();
        triggerBeep(600, 150);
    }
    else if (errorBeepPhase == 1 && elapsed > 150) {
        errorBeepActive = false;
        errorBeepPhase = 0;
    }
}

// 🆕 ฟังก์ชันอ่านปุ่มพร้อม Debounce (ป้องกันการกระโดดเวลาตั้งค่า)
bool isButtonPressed(int pin, unsigned long debounceDelay = 50) {
  static unsigned long lastStableTime[6] = {0, 0, 0, 0, 0, 0}; // เก็บเวลาของแต่ละปุ่ม
  static bool lastStableState[6] = {HIGH, HIGH, HIGH, HIGH, HIGH, HIGH};
  
  int pinIndex = -1;
  if (pin == BTN_TARGET) pinIndex = 0;
  else if (pin == BTN_SET) pinIndex = 1;
  else if (pin == BTN_RESET) pinIndex = 2;
  else if (pin == BTN_START) pinIndex = 3;
  else if (pin == BTN_TIMER) pinIndex = 4;
  else if (pin == SWITCH_MODE) pinIndex = 5;
  
  if (pinIndex == -1) return false;
  
  bool currentState = digitalRead(pin);
  unsigned long currentTime = millis();
  
  // ถ้าสถานะเปลี่ยนไป ให้รีเซ็ตตัวจับเวลา
  if (currentState != lastStableState[pinIndex]) {
    lastStableTime[pinIndex] = currentTime;
    lastStableState[pinIndex] = currentState;
  }
  
  // ถ้าสถานะคงที่เกิน debounceDelay ให้ถือว่าเป็นสถานะจริง
  if (currentTime - lastStableTime[pinIndex] > debounceDelay) {
    return (currentState == LOW); // ปุ่มใช้ Pull-up ดังนั้น LOW = กด
  }
  
  return false;
}

// 🔧 FIXED: resetSleepTimer() แบบ Non-Blocking ไม่เรียก updateDisplay() ทันที
void resetSleepTimer() {
  lastActivityTime = millis();         
  if (isScreenSleeping) {              
    display.ssd1306_command(SSD1306_DISPLAYON); 
    isScreenSleeping = false;
    
    // 🔧 ตั้งค่า Wake-up Pending เพื่อให้ loop ถัดไปจัดการ update
    wakeupPending = true;
    wakeupStartTime = millis();
    
    targetBtnActive = false;
    setBtnActive = false;
    resetButtonPressed = false;
    timerButtonPressed = false;
    comboActive = false;
    
    beepClick();  // เล่นเสียงแต่อย่าเพิ่ง update หน้าจอ
    // ❌ ไม่เรียก updateDisplay() ทันที
  }
}

// ------------------------------------------------------------------------------------------
// ฟังก์ชันจัดคิวเสียงลำโพง Buzzer (Non-Blocking แก้ไขบั๊ก Queue Desync)
// ------------------------------------------------------------------------------------------
void triggerBeep(int frequency, int duration_ms) {
  // บั๊กที่ 1: หากตรวจสอบแล้วพบว่าคิวว่างเปล่าสนิท ให้รีเซ็ตตำแหน่งหัวและท้ายกลับมาเริ่มต้นที่ 0 เสมอ
  if (queueCount == 0) {
    queueHead = 0;
    queueTail = 0;
  }

  // 🆕 ปรับปรุง Queue Overflow: ถ้าคิวเต็ม ให้พยายามแทรกเสียงสำคัญ
  if (queueCount >= 8) {  // คิวเต็ม (8 ช่อง)
    // 🔧 แก้ไข: รวม silence slot (frequency=0) เป็นเสียงสำคัญ
    if (duration_ms > 1000 || frequency > 2500 || frequency == 0) {
      // เอาคิวแรกออก (เสียงที่ดังน้อยกว่า)
      queueHead = (queueHead + 1) % 8;
      queueCount--;
      // แล้วเพิ่มเสียงใหม่
      beepQueue[queueTail] = {frequency, duration_ms};
      queueTail = (queueTail + 1) % 8;
      queueCount++;
      return;
    }
    // ถ้าไม่ใช่เสียงสำคัญ ให้ข้าม (ไม่เพิ่มเสียง)
    return;
  }

  // ปกติ: เพิ่มเสียงลงคิว
  beepQueue[queueTail] = {frequency, duration_ms};
  queueTail = (queueTail + 1) % 8;
  queueCount++;
}

// ฟังก์ชันตรวจสอบรอบเวลาเพื่อเปิด/ปิดลำโพง (แก้ไขบั๊กการใช้คำสั่งขับเสียงบน ESP32)
void checkBuzzer() {
  if (isBuzzerActive && millis() >= buzzerEndTime) { // ถ้าระบบส่งเสียงอยู่และหมดเวลาของโน้ตนั้นแล้ว
    ledcWriteTone(0, 0);              // สั่งแชนเนลที่ 0 หยุดปล่อยความถี่เสียง
    isBuzzerActive = false;           // เคลียร์แฟล็กแจ้งว่าลำโพงว่างแล้ว
  }

  if (!isBuzzerActive && queueCount > 0) { // ถ้าลำโพงกำลังว่างและมีคิวงานเสียงค้างรออยู่
    BeepJob job = beepQueue[queueHead]; // ดึงข้อมูลงานเสียงจากตำแหน่งหัวคิวออกมาทำงาน
    queueHead = (queueHead + 1) % 8;   // ขยับตัวชี้ตำแหน่งหัวคิววนลูปอาเรย์
    queueCount--;                      // หักลบจำนวนงานในคิวลง 1 งาน
    
    // 🆕 ถ้า frequency = 0 ให้ปิดเสียง (silence slot)
    if (job.frequency == 0) {
      ledcWriteTone(0, 0);
      // ตั้งเวลาให้เงียบ
      buzzerEndTime = millis() + job.duration;
      isBuzzerActive = true;  // ยังคง active เพื่อไม่ให้เสียงถัดไปดังทันที
    } else {
      ledcWriteTone(0, job.frequency);
      buzzerEndTime = millis() + job.duration;
      isBuzzerActive = true;
    }
  }
}

// ==========================================================================================
// ฟังก์ชัน EEPROM อ่าน/เขียน
// ==========================================================================================
bool writeEEPROM_Int(unsigned int eeaddress, int data) {
  Wire.beginTransmission(EEPROM_I2C_ADDR);      
  Wire.write((int)(eeaddress >> 8));       
  Wire.write((int)(eeaddress & 0xFF));     
  Wire.write((data >> 24) & 0xFF);         
  Wire.write((data >> 16) & 0xFF);         
  Wire.write((data >> 8) & 0xFF);          
  Wire.write(data & 0xFF);                 
  byte i2c_error = Wire.endTransmission();       
  delay(5);                                

  if (i2c_error != 0) {                    
    isEEPROMError = true;                  
    return false;                          
  }
  isEEPROMError = false;                   
  return true;                             
}

int readEEPROM_Int(unsigned int eeaddress) {
  int rdata = 0;                                
  Wire.beginTransmission(EEPROM_I2C_ADDR); 
  Wire.write((int)(eeaddress >> 8));       
  Wire.write((int)(eeaddress & 0xFF));     
  byte i2c_error = Wire.endTransmission(); 
  if (i2c_error != 0) {                    
    isEEPROMError = true;                  
    return 0;                              
  }

  byte bytesReceived = Wire.requestFrom(EEPROM_I2C_ADDR, 4); 
  if (bytesReceived == 4 && Wire.available() >= 4) { 
    rdata = Wire.read();                   
    rdata = (rdata << 8) | Wire.read();    
    rdata = (rdata << 8) | Wire.read();    
    rdata = (rdata << 8) | Wire.read();    
    isEEPROMError = false;                 
  } else {
    isEEPROMError = true;                  
  }
  return rdata;                            
}

void writeEEPROM_Float(unsigned int eeaddress, float data) {
  int scaledData = (int)(data * 10.0f);         
  writeEEPROM_Int(eeaddress, scaledData);  
}

float readEEPROM_Float(unsigned int eeaddress) {
  int rawData = readEEPROM_Int(eeaddress); 
  if(rawData <= 0) return 70.0f;           
  return (float)rawData / 10.0f;           
}

// ==========================================================================================
// ฟังก์ชันจัดการเวลา
// ==========================================================================================
String formatTimeToString(unsigned long totalSecs) {
  int h = totalSecs / 3600;                     
  int m = (totalSecs % 3600) / 60;              
  int s = totalSecs % 60;                       
  char buf[10];                                 
  sprintf(buf, "%02d:%02d:%02d", h, m, s);      
  return String(buf);                           
}

String getWorkoutTimeString() {
  unsigned long currentDuration = totalElapsedTime; 
  if (workoutState == STATE_RUNNING) {              
    currentDuration += (millis() - workoutStartTime); 
  }
  return formatTimeToString(currentDuration / 1000); 
}

String getSystemUptimeString() { 
  return formatTimeToString(millis() / 1000);   
}

// ==========================================================================================
// ฟังก์ชันควบคุมการทำงาน
// ==========================================================================================
void triggerStartPause() {
  if (isEEPROMError || isLaserError) return;                  
  if (currentDisplayMode != DISPLAY_NORMAL) {   
    currentDisplayMode = DISPLAY_NORMAL;        
  } 
  else {                                        
    if (workoutState == STATE_IDLE) {           
      workoutState = STATE_RUNNING;             
      workoutStartTime = millis();              
    } 
    else if (workoutState == STATE_RUNNING) {   
      totalElapsedTime += (millis() - workoutStartTime); 
      workoutStartTime = 0;
      workoutState = STATE_IDLE;                
    } 
  }
}

void triggerReset() {
  count = 0; totalCount = 0; currentSet = 1;    
  caloriesBurned = 0.0; totalElapsedTime = 0;   
  isDown = false; lastCountTime = 0;            
  restStartTime = 0; lastRestCountdown = -1;
  workoutStartTime = 0;
  currentDisplayMode = DISPLAY_NORMAL;          
  workoutState = STATE_IDLE;                    
}

// ==========================================================================================
// ฟังก์ชันตรวจสอบและแก้ไขค่า Threshold
// ==========================================================================================
void validateThresholds() {
  bool needFix = false;
  bool needWrite = false;
  
  // ตรวจสอบว่า threshDown < threshUp
  if (threshDown >= threshUp) {
    int tempDown = threshDown;
    int tempUp = threshUp;
    
    if (tempUp > 10) {
      threshDown = tempUp - 5;
    } else {
      threshUp = tempDown + 5;
      if (threshUp > 80) {
        threshUp = 80;
        threshDown = threshUp - 5;
      }
    }
    needFix = true;
    needWrite = true;
  }
  
  // ตรวจสอบขอบเขต
  if (threshDown < 5) { threshDown = 5; needWrite = true; }
  if (threshDown > 50) { threshDown = 50; needWrite = true; }
  if (threshUp < 10) { threshUp = 10; needWrite = true; }
  if (threshUp > 80) { threshUp = 80; needWrite = true; }
  
  // บันทึกเฉพาะเมื่อมีการเปลี่ยนแปลง
  if (needWrite) {
    writeEEPROM_Int(ADDR_TH_DOWN, threshDown);
    writeEEPROM_Int(ADDR_TH_UP, threshUp);
  }
  
  // ถ้ามีการแก้ไข แสดงข้อความเตือน
  if (needFix) {
    thresholdWarningActive = true;
    thresholdWarningStartTime = millis();
  }
}

// 🆕 แสดงข้อความเตือน Threshold (เรียกใน loop)
void showThresholdWarning() {
  if (!thresholdWarningActive) return;
  
  static bool warningShown = false;
  static unsigned long lastDisplay = 0;
  
  // อัปเดตหน้าจอทุก 100ms (ไม่ refresh บ่อยเกินไป)
  if (!warningShown || millis() - lastDisplay > 100) {
    display.clearDisplay();
    display.setTextSize(1);
    display.setTextColor(WHITE);
    display.setCursor(10, 5);
    display.print("⚠️ THRESHOLD FIXED");
    display.setCursor(10, 20);
    display.print("DOWN:");
    display.print(threshDown);
    display.print(" UP:");
    display.print(threshUp);
    display.setCursor(10, 40);
    display.print("SAVED TO EEPROM");
    display.display();
    warningShown = true;
    lastDisplay = millis();
  }
  
  // แสดงข้อความ 2 วินาที
  if (millis() - thresholdWarningStartTime > 2000) {
    thresholdWarningActive = false;
    warningShown = false;
    updateDisplay();  // กลับไปหน้าจอปกติ
  }
}

// ==========================================================================================
// ฟังก์ชันแสดงผล HTML สำหรับ Web Server
// ==========================================================================================
String getHTML() {
  // 🆕 ใช้ String concat น้อยลง (แยกส่วน static)
  String html = "<!DOCTYPE html><html lang='th'><head>"; 
  html += "<meta name='viewport' content='width=device-width, initial-scale=1' charset='utf-8'>";
  html += "<style>";
  html += "body{font-family:-apple-system,sans-serif;background:#0f172a;color:#f8fafc;margin:0;display:flex;justify-content:center;padding-top:20px;padding-bottom:40px}";
  html += ".container{width:95%;max-width:450px;text-align:center}";
  html += "h1{color:#22d3ee;font-size:20px;letter-spacing:1px;margin-bottom:20px;opacity:.8}";
  html += ".main-box{background:linear-gradient(135deg,#064e3b 0%,#065f46 100%);padding:25px;border-radius:24px;border:1px solid #10b981;margin-bottom:15px;box-shadow:0 10px 15px rgba(0,0,0,.3)}";
  html += ".total-label{font-size:16px;color:#a7f3d0;text-transform:uppercase;margin-bottom:5px;font-weight:700}";
  html += ".total-value{font-size:90px;font-weight:900;color:#fff;line-height:1}";
  html += ".control-group{display:flex;gap:12px;margin-bottom:15px}";
  html += ".btn{flex:1;border:none;padding:18px;font-size:18px;font-weight:700;border-radius:18px;cursor:pointer;transition:all .1s;color:#fff;text-transform:uppercase;box-shadow:0 4px 6px rgba(0,0,0,.15)}";
  html += ".btn-start{background:#0284c7;border:1px solid #38bdf8}";
  html += ".btn-start.running{background:#d97706;border:1px solid #fbbf24}";
  html += ".btn-reset{background:#dc2626;border:1px solid #f87171}";
  html += ".stat-card{background:#1e293b;padding:20px;border-radius:20px;border:1px solid #334155;margin-bottom:15px}";
  html += ".stat-label{font-size:16px;color:#94a3b8;text-transform:uppercase;margin-bottom:8px;font-weight:700}";
  html += ".stat-value{font-size:54px;font-weight:800;color:#f1f5f9;line-height:1.1}";
  html += ".accent-blue{color:#38bdf8}";
  html += ".accent-yellow{color:#fbbf24}";
  html += ".accent-rose{color:#f43f5e}";
  html += ".accent-emerald{color:#34d399}";
  html += ".accent-purple{color:#a855f7}";
  html += ".error-banner{background:#7f1d1d;border:2px solid #ef4444;color:#fecaca;padding:15px;border-radius:18px;margin-bottom:15px;font-weight:700;display:none}";
  html += "</style>";
  html += "<script>";
  html += "function sendCmd(p){fetch(p)}";
  html += "function updateStats(){";
  html += "fetch('/data').then(r=>r.json()).then(d=>{";
  html += "var e=document.getElementById('errBanner');";
  html += "if(d.eeErr==1||d.lsErr==1){e.style.display='block';e.innerText=d.eeErr==1?'⚠️ HARDWARE ERROR: AT24C256 MEMORY DETACHED':'⚠️ HARDWARE ERROR: VL53L0X SENSOR NOT FOUND'}";
  html += "else e.style.display='none';";
  html += "document.getElementById('totalCount').innerText=d.total;";
  html += "document.getElementById('currentSet').innerHTML=d.cSet+' <span style=\"font-size:24px;color:#64748b;\">/</span> '+d.tSet;";
  html += "document.getElementById('repsInSet').innerHTML=d.count+' <span style=\"font-size:24px;color:#64748b;\">/</span> '+d.target;";
  html += "document.getElementById('calories').innerText=d.calories.toFixed(1);";
  html += "document.getElementById('workoutTime').innerText=d.wTime;";
  html += "document.getElementById('systemUptime').innerText=d.uTime;";
  html += "var b=document.getElementById('btnStart');";
  html += "if(d.state==1){b.innerText='PAUSE';b.className='btn btn-start running'}";
  html += "else{b.innerText='START';b.className='btn btn-start'}";
  html += "})}";
  html += "setInterval(updateStats,1000);";
  html += "</script>";
  html += "</head><body><div class='container'>";
  html += "<h1>PUSH-UP MONITOR</h1>";
  html += "<div id='errBanner' class='error-banner'>⚠️ HARDWARE ERROR DETECTED</div>";
  html += "<div class='main-box'><div class='total-label'>Total Reps</div><div class='total-value' id='totalCount'>" + String(totalCount) + "</div></div>";
  html += "<div class='control-group'>";
  html += "<button id='btnStart' class='btn btn-start' onclick='sendCmd(\"/start\")'>START</button>";
  html += "<button class='btn btn-reset' onclick='if(confirm(\"ต้องการรีเซ็ตสถิติทั้งหมดใช่หรือไม่?\"))sendCmd(\"/reset\")'>RESET</button>";
  html += "</div>";
  html += "<div class='stat-card' style='border-color:#34d399'><div class='stat-label' style='color:#a7f3d0'>Workout Time (Total)</div><div class='stat-value accent-emerald' id='workoutTime'>" + getWorkoutTimeString() + "</div></div>";
  html += "<div class='stat-card' style='border-color:#a855f7'><div class='stat-label' style='color:#d8b4fe'>Total Uptime</div><div class='stat-value accent-purple' id='systemUptime'>" + getSystemUptimeString() + "</div></div>";
  html += "<div class='stat-card' style='border-color:#f43f5e'><div class='stat-label' style='color:#fda4af'>Calories Burned</div><div class='stat-value accent-rose'><span id='calories'>" + String(caloriesBurned, 1) + "</span> <span style='font-size:20px;color:#94a3b8'>kcal</span></div></div>";
  html += "<div class='stat-card'><div class='stat-label'>Current Set</div><div class='stat-value accent-blue' id='currentSet'>" + String(currentSet) + " <span style='font-size:24px;color:#64748b'>/</span> " + String(totalSets) + "</div></div>";
  html += "<div class='stat-card'><div class='stat-label'>Reps in Set</div><div class='stat-value accent-yellow' id='repsInSet'>" + String(count) + " <span style='font-size:24px;color:#64748b'>/</span> " + String(targetPerSet) + "</div></div>";
  html += "</div></body></html>";
  return html;                                    
}

// ==========================================================================================
// ฟังก์ชันอัปเดตหน้าจอ OLED
// ==========================================================================================
void updateDisplay() {
  if (isScreenSleeping) return; 
  // 🔧 ลบ if (thresholdWarningActive) ออก เพราะ loop() จัดการแล้ว

  display.clearDisplay();                       
  display.setTextColor(WHITE);  

  if (isEEPROMError) {                            
    display.setTextSize(1); display.setCursor(16, 5); display.print("!! HARDWARE ERROR !!");        
    display.drawLine(0, 16, 128, 16, WHITE);      
    display.setTextSize(2); display.setCursor(10, 24); display.print("AT24C256");                    
    display.setCursor(10, 44); display.print("DETACHED");                    
    display.display(); return;  
  }
  
  if (isLaserError) {                            
    display.setTextSize(1); display.setCursor(16, 5); display.print("!! SENSOR ERROR !!");        
    display.drawLine(0, 16, 128, 16, WHITE);      
    display.setTextSize(2); display.setCursor(15, 24); display.print("VL53L0X");                    
    display.setCursor(15, 44); display.print("NOT FOUND");                    
    display.display(); return;  
  }

  if (currentDisplayMode == DISPLAY_WORKOUT_TM) { 
    display.setTextSize(1); display.setCursor(26, 2); display.print("WORKOUT TIMER"); 
    unsigned long currentDuration = totalElapsedTime; 
    if (workoutState == STATE_RUNNING) { currentDuration += (millis() - workoutStartTime); } 
    unsigned long totalSecs = currentDuration / 1000; 
    int h = totalSecs / 3600; int m = (totalSecs % 3600) / 60; int s = totalSecs % 60; 
    display.setTextSize(2); display.setCursor(16, 22);
    if (h < 10) display.print("0"); display.print(h); display.print(":"); 
    if (m < 10) display.print("0"); display.print(m); display.print(":"); 
    if (s < 10) display.print("0"); display.print(s);
    display.setTextSize(1); display.setCursor(10, 52); display.print("[ Press TM to Next ]");
  } 
  else if (currentDisplayMode == DISPLAY_SYSTEM_UPTM) { 
    display.setTextSize(1); display.setCursor(26, 2); display.print("TOTAL UPTIME"); 
    unsigned long totalSecs = millis() / 1000;    
    int h = totalSecs / 3600; int m = (totalSecs % 3600) / 60; int s = totalSecs % 60; 
    display.setTextSize(2); display.setCursor(16, 22);
    if (h < 10) display.print("0"); display.print(h); display.print(":"); 
    if (m < 10) display.print("0"); display.print(m); display.print(":"); 
    if (s < 10) display.print("0"); display.print(s);
    display.setTextSize(1); display.setCursor(10, 52); display.print("[ Press TM to Next ]");
  }
  else if (currentDisplayMode == DISPLAY_THRESH_DOWN) { 
    display.setTextSize(1); display.setCursor(24, 2); display.print("SET DOWN DIS."); 
    display.setTextSize(3); display.setCursor(35, 16); display.print(threshDown); 
    display.setTextSize(1); display.setCursor(82, 30); display.print("cm"); 
    display.setTextSize(1); display.setCursor(31, 46); display.print("Press START");
  }
  else if (currentDisplayMode == DISPLAY_THRESH_UP) {   
    display.setTextSize(1); display.setCursor(30, 2); display.print("SET UP DIS."); 
    display.setTextSize(3); display.setCursor(35, 16); display.print(threshUp); 
    display.setTextSize(1); display.setCursor(82, 30); display.print("cm"); 
    display.setTextSize(1); display.setCursor(31, 46); display.print("Press START");
  }
  else if (currentDisplayMode == DISPLAY_REST_TIME) {   
    display.setTextSize(1); display.setCursor(22, 2); display.print("SET REST TIME"); 
    display.setTextSize(3); display.setCursor(35, 16); display.print(restDurationSec); 
    display.setTextSize(1); display.setCursor(82, 30); display.print("sec"); 
    display.setTextSize(1); display.setCursor(31, 46); display.print("Press START");
  }
  else if (currentDisplayMode == DISPLAY_SCR_TIMEOUT) { 
    display.setTextSize(1); display.setCursor(16, 2); display.print("SET SCR TIMEOUT"); 
    if (screenTimeoutMin == 0) {
      display.setTextSize(3); display.setCursor(20, 16); display.print("Never"); 
    } else {
      display.setTextSize(3); display.setCursor(35, 16); display.print(screenTimeoutMin); 
      display.setTextSize(1); display.setCursor(82, 30); display.print("min"); 
    }
    display.setTextSize(1); display.setCursor(31, 46); display.print("Press START");
  }
  else if (currentDisplayMode == DISPLAY_NORMAL) {       
    if (workoutState == STATE_COMPLETE) {               
      display.setTextSize(1); display.setCursor(0, 0); display.print("TOTAL REPS"); 
      display.setTextSize(2); display.setCursor(0, 9); display.print(totalCount); display.print(" reps"); 
      display.drawLine(0, 29, 128, 29, WHITE);      
      display.setTextSize(1); display.setCursor(0, 33); display.print("CALORIES BURNED");
      display.setTextSize(2); display.setCursor(0, 42); display.print(caloriesBurned, 1); display.print(" kcal"); 
    } 
    else if (workoutState == STATE_RESTING) {           
      unsigned long elapsed = millis() - restStartTime;
      int countdown = (restDurationSec) - (elapsed / 1000);
      if (countdown < 0) countdown = 0;              
      display.setTextSize(1); display.setCursor(0, 0); display.print("-- REST "); display.print(countdown); display.print("s... --");
      display.drawLine(0, 10, 128, 10, WHITE);      
      display.setTextSize(1); display.setCursor(0, 15); display.print("REPS:"); 
      display.setTextSize(2); display.setCursor(36, 14); display.print(totalCount); 
      display.setTextSize(1); display.setCursor(0, 39); display.print("KCAL:"); 
      display.setTextSize(2); display.setCursor(36, 35); display.print(caloriesBurned, 1); 
    } 
    else {                                              
      display.setTextSize(2); display.setCursor(0, 0); display.print("R:"); display.print(targetPerSet); 
      display.setCursor(55, 0); display.print("S:"); display.print(currentSet); display.print("/"); display.print(totalSets); 
      display.drawLine(0, 17, 128, 17, WHITE);
      
      if (workoutState == STATE_IDLE) {                 
        display.setTextSize(1); display.setCursor(34, 19); display.print("- READY -"); 
        display.setTextSize(1); display.setCursor(31, 55); display.print("Press START"); 
        int digits = (totalCount < 10) ? 1 : (totalCount < 100) ? 2 : 3;
        int cx = (128 - digits * 18) / 2; display.setTextSize(3); display.setCursor(cx, 32); display.print(totalCount);
      } 
      else {                                            
        display.setTextSize(1); display.setCursor(0, 20); display.print("PROGRESS: "); display.print(count); display.print(" / "); display.print(targetPerSet); 
        int digits = (count < 10) ? 1 : (count < 100) ? 2 : 3; int cx = (128 - digits * 18) / 2; 
        display.setTextSize(3); display.setCursor(cx, 34); display.print(count);
      }
    }
  }
  display.display(); 
}

// 🆕 ------------------------------------------------------------------------------------------
// ฟังก์ชันอ่านค่าระยะทางจากเซนเซอร์เลเซอร์ VL53L0X (แปลงค่าจาก มิลลิเมตร เป็น เซนติเมตร)
// ------------------------------------------------------------------------------------------
long getDistance() {
  VL53L0X_RangingMeasurementData_t measure;
  lox.rangingTest(&measure, false); 

  if (measure.RangeStatus != 4) {   
    long distance_cm = measure.RangeMilliMeter / 10;
    return distance_cm;
  }
  return -1;
}

// ==========================================================================================
// ฟังก์ชันโหมดตั้งค่า (ปรับลด delay บางส่วน)
// ==========================================================================================
void enterSensTuningMode() {
  beepConfirm(); delay(100); beepConfirm(); delay(100); beepConfirm(); 
  
  // รอให้ปล่อยปุ่ม (ใช้ while พร้อม checkBuzzer)
  unsigned long releaseStart = millis();
  while ((digitalRead(BTN_TARGET) == LOW || digitalRead(BTN_SET) == LOW) && (millis() - releaseStart < 5000)) { 
    checkBuzzer();
    display.clearDisplay(); display.setTextColor(WHITE);
    display.setTextSize(1); display.setCursor(18, 2); display.print("SET COUNT COOLDOWN");
    display.drawLine(0, 15, 128, 15, WHITE);
    display.setTextSize(3); display.setCursor(22, 23); display.print(countCooldownMs);
    display.setTextSize(2); display.print(" ms");
    display.setTextSize(1); display.setCursor(12, 54); display.print("- PLEASE RELEASE -"); display.display(); 
    delay(20); 
  }
  delay(200); 

  bool inTuning = true; int currentTunePage = 0; unsigned long buttonHoldTime = millis();
  while (inTuning) { 
    checkBuzzer(); display.clearDisplay(); display.setTextColor(WHITE);
    if (currentTunePage == 0) { 
      display.setTextSize(1); display.setCursor(18, 2); display.print("SET COUNT COOLDOWN");
      display.drawLine(0, 15, 128, 15, WHITE);
      display.setTextSize(3); display.setCursor(22, 23); display.print(countCooldownMs);
      display.setTextSize(2); display.print(" ms");
    } else {                    
      display.setTextSize(1); display.setCursor(18, 2); display.print("SET SENSOR REFRESH");
      display.drawLine(0, 15, 128, 15, WHITE);
      display.setTextSize(3); display.setCursor(28, 23); display.print(sensorIntervalMs);
      display.setTextSize(2); display.print(" ms");
    }
    display.setTextSize(1); display.setCursor(5, 54); display.print("TG(+)|SET(-)|ST(NEXT)"); display.display();

    if (isButtonPressed(BTN_TARGET) && (millis() - buttonHoldTime) > 150) { 
      if (currentTunePage == 0) { countCooldownMs += 50; if (countCooldownMs > 600) countCooldownMs = 100; } 
      else { sensorIntervalMs += 5; if (sensorIntervalMs > 100) sensorIntervalMs = 20; }
      beepIncrease(); 
      buttonHoldTime = millis();
    }
    if (isButtonPressed(BTN_SET) && (millis() - buttonHoldTime) > 150) {    
      if (currentTunePage == 0) { countCooldownMs -= 50; if (countCooldownMs < 100) countCooldownMs = 600; } 
      else { sensorIntervalMs -= 5; if (sensorIntervalMs < 20) sensorIntervalMs = 100; }
      beepDecrease(); 
      buttonHoldTime = millis();
    }
    if (isButtonPressed(BTN_START) && (millis() - buttonHoldTime) > 300) {  
      beepConfirm();
      if (currentTunePage == 0) {
        currentTunePage = 1; 
        while(isButtonPressed(BTN_START)) { 
          delay(10); 
          checkBuzzer();
        } 
        delay(200); 
      } else { 
        writeEEPROM_Int(ADDR_COOLDOWN, countCooldownMs); 
        writeEEPROM_Int(ADDR_INTERVAL, sensorIntervalMs);
        inTuning = false; 
        beepConfirm();
      }
      buttonHoldTime = millis();
    }
    delay(10);
  }
}

void enterWeightConfigMode() {
  beepConfirm(); delay(150); beepConfirm(); 
  bool inConfig = true; unsigned long buttonHoldTime = millis();
  while (inConfig) {                              
    checkBuzzer(); display.clearDisplay(); display.setTextColor(WHITE); 
    display.setTextSize(1); display.setCursor(15, 5); display.print("WEIGHT SETTING"); 
    display.drawLine(0, 15, 128, 15, WHITE);     
    display.setTextSize(3); display.setCursor(20, 23); display.print(bodyWeight, 1); display.setTextSize(2); display.print(" kg");
    display.setTextSize(1); display.setCursor(5, 54); display.print("TG(+)|SET(-)|ST(OK)"); display.display();                            

    if (isButtonPressed(BTN_TARGET) && (millis() - buttonHoldTime) > 150) { 
      bodyWeight += 0.5f; if (bodyWeight > 150.0f) bodyWeight = 30.0f; 
      beepIncrease(); 
      buttonHoldTime = millis();
    }
    if (isButtonPressed(BTN_SET) && (millis() - buttonHoldTime) > 150) {    
      bodyWeight -= 0.5f; if (bodyWeight < 30.0f) bodyWeight = 150.0f; 
      beepDecrease(); 
      buttonHoldTime = millis();
    }
    if (isButtonPressed(BTN_START) && (millis() - buttonHoldTime) > 400) {  
      writeEEPROM_Float(ADDR_WEIGHT, bodyWeight);
      if (!isEEPROMError) { beepConfirm(); inConfig = false; } 
      buttonHoldTime = millis();                  
    }
    delay(10);                                    
  }
}

// ==========================================================================================
// ฟังก์ชัน Setup
// ==========================================================================================
void setup() {
  Serial.begin(115200);                           
  pinMode(BUZZER_PIN, OUTPUT); 
  pinMode(BTN_TARGET, INPUT_PULLUP); pinMode(BTN_SET, INPUT_PULLUP); 
  pinMode(BTN_RESET, INPUT_PULLUP);  pinMode(BTN_START, INPUT_PULLUP); 
  pinMode(BTN_TIMER, INPUT_PULLUP);  pinMode(SWITCH_MODE, INPUT_PULLUP); 
  
  ledcSetup(0, 2000, 8);               
  ledcAttachPin(BUZZER_PIN, 0);        
  Wire.begin();                                   
  if(!display.begin(SSD1306_SWITCHCAPVCC, 0x3C)) { for(;;); } 

  display.clearDisplay(); display.setTextColor(WHITE); display.setTextSize(2); 
  display.setCursor(10, 5); display.print("PUSH-UP"); display.setCursor(10, 22); display.print("COUNTER");
  display.drawLine(0, 40, 128, 40, WHITE); display.setTextSize(1); 
  display.setCursor(0, 45); display.print("FW: "); display.print(FW_VERSION); 
  display.setCursor(0, 55); display.print("Date: "); display.print(FW_DATE); display.display(); 
  delay(1500);                                    

  if (!lox.begin()) {
    isLaserError = true;
  }

  targetPerSet    = readEEPROM_Int(ADDR_REPS);       
  totalSets       = readEEPROM_Int(ADDR_SETS);
  threshDown      = readEEPROM_Int(ADDR_TH_DOWN);    
  threshUp        = readEEPROM_Int(ADDR_TH_UP);
  bodyWeight      = readEEPROM_Float(ADDR_WEIGHT);   
  restDurationSec = readEEPROM_Int(ADDR_REST_TM);
  countCooldownMs = readEEPROM_Int(ADDR_COOLDOWN);  
  sensorIntervalMs = readEEPROM_Int(ADDR_INTERVAL); 
  screenTimeoutMin = readEEPROM_Int(ADDR_SCR_TIMEOUT); 

  if (targetPerSet <= 0 || targetPerSet > 99)   targetPerSet = 10;
  if (totalSets <= 0    || totalSets > 20)      totalSets = 1;
  if (threshDown <= 0   || threshDown > 50)     threshDown = 15;
  if (threshUp <= 0     || threshUp > 80)       threshUp = 25;
  if (bodyWeight <= 20.0f|| bodyWeight > 150.0f)  bodyWeight = 70.0f;
  if (restDurationSec < 0 || restDurationSec > 60) restDurationSec = 3;
  if (countCooldownMs < 100 || countCooldownMs > 600) countCooldownMs = 400; 
  if (sensorIntervalMs < 20 || sensorIntervalMs > 100) sensorIntervalMs = 60; 
  if (screenTimeoutMin < 0  || screenTimeoutMin > 60)  screenTimeoutMin = 2; 

  // ✅ ตรวจสอบและแก้ไข Threshold
  validateThresholds();

  isOnlineMode = (digitalRead(SWITCH_MODE) == HIGH); 

  if (!isOnlineMode) {                              
    display.clearDisplay(); display.setCursor(10, 25); display.setTextSize(2); display.print("-OFFLINE-"); display.display(); delay(1500); 
  } else {             
    display.clearDisplay(); display.setCursor(10, 20); display.setTextSize(1); display.print("Connecting WiFi..."); display.display(); 
    
    AsyncWiFiManager wifiManager(&server, &dns);  
    wifiManager.setConfigPortalTimeout(30);       
    if (!wifiManager.autoConnect("PushUp-Counter-AP")) { 
      isOnlineMode = false;                       
      display.clearDisplay(); display.setCursor(10, 25); display.setTextSize(2); display.print("TIMEOUT:"); display.setCursor(10, 42); display.print("OFFLINE"); display.display(); delay(2000);
    } else {                                      
      display.clearDisplay(); display.setCursor(15, 10); display.setTextSize(1); display.print("WiFi Connected!"); display.setCursor(0, 32); display.setTextSize(2); display.print(WiFi.localIP().toString()); display.display(); delay(4000);
    }

    if (isOnlineMode) {                            
      server.on("/", HTTP_GET, [](AsyncWebServerRequest *request){ request->send(200, "text/html", getHTML()); }); 
      server.on("/start", HTTP_GET, [](AsyncWebServerRequest *request){ 
        if (isScreenSleeping) { 
          resetSleepTimer(); 
          // ✅ ไม่เรียก updateDisplay() ทันที ให้ loop ถัดไปจัดการ
          request->send(200, "text/plain", "WOKEUP"); 
          return; 
        }
        resetSleepTimer(); 
        triggerStartPause(); 
        beepStartStop(); 
        updateDisplay(); 
        request->send(200, "text/plain", "OK"); 
      });
      server.on("/reset", HTTP_GET, [](AsyncWebServerRequest *request){ 
        if (isScreenSleeping) { 
          resetSleepTimer(); 
          request->send(200, "text/plain", "WOKEUP"); 
          return; 
        }
        resetSleepTimer(); 
        triggerReset(); 
        beepConfirm(); 
        updateDisplay(); 
        request->send(200, "text/plain", "OK"); 
      });
      server.on("/data", HTTP_GET, [](AsyncWebServerRequest *request){ 
        String json = "{\"total\":" + String(totalCount) + ",\"cSet\":" + String(currentSet) + ",\"tSet\":" + String(totalSets) + ",\"count\":" + String(count) + ",\"target\":"+ String(targetPerSet) + ",\"calories\":" + String(caloriesBurned, 2) + ",\"wTime\":\"" + getWorkoutTimeString() + "\"" + ",\"uTime\":\"" + getSystemUptimeString() + "\"" + ",\"state\":" + String((int)workoutState) + ",\"eeErr\":" + String(isEEPROMError ? 1 : 0) + ",\"lsErr\":" + String(isLaserError ? 1 : 0) + "}";
        request->send(200, "application/json", json); 
      });
      server.begin();                              
    }
  }
  lastActivityTime = millis(); 
  updateDisplay();                                
}

// ==========================================================================================
// ฟังก์ชัน Loop หลัก (🔧 FIXED: Screen Wake-up Bug)
// ==========================================================================================
void loop() {
  checkBuzzer();                                  
  checkErrorBeep();  // ✅ ตรวจสอบ Error Beep แบบ Non-Blocking
  
  // 🔧 จัดการ Wake-up Pending แบบ Non-Blocking (ไม่ใช้ delay)
  if (wakeupPending) {
    if (millis() - wakeupStartTime > 50) {  // รอ 50ms ให้จอ OLED เสถียร
      wakeupPending = false;
      updateDisplay();
    }
    return;  // ข้ามการทำงานอื่นระหว่างกำลังตื่น
  }
  
  // ✅ แสดงข้อความเตือน Threshold (Non-Blocking)
  if (thresholdWarningActive) {
    showThresholdWarning();
    return;  // 🔧 เพิ่ม return เพื่อไม่ให้ทำงานอื่นระหว่างแสดง warning
  }

  // ✅ EEPROM Error แบบ Non-Blocking (ใช้ millis แทน delay)
  if (isEEPROMError) {                            
    static unsigned long lastErrUpdate = 0;
    static unsigned long lastErrCheck = 0;
    
    if (millis() - lastErrUpdate > 1000) { 
      updateDisplay(); 
      lastErrUpdate = millis(); 
    }
    
    // ตรวจสอบ EEPROM ทุก 500ms (ไม่ใช้ delay)
    if (millis() - lastErrCheck > 500) {
      lastErrCheck = millis();
      Wire.beginTransmission(EEPROM_I2C_ADDR); 
      Wire.write(0); 
      Wire.write(0);
      if (Wire.endTransmission() == 0) { 
        isEEPROMError = false; 
        updateDisplay(); 
      }
    }
    return;  // ยังคง return เพื่อไม่ให้ทำงานอื่น แต่ไม่ใช้ delay
  }

  // ✅ Laser Error แบบ Non-Blocking (ใช้ millis แทน delay)
  if (isLaserError) {
    static unsigned long lastLaserUpdate = 0;
    static unsigned long lastLaserCheck = 0;
    
    if (millis() - lastLaserUpdate > 1000) { 
      updateDisplay(); 
      lastLaserUpdate = millis(); 
    }
    
    // ตรวจสอบ Laser ทุก 1000ms (ไม่ใช้ delay)
    if (millis() - lastLaserCheck > 1000) {
      lastLaserCheck = millis();
      if (lox.begin()) { 
        isLaserError = false; 
        updateDisplay(); 
      }
    }
    return;  // ยังคง return เพื่อไม่ให้ทำงานอื่น แต่ไม่ใช้ delay
  }

  if ((workoutState == STATE_IDLE || workoutState == STATE_COMPLETE) && !isScreenSleeping) {
    if (screenTimeoutMin > 0 && (millis() - lastActivityTime > ((unsigned long)screenTimeoutMin * 60000))) { 
      display.ssd1306_command(SSD1306_DISPLAYOFF); 
      isScreenSleeping = true;                    
      targetBtnActive = false; setBtnActive = false;
      resetButtonPressed = false; timerButtonPressed = false; comboActive = false;
    }
  }

  if (workoutState == STATE_IDLE && isButtonPressed(BTN_TARGET) && isButtonPressed(BTN_SET)) {
    if (isScreenSleeping) { 
      resetSleepTimer(); 
      // 🔧 ลบ delay(500) ออก
      return; 
    } 
    if (!comboActive) { comboActive = true; comboPressStartTime = millis(); } 
    if (comboActive && (millis() - comboPressStartTime > 2000)) { 
      comboActive = false; enterSensTuningMode(); resetSleepTimer(); updateDisplay(); lastDebounceTime = millis(); 
    }
  } else { comboActive = false; }

  if (workoutState == STATE_RESTING) {            
    unsigned long elapsed = millis() - restStartTime; 
    int countdown = (restDurationSec) - (elapsed / 1000); 
    if (countdown != lastRestCountdown) { lastRestCountdown = countdown; updateDisplay(); } 
    if (elapsed >= ((unsigned long)restDurationSec * 1000)) {             
      currentSet++; count = 0; workoutState = STATE_RUNNING; workoutStartTime = millis();                
      lastRestCountdown = -1; beepConfirm(); updateDisplay();                
    }
  }

  if (isButtonPressed(BTN_TIMER)) {            
    if (!timerButtonPressed) { timerButtonPressed = true; timerPressStartTime = millis(); } 
  }  
  else if (!isButtonPressed(BTN_TIMER) && timerButtonPressed) { 
    timerButtonPressed = false;
    if (isScreenSleeping) { 
      resetSleepTimer(); 
      lastDebounceTime = millis(); 
      return;  // 🔧 ไม่เรียก updateDisplay() ทันที
    } 
    resetSleepTimer(); 

    if (currentDisplayMode == DISPLAY_NORMAL)            { currentDisplayMode = DISPLAY_WORKOUT_TM; } 
    else if (currentDisplayMode == DISPLAY_WORKOUT_TM)   { currentDisplayMode = DISPLAY_SYSTEM_UPTM; } 
    else if (currentDisplayMode == DISPLAY_SYSTEM_UPTM)  { currentDisplayMode = DISPLAY_THRESH_DOWN; } 
    else if (currentDisplayMode == DISPLAY_THRESH_DOWN)  { currentDisplayMode = DISPLAY_THRESH_UP; }    
    else if (currentDisplayMode == DISPLAY_THRESH_UP)    { currentDisplayMode = DISPLAY_REST_TIME; }
    else if (currentDisplayMode == DISPLAY_REST_TIME)    { currentDisplayMode = DISPLAY_SCR_TIMEOUT; } 
    else                                                 { currentDisplayMode = DISPLAY_NORMAL; }      
    beepClick(); updateDisplay(); lastDebounceTime = millis(); 
  }

  if (isButtonPressed(BTN_START) && (millis() - lastDebounceTime) > 400) { 
    if (isScreenSleeping) { 
      resetSleepTimer(); 
      lastDebounceTime = millis(); 
      return;  // 🔧 ไม่เรียก updateDisplay() ทันที
    } 
    resetSleepTimer();

    if (currentDisplayMode != DISPLAY_NORMAL) { currentDisplayMode = DISPLAY_NORMAL; } 
    else { triggerStartPause(); } 
    beepStartStop(); updateDisplay(); lastDebounceTime = millis();
  }

  // 🔧 FIXED: เมื่อหน้าจอหลับและกดปุ่ม ให้ resetSleepTimer() โดยไม่มี delay
  if (isScreenSleeping && (isButtonPressed(BTN_TARGET) || isButtonPressed(BTN_SET) || isButtonPressed(BTN_RESET))) {
    resetSleepTimer(); 
    lastDebounceTime = millis(); 
    // 🔧 ลบ delay(300) ออก
    return;
  }

  // ----------------------------------------------------------------------------------------
  // โซนตั้งค่าโหมดต่างๆ
  // ----------------------------------------------------------------------------------------
  if (currentDisplayMode == DISPLAY_THRESH_DOWN) { 
    if (isButtonPressed(BTN_TARGET) && !comboActive) {       
      resetSleepTimer();
      if (!targetBtnActive) { targetBtnActive = true; targetBtnPressStart = millis(); lastRepeatTime = millis(); }
      if (millis() - targetBtnPressStart > 500 && millis() - lastRepeatTime > 150) {  
        threshDown++; 
        if (threshDown > 50) threshDown = 5; 
        // ✅ ตรวจสอบให้ threshDown < threshUp
        if (threshDown >= threshUp) threshDown = threshUp - 5;
        if (threshDown < 5) threshDown = 5;
        updateDisplay(); 
        beepIncrease(); 
        lastRepeatTime = millis();
      }
    } 
    else if (!isButtonPressed(BTN_TARGET) && targetBtnActive) {
      targetBtnActive = false;
      if (millis() - targetBtnPressStart <= 500) { 
        threshDown++; 
        if (threshDown > 50) threshDown = 5; 
        if (threshDown >= threshUp) threshDown = threshUp - 5;
        if (threshDown < 5) threshDown = 5;
        beepIncrease(); 
      } 
      updateDisplay(); 
      writeEEPROM_Int(ADDR_TH_DOWN, threshDown); 
      validateThresholds();  // ✅ ตรวจสอบหลังบันทึก
    }
    if (isButtonPressed(BTN_SET) && !comboActive) {          
      resetSleepTimer();
      if (!setBtnActive) { setBtnActive = true; setBtnPressStart = millis(); lastRepeatTime = millis(); }
      if (millis() - setBtnPressStart > 500 && millis() - lastRepeatTime > 150) {  
        threshDown--; 
        if (threshDown < 5) threshDown = 50; 
        if (threshDown >= threshUp) threshDown = threshUp - 5;
        if (threshDown < 5) threshDown = 5;
        updateDisplay(); 
        beepDecrease(); 
        lastRepeatTime = millis();
      }
    } 
    else if (!isButtonPressed(BTN_SET) && setBtnActive) {
      setBtnActive = false;
      if (millis() - setBtnPressStart <= 500) { 
        threshDown--; 
        if (threshDown < 5) threshDown = 50; 
        if (threshDown >= threshUp) threshDown = threshUp - 5;
        if (threshDown < 5) threshDown = 5;
        beepDecrease(); 
      } 
      updateDisplay(); 
      writeEEPROM_Int(ADDR_TH_DOWN, threshDown); 
      validateThresholds();  // ✅ ตรวจสอบหลังบันทึก
    }
    return; 
  }
  
  if (currentDisplayMode == DISPLAY_THRESH_UP) { 
    if (isButtonPressed(BTN_TARGET) && !comboActive) {       
      resetSleepTimer();
      if (!targetBtnActive) { targetBtnActive = true; targetBtnPressStart = millis(); lastRepeatTime = millis(); }
      if (millis() - targetBtnPressStart > 500 && millis() - lastRepeatTime > 150) {  
        threshUp++; 
        if (threshUp > 80) threshUp = 10; 
        if (threshDown >= threshUp) threshUp = threshDown + 5;
        if (threshUp > 80) threshUp = 80;
        updateDisplay(); 
        beepIncrease(); 
        lastRepeatTime = millis();
      }
    } 
    else if (!isButtonPressed(BTN_TARGET) && targetBtnActive) {
      targetBtnActive = false;
      if (millis() - targetBtnPressStart <= 500) { 
        threshUp++; 
        if (threshUp > 80) threshUp = 10; 
        if (threshDown >= threshUp) threshUp = threshDown + 5;
        if (threshUp > 80) threshUp = 80;
        beepIncrease(); 
      } 
      updateDisplay(); 
      writeEEPROM_Int(ADDR_TH_UP, threshUp); 
      validateThresholds();  // ✅ ตรวจสอบหลังบันทึก
    }
    if (isButtonPressed(BTN_SET) && !comboActive) {          
      resetSleepTimer();
      if (!setBtnActive) { setBtnActive = true; setBtnPressStart = millis(); lastRepeatTime = millis(); }
      if (millis() - setBtnPressStart > 500 && millis() - lastRepeatTime > 150) {  
        threshUp--; 
        if (threshUp < 10) threshUp = 80; 
        if (threshDown >= threshUp) threshUp = threshDown + 5;
        if (threshUp > 80) threshUp = 80;
        updateDisplay(); 
        beepDecrease(); 
        lastRepeatTime = millis();
      }
    } 
    else if (!isButtonPressed(BTN_SET) && setBtnActive) {
      setBtnActive = false;
      if (millis() - setBtnPressStart <= 500) { 
        threshUp--; 
        if (threshUp < 10) threshUp = 80; 
        if (threshDown >= threshUp) threshUp = threshDown + 5;
        if (threshUp > 80) threshUp = 80;
        beepDecrease(); 
      } 
      updateDisplay(); 
      writeEEPROM_Int(ADDR_TH_UP, threshUp); 
      validateThresholds();  // ✅ ตรวจสอบหลังบันทึก
    }
    return;
  }

  if (currentDisplayMode == DISPLAY_REST_TIME) { 
    if (isButtonPressed(BTN_TARGET) && !comboActive) {       
      resetSleepTimer();
      if (!targetBtnActive) { targetBtnActive = true; targetBtnPressStart = millis(); lastRepeatTime = millis(); }
      if (millis() - targetBtnPressStart > 500 && millis() - lastRepeatTime > 150) {  
        restDurationSec++; if (restDurationSec > 60) restDurationSec = 0; updateDisplay(); 
        beepIncrease(); lastRepeatTime = millis();
      }
    } 
    else if (!isButtonPressed(BTN_TARGET) && targetBtnActive) {
      targetBtnActive = false;
      if (millis() - targetBtnPressStart <= 500) { restDurationSec++; if (restDurationSec > 60) restDurationSec = 0; beepIncrease(); } 
      updateDisplay(); writeEEPROM_Int(ADDR_REST_TM, restDurationSec);
    }
    if (isButtonPressed(BTN_SET) && !comboActive) {          
      resetSleepTimer();
      if (!setBtnActive) { setBtnActive = true; setBtnPressStart = millis(); lastRepeatTime = millis(); }
      if (millis() - setBtnPressStart > 500 && millis() - lastRepeatTime > 150) {  
        restDurationSec--; if (restDurationSec < 0) restDurationSec = 60; updateDisplay(); 
        beepDecrease(); lastRepeatTime = millis();
      }
    } 
    else if (!isButtonPressed(BTN_SET) && setBtnActive) {
      setBtnActive = false;
      if (millis() - setBtnPressStart <= 500) { restDurationSec--; if (restDurationSec < 0) restDurationSec = 60; beepDecrease(); } 
      updateDisplay(); writeEEPROM_Int(ADDR_REST_TM, restDurationSec); 
    }
    return;
  }

  if (currentDisplayMode == DISPLAY_SCR_TIMEOUT) {
    if (isButtonPressed(BTN_TARGET) && !comboActive) {       
      resetSleepTimer();
      if (!targetBtnActive) { targetBtnActive = true; targetBtnPressStart = millis(); lastRepeatTime = millis(); }
      if (millis() - targetBtnPressStart > 500 && millis() - lastRepeatTime > 150) {  
        screenTimeoutMin++; if (screenTimeoutMin > 60) screenTimeoutMin = 0; updateDisplay(); 
        beepIncrease(); lastRepeatTime = millis();
      }
    } 
    else if (!isButtonPressed(BTN_TARGET) && targetBtnActive) { 
      targetBtnActive = false;
      if (millis() - targetBtnPressStart <= 500) { screenTimeoutMin++; if (screenTimeoutMin > 60) screenTimeoutMin = 0; beepIncrease(); } 
      updateDisplay(); writeEEPROM_Int(ADDR_SCR_TIMEOUT, screenTimeoutMin); 
    }
    if (isButtonPressed(BTN_SET) && !comboActive) {          
      resetSleepTimer();
      if (!setBtnActive) { setBtnActive = true; setBtnPressStart = millis(); lastRepeatTime = millis(); }
      if (millis() - setBtnPressStart > 500 && millis() - lastRepeatTime > 150) {  
        screenTimeoutMin--; if (screenTimeoutMin < 0) screenTimeoutMin = 60; updateDisplay(); 
        beepDecrease(); lastRepeatTime = millis();
      }
    } 
    else if (!isButtonPressed(BTN_SET) && setBtnActive) {    
      setBtnActive = false;
      if (millis() - setBtnPressStart <= 500) { screenTimeoutMin--; if (screenTimeoutMin < 0) screenTimeoutMin = 60; beepDecrease(); } 
      updateDisplay(); writeEEPROM_Int(ADDR_SCR_TIMEOUT, screenTimeoutMin); 
    }
    return; 
  }

  if (workoutState != STATE_RUNNING && (currentDisplayMode == DISPLAY_WORKOUT_TM || currentDisplayMode == DISPLAY_SYSTEM_UPTM) && (millis() - lastTimerUpdate > 500)) {
    updateDisplay(); lastTimerUpdate = millis();  
  }

  // ============= โหมด IDLE (หน้าหลัก) - ตั้งค่า Target และ Sets =============
  if (workoutState == STATE_IDLE && currentDisplayMode == DISPLAY_NORMAL) {               
    // ============= ปุ่ม BTN_TARGET (Target Per Set) =============
    if (isButtonPressed(BTN_TARGET) && !comboActive) {       
      resetSleepTimer();
      if (!targetBtnActive) { 
        targetBtnActive = true; 
        targetBtnPressStart = millis(); 
        lastRepeatTime = millis(); 
      }
      
      if (millis() - targetBtnPressStart > 500 && millis() - lastRepeatTime > 200) {  
        targetPerSet--;                    
        if (targetPerSet < 1) targetPerSet = 99; 
        updateDisplay(); 
        beepDecrease();
        lastRepeatTime = millis();
      }
    } 
    else if (!isButtonPressed(BTN_TARGET) && targetBtnActive) {
      targetBtnActive = false;
      
      if (millis() - targetBtnPressStart <= 500) { 
        targetPerSet++;                    
        if (targetPerSet > 99) targetPerSet = 1; 
        updateDisplay(); 
        beepIncrease();
      } 
      writeEEPROM_Int(ADDR_REPS, targetPerSet); 
    }
    
    // ============= ปุ่ม BTN_SET (Total Sets) =============
    if (isButtonPressed(BTN_SET) && !comboActive) {          
      resetSleepTimer();
      if (!setBtnActive) { 
        setBtnActive = true; 
        setBtnPressStart = millis(); 
        lastRepeatTime = millis(); 
      }
      
      if (millis() - setBtnPressStart > 500 && millis() - lastRepeatTime > 200) {  
        totalSets--;                       
        if (totalSets < 1) totalSets = 20; 
        updateDisplay(); 
        beepDecrease();
        lastRepeatTime = millis();
      }
    } 
    else if (!isButtonPressed(BTN_SET) && setBtnActive) {
      setBtnActive = false;
      
      if (millis() - setBtnPressStart <= 500) { 
        totalSets++;                       
        if (totalSets > 20) totalSets = 1; 
        updateDisplay(); 
        beepIncrease();
      } 
      writeEEPROM_Int(ADDR_SETS, totalSets);    
    }
  }

  // ============= ปุ่ม RESET (กดสั้นรีเซ็ต, กดค้างตั้งค่าน้ำหนัก) =============
  if (workoutState == STATE_IDLE || workoutState == STATE_COMPLETE) { 
    if (isButtonPressed(BTN_RESET)) {          
      if (!resetButtonPressed) { resetButtonPressed = true; resetPressStartTime = millis(); } 
      if (resetButtonPressed && (millis() - resetPressStartTime > 2000)) { 
        resetButtonPressed = false; enterWeightConfigMode(); resetSleepTimer(); updateDisplay(); lastDebounceTime = millis();              
      }
    } else if (!isButtonPressed(BTN_RESET) && resetButtonPressed) { 
      resetButtonPressed = false;
      if ((millis() - resetPressStartTime) < 2000 && (millis() - lastDebounceTime) > 500) { 
        resetSleepTimer(); triggerReset(); beepConfirm(); updateDisplay(); lastDebounceTime = millis();              
      }
    }
  }

  // 🆕 ----------------------------------------------------------------------------------------
  // โซนประมวลผลเซนเซอร์เลเซอร์ VL53L0X
  // ----------------------------------------------------------------------------------------
  if (workoutState == STATE_RUNNING && currentDisplayMode == DISPLAY_NORMAL && (millis() - lastMeasureTime > sensorIntervalMs)) { 
    long distance = getDistance(); lastMeasureTime = millis(); 
    if (distance > 2 && distance < 80) { 
      
      if (distance < threshDown && !isDown && (millis() - lastCountTime > countCooldownMs)) { isDown = true; }
      
      if (distance > threshUp && isDown && (millis() - lastCountTime > countCooldownMs)) {
        isDown = false; lastCountTime = millis(); count++; totalCount++;                    
        
        // 🔥 สูตรคำนวณแคลอรี:
        // ค่า 0.0031 มาจาก MET (Metabolic Equivalent of Task) สำหรับ Push-up ≈ 3.5 MET
        // สูตร: Calories = MET × Weight(kg) × Duration(hours)
        // สำหรับ 1 rep: 3.5 MET × Weight(kg) × (1/60/60) hours ≈ 0.000972 × Weight
        // แต่เนื่องจาก push-up มีความเข้มข้นสูง ปรับเป็น 0.0031 × Weight
        // ที่มา: Compendium of Physical Activities (Ainsworth et al., 2011)
        caloriesBurned += bodyWeight * 0.0031f; 
        lastActivityTime = millis();            

        if (count >= targetPerSet) {              
          totalElapsedTime += (millis() - workoutStartTime); 
          if (currentSet < totalSets) { 
            beepConfirm(); 
            restStartTime = millis(); 
            workoutState = STATE_RESTING; 
          } else { 
            beepComplete();  // ✅ Non-Blocking ใช้ silence slot
            workoutState = STATE_COMPLETE; 
          } 
        } else { 
          beepClick();  // ✅ Non-Blocking ไม่มี delay
        } 
        updateDisplay();                          
      }
    }
  }
}
