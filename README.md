# numaramatik
Arduino UNO ile PIR sensörlü, OLED göz animasyonu ve uyku modu olan araç numaratiği projesi.
# 👁️ Arduino OLED Eye Animation with PIR Sensor

Bu proje, **Arduino UNO/Nano**, **HC-SR501 PIR hareket sensörü** ve **SSD1306 128x64 OLED ekran** kullanarak eğlenceli bir **göz animasyonu** oluşturur.  
Hareket algılandığında uyanır, daktilo efektiyle telefon numarası yazdırır, idle modunda göz kırpar ve bakışlarını oynatır, sonunda uykuya geçip “Zzz” animasyonu gösterir.  

---

## ✨ Özellikler
- 🔵 **Uyanış Animasyonu** → Göz açılıp büyüyor  
- ⌨️ **Daktilo Efekti** → Telefon numarası yazdırma  
- 👀 **Idle Modu** → Göz kırpma, tek göz kırpma, kısma ve bakış hareketleri  
- 😴 **Uyku Animasyonu** → Göz kapanıyor ve ekranda Zzz kabarcıkları beliriyor  
- 🏃 **PIR Sensör Tetikleme** → Hareket algılandığında ekran uyanıyor  
- 🔋 **Derin Uyku Modu** → Güç tasarrufu için AVR sleep kullanımı  

---

## 🛠 Donanım Gereksinimleri
- Arduino **UNO** veya **Nano**  
- **HC-SR501 PIR hareket sensörü**  
- **SSD1306 128x64 I2C OLED ekran** (0x3C adresli)  
- Breadboard, jumper kablolar  

### 🔌 Bağlantılar
- **OLED:**  
  - VCC → 5V  
  - GND → GND  
  - SDA → A4  
  - SCL → A5  

- **PIR:**  
  - OUT → D2  
  - VCC → 5V  
  - GND → GND  

---

## 📸 Çalışma Akışı
1. Başlangıçta cihaz **derin uykuda** bekler.  
2. PIR sensör hareket algıladığında → **Uyanış animasyonu** başlar.  
3. Telefon numarası **daktilo efektiyle** yazılır.  
4. Bir süre sonra → **Idle moduna** geçilir (göz kırpma, bakış kaydırma, kısma).  
5. Hareketsizlik uzarsa → **Uyku animasyonu** başlar ve tekrar derin uykuya geçer.  

---

## 📂 Kod
Ana kod `numaramatik.ino` dosyasında bulunuyor.  
Kullanılan kütüphaneler:  

```cpp
#include <Wire.h>
#include <Adafruit_GFX.h>
#include <Adafruit_SSD1306.h>
#include <avr/sleep.h>
#include <avr/interrupt.h>
