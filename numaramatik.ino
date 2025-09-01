/*
  GÖZ: Uyanış animasyonu → Daktilo ile numara → IDLE eğlenceli bakış → Uyku animasyonu (Zzz) → Derin uyku
  Donanım: UNO/Nano + HC-SR501 (PIR) + SSD1306 128x64 I2C (0x3C)
  Bağlantı: OLED VCC->5V, GND->GND, SDA->A4, SCL->A5  |  PIR OUT->D2
*/

#include <Wire.h>
#include <Adafruit_GFX.h>
#include <Adafruit_SSD1306.h>
#include <avr/sleep.h>
#include <avr/interrupt.h>

#define W 128
#define H 64
#define OLED_ADDR 0x3C
Adafruit_SSD1306 display(W, H, &Wire, -1);

const int PIR_PIN = 2;

// ---- Kullanıcı ayarları ----
const char* MESSAGE = "NUMARAM:\n0543\n123 45 67";
const uint16_t TYPE_SPEED_MS   = 40;      // daktilo hız (ms/harf)
const uint16_t AFTER_SHOW_MS   = 7000;    // metin ekranda kalma
const uint16_t IDLE_FPS        = 30;      // idle anim akıcılığı
const uint16_t PIR_COOLDOWN_MS = 1500;    // yalancı tetik filtresi

// IDLE'da ne kadar sonra uyku animasyonu başlasın? (0 => hiç uyuma)
const unsigned long SLEEP_AFTER_IDLE_MS = 7000; // 7 sn

// Uyanış/uyku animasyon süreleri
const uint16_t WAKE_ANIM_MS  = 1500;
const uint16_t SLEEP_ANIM_MS = 1200;

// ---- Göz boyut/konum ----
struct EyeBox { int16_t cx, cy, w, h, r; };
EyeBox L0  = { 38, 34, 26, 22, 5 };   // temel (hedef) ölçüler
EyeBox R0  = { 90, 34, 26, 22, 5 };

// ---- Eğlenceli efekt zamanlayıcıları (IDLE) ----
unsigned long nextBlinkAt = 0, nextWinkAt = 0, nextSquintAt = 0, nextSaccadeAt = 0;
// kapak açıklığı (0: açık, 1: kapalı)
float lidL=0.0f, lidR=0.0f;
// aktif efektler
bool blinkActive=false, winkL=false, winkR=false, squintActive=false;
unsigned long effectT0=0;
uint16_t effClose=120, effHold=90, effOpen=120;
bool pendingDoubleBlink=false;
// bakış ofsetleri
int dx=0, dy=0; float fx=0, fy=0; int tx=0, ty=0;

// ---- Zzz animasyonu (uykuya geçerken) ----
struct Zzz { float x, y, vy; uint8_t size; unsigned long born; };
Zzz zzzs[3];

// ---- Durum makinesi ----
enum Mode { SLEEPING, WAKE_ANIM, TYPING, HOLD, IDLE, SLEEP_ANIM };
Mode mode = SLEEPING;

unsigned long lastFrame=0, lastType=0, modeStart=0, lastPirHigh=0;
String wrapped; size_t typedLen=0;
bool prevPir=false;
unsigned long rearmAt=0;
volatile bool wokeFromPir=false;

// ---- yardımcılar ----
float tri01(unsigned long ms, unsigned long period){
  unsigned long t = ms % period; float p = (float)t/period;
  return (p<0.5f)?(p*2.0f):(2.0f-p*2.0f);
}
float clamp01(float x){ if(x<0) return 0; if(x>1) return 1; return x; }
long  rnd(long a,long b){ return random(a, b+1); } // [a..b]
float easeOutCubic(float t){ if(t<0) t=0; if(t>1) t=1; float u=1-t; return 1-u*u*u; }
float easeInOut(float t){ if(t<0) t=0; if(t>1) t=1; return (t<0.5)?(2*t*t):(1- pow(-2*t+2,2)/2); }

String wrapText(const String& txt, int16_t maxWidth){
  display.setTextSize(1); display.setTextWrap(false); display.setFont(NULL);
  int16_t x1,y1; uint16_t w,h; String out="", line="", word="";
  for (unsigned i=0;i<=txt.length();i++){
    char c=(i<txt.length())?txt[i]:' ';
    if(c==' '||c=='\n'||i==txt.length()){
      String attempt=line; if(line.length()>0) attempt+=" "; attempt+=word;
      display.getTextBounds(attempt.c_str(),0,0,&x1,&y1,&w,&h);
      if (w>maxWidth && line.length()>0){ out+=line+"\n"; line=word; } else { line=attempt; }
      word=""; if(c=='\n'){ out+=line+"\n"; line=""; }
    } else word+=c;
  }
  if(line.length()>0) out+=line;
  return out;
}

// ---- çizimler ----
void drawSolidEye(const EyeBox &e){
  int16_t x = e.cx - e.w/2, y = e.cy - e.h/2;
  display.fillRoundRect(x, y, e.w, e.h, e.r, SSD1306_WHITE);
}

void maskEyelidsOne(const EyeBox &e, float lid){
  int16_t x = e.cx - e.w/2;
  if(lid >= 1.0f){
    display.drawFastHLine(x, e.cy, e.w, SSD1306_WHITE);
    return;
  }
  int16_t y = e.cy - e.h/2;
  int openHalf = (int)((e.h/2.0f)*(1.0f - lid));
  display.fillRect(x, y, e.w, (e.h/2 - openHalf), SSD1306_BLACK);             // üst
  display.fillRect(x, e.cy + openHalf, e.w, (e.h/2 - openHalf), SSD1306_BLACK); // alt
}

EyeBox scaleEye(const EyeBox &base, float s, int offx, int offy){
  EyeBox e = base;
  e.w = (int)(base.w * (0.75f + 0.25f*s));    // küçükten normale büyüt
  e.h = (int)(base.h * (0.75f + 0.25f*s));
  e.cx = base.cx + offx;
  e.cy = base.cy + offy;
  return e;
}

// ---- Eğlenceli IDLE efektleri ----
void scheduleIdleEvents(unsigned long now){
  if(nextBlinkAt==0)   nextBlinkAt = now + rnd(900, 2600);
  if(nextWinkAt==0)    nextWinkAt  = now + rnd(5000, 12000);
  if(nextSquintAt==0)  nextSquintAt= now + rnd(7000, 15000);
  if(nextSaccadeAt==0) nextSaccadeAt=now + rnd(800, 2400);
}
void startBlink(bool both, bool left){
  blinkActive = true; effectT0 = millis();
  effClose = 100 + rnd(-20, 20);
  effHold  = 60  + rnd(-15, 25);
  effOpen  = 110 + rnd(-20, 20);
  winkL = winkR = false;
  if(!both){ if(left) winkL=true; else winkR=true; }
}
void updateBlink(){
  if(!blinkActive) return;
  unsigned long t = millis() - effectT0;
  uint16_t tot0=effClose, tot1=effClose+effHold, tot2=effClose+effHold+effOpen;
  float prog=0.0f;
  if(t < tot0) prog = (float)t/effClose;
  else if(t < tot1) prog = 1.0f;
  else if(t < tot2) prog = 1.0f - (float)(t-tot1)/effOpen;
  else {
    blinkActive=false;
    if(pendingDoubleBlink){ pendingDoubleBlink=false; startBlink(true,false); }
    return;
  }
  if(winkL && !winkR){ lidL = prog; }
  else if(winkR && !winkL){ lidR = prog; }
  else { lidL = prog; lidR = prog; }
}
void maybeTriggerEvents(unsigned long now){
  if(now >= nextBlinkAt && !blinkActive && !squintActive){
    nextBlinkAt = now + rnd(1500, 3500);
    pendingDoubleBlink = (random(0,100) < 25);
    startBlink(true,false);
  }
  if(now >= nextWinkAt && !blinkActive && !squintActive){
    nextWinkAt = now + rnd(7000, 15000);
    bool left = (random(0,2)==0);
    startBlink(false, left);
  }
  if(now >= nextSquintAt && !blinkActive && !squintActive){
    squintActive = true; effectT0 = now;
    nextSquintAt = now + rnd(9000, 18000);
  }
}
void updateSquint(){
  if(!squintActive) return;
  unsigned long t = millis() - effectT0;
  const uint16_t in=120, hold=(uint16_t)(200 + rnd(-80,80)), out=160;
  uint16_t tot0=in, tot1=in+hold, tot2=in+hold+out;
  float s=0.0f;
  if(t < tot0) s = (float)t/in * 0.45f;
  else if(t < tot1) s = 0.45f;
  else if(t < tot2) s = 0.45f - (float)(t-tot1)/out * 0.45f;
  else { squintActive=false; return; }
  lidL = max(lidL, s); lidR = max(lidR, s);
}
void updateGaze(unsigned long now){
  float driftX = 4.0f * (tri01(now, 2800) - 0.5f);
  float driftY = 2.0f * sin(now/1100.0f);
  float microX = 0.3f * sin(now/67.0f);
  float microY = 0.3f * sin(now/53.0f);
  if(now >= nextSaccadeAt){
    nextSaccadeAt = now + rnd(1000, 3000);
    tx = rnd(-5, 5); ty = rnd(-2, 2);
  }
  fx += (tx - fx) * 0.18f;
  fy += (ty - fy) * 0.18f;
  float sumX = driftX + microX + fx;
  float sumY = driftY + microY + fy;
  sumX = max(-6.0f, min(6.0f, sumX));
  sumY = max(-3.0f, min(3.0f, sumY));
  dx = (int)round(sumX); dy = (int)round(sumY);
}

// ---- WAKE animasyonu: kapalıdan açık + küçüktü → normal boy ----
void drawWakeAnim(float t01){ // 0→1
  float p = easeOutCubic(t01);
  float lid = 1.0f - p; // 1 (kapalı) → 0 (açık)
  int ny = (int)((1.0f - p) * 4); // hafif alttan yukarı gelsin
  display.clearDisplay();
  EyeBox Ls = scaleEye(L0, p, 0, ny);
  EyeBox Rs = scaleEye(R0, p, 0, ny);
  drawSolidEye(Ls); maskEyelidsOne(Ls, lid);
  drawSolidEye(Rs); maskEyelidsOne(Rs, lid);
  display.display();
}

// ---- SLEEP animasyonu: açık → kapalı + Zzz kabarcıkları ----
void initZzz(){
  for(int i=0;i<3;i++){
    zzzs[i].x = 96 + i*8;
    zzzs[i].y = 24 + i*8;
    zzzs[i].vy = -0.25f - 0.05f*i;
    zzzs[i].size = 1 + (i%2);
    zzzs[i].born = millis() + i*180;
  }
}
void drawSleepAnim(float t01){ // 0→1
  float p = easeInOut(t01);
  float lid = p; // 0 (açık) → 1 (kapalı)
  int ny = (int)(p * 2); // hafif aşağı sarkma
  display.clearDisplay();
  EyeBox Ls = scaleEye(L0, 1.0f - 0.1f*p, 0, ny);
  EyeBox Rs = scaleEye(R0, 1.0f - 0.1f*p, 0, ny);
  drawSolidEye(Ls); maskEyelidsOne(Ls, lid);
  drawSolidEye(Rs); maskEyelidsOne(Rs, lid);

  // Zzz: sağ üstte yukarı süzülen harfler
  display.setTextColor(SSD1306_WHITE);
  display.setFont(NULL);
  display.setTextSize(1);
  unsigned long now = millis();
  for(int i=0;i<3;i++){
    float age = (now - zzzs[i].born)/1000.0f;
    float y = zzzs[i].y + zzzs[i].vy * (age*1000.0f) * 0.02f; // yavaş yukarı
    float x = zzzs[i].x + sin((now + i*200)/450.0f) * 2.0f;   // hafif sağ-sol
    if(y < 6){ // tepeye gelince resetle
      zzzs[i].y = 28 + rnd(0,10);
      zzzs[i].born = now + rnd(0,120);
      y = zzzs[i].y;
    }
    display.setCursor((int)x, (int)y);
    if(i==0) display.print("Z");
    else if(i==1) display.print("z");
    else display.print("Z");
  }

  display.display();
}

// ---- TYPING ekranı ----
void drawTyping(size_t visible){
  display.clearDisplay();
  display.setTextColor(SSD1306_WHITE);
  const uint8_t TXT_SIZE = 2;
  display.setTextSize(TXT_SIZE);
  display.setFont(NULL);
  display.setTextWrap(false);
  int16_t lineH = 8 * TXT_SIZE + 2;
  display.setCursor(0, 0);
  String s = wrapped.substring(0, min(visible, wrapped.length()));
  bool caretBlink = ((millis()/300)%2)==0;
  for(uint16_t i=0;i<s.length();i++){
    if(s[i]=='\n'){
      int16_t cx = 0;
      int16_t cy = display.getCursorY();
      display.setCursor(cx, cy + lineH);
    } else {
      display.write(s[i]);
    }
  }
  if(caretBlink){
    int16_t cx = display.getCursorX();
    int16_t cy = display.getCursorY();
    display.fillRect(cx, cy + (8*TXT_SIZE), 6, 1, SSD1306_WHITE);
  }
  display.display();
}

// ---- Ekranı aç/kapat ----
void displaySleep(bool sleepOn){
  if(sleepOn){
    display.clearDisplay(); display.display();
    display.ssd1306_command(SSD1306_DISPLAYOFF);
  } else {
    display.ssd1306_command(SSD1306_DISPLAYON);
    display.clearDisplay(); display.display();
  }
}

// ---- Uyandırma ISR (AVR uyumlu) ----
void wakeISR(){ wokeFromPir = true; }

// ---- Derin uykuya gir ----
void goToSleepUntilPir(){
  attachInterrupt(digitalPinToInterrupt(PIR_PIN), wakeISR, RISING);
  ADCSRA &= ~(1 << ADEN);      // ADC kapat
  set_sleep_mode(SLEEP_MODE_PWR_DOWN);
  noInterrupts();
  sleep_enable();
#if defined(BODS) && defined(BODSE)
  MCUCR = MCUCR | (1 << BODSE) | (1 << BODS);
  MCUCR = (MCUCR & ~(1 << BODSE)) | (1 << BODS);
#endif
  interrupts();
  sleep_cpu();                 // >>> burada uyur
  sleep_disable();
  detachInterrupt(digitalPinToInterrupt(PIR_PIN));
  ADCSRA |= (1 << ADEN);       // ADC aç
}

// ---- Mod geçişi ----
void enterMode(Mode m){
  mode = m; modeStart = millis();
  if(m == WAKE_ANIM){
    displaySleep(false);
  }
  if(m == TYPING){
    typedLen = 0;
    wrapped = wrapText(String(MESSAGE), 126);
    unsigned long typeDuration = (unsigned long)wrapped.length() * TYPE_SPEED_MS;
    rearmAt = modeStart + typeDuration + AFTER_SHOW_MS + 400;
  }
  if(m == HOLD){
    // sadece bekleme
  }
  if(m == IDLE){
    // eğlenceli gözler için reset
    nextBlinkAt=nextWinkAt=nextSquintAt=nextSaccadeAt=0;
    blinkActive=false; winkL=winkR=false; squintActive=false; pendingDoubleBlink=false;
    fx=fy=tx=ty=0; dx=dy=0; lidL=lidR=0;
  }
  if(m == SLEEP_ANIM){
    initZzz();
  }
  if(m == SLEEPING){
    displaySleep(true);
  }
}

void setup(){
  pinMode(PIR_PIN, INPUT);
  Wire.begin();
  if(!display.begin(SSD1306_SWITCHCAPVCC, OLED_ADDR)){ while(true){ delay(10); } }
  display.clearDisplay(); display.display();
  randomSeed(analogRead(0));
  // başlarken uyur; PIR ile uyanır
  enterMode(SLEEPING);
}

void loop(){
  unsigned long now = millis();

  // PIR filtresi
  bool rawHigh = (digitalRead(PIR_PIN) == HIGH);
  if(rawHigh) lastPirHigh = now;
  bool pirFiltered = (now - lastPirHigh) < PIR_COOLDOWN_MS;
  bool risingEdge = rawHigh && !prevPir;
  prevPir = rawHigh;

  switch(mode){
    case SLEEPING: {
      // derin uykuya gir
      goToSleepUntilPir();   // burada bloklar, RISING ile uyanır
      // uyanınca:
      displaySleep(false);
      lastPirHigh = millis();
      prevPir = true;
      wokeFromPir = false;
      enterMode(WAKE_ANIM);
      break;
    }

    case WAKE_ANIM: {
      unsigned long t = millis() - modeStart;
      float p = (float)t / WAKE_ANIM_MS;
      if(p >= 1.0f){ enterMode(TYPING); break; }
      drawWakeAnim(p);
      break;
    }

    case TYPING: {
      if(now - lastType >= TYPE_SPEED_MS){
        lastType = now;
        if(typedLen < wrapped.length()) typedLen++;
        else { enterMode(HOLD); break; }
      }
      drawTyping(typedLen);
      break;
    }

    case HOLD: {
      drawTyping(wrapped.length());
      if(now - modeStart >= AFTER_SHOW_MS){
        enterMode(IDLE);
      }
      break;
    }

    case IDLE: {
      if(now - lastFrame >= (1000UL/IDLE_FPS)){ lastFrame = now;
        // eğlenceli idle
        scheduleIdleEvents(now);
        maybeTriggerEvents(now);
        lidL = 0.0f; lidR = 0.0f;
        updateBlink();
        updateSquint();
        updateGaze(now);
        display.clearDisplay();
        EyeBox Ls = L0; Ls.cx += dx; Ls.cy += dy;
        EyeBox Rs = R0; Rs.cx += dx; Rs.cy += dy;
        drawSolidEye(Ls); maskEyelidsOne(Ls, clamp01(lidL));
        drawSolidEye(Rs); maskEyelidsOne(Rs, clamp01(lidR));
        display.display();
      }
      // belirli süre sonra uyku animasyonuna geç
      if(SLEEP_AFTER_IDLE_MS > 0 && (now - modeStart >= SLEEP_AFTER_IDLE_MS)){
        enterMode(SLEEP_ANIM);
      }
      // bu arada yeni PIR tetik gelirse tekrar yazı göstermek istersen:
      if((risingEdge && pirFiltered && now >= rearmAt)){
        enterMode(TYPING);
      }
      break;
    }

    case SLEEP_ANIM: {
      unsigned long t = millis() - modeStart;
      float p = (float)t / SLEEP_ANIM_MS;
      if(p >= 1.0f){
        enterMode(SLEEPING);
        break;
      }
      drawSleepAnim(p);
      break;
    }
  }
}