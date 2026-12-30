# Ender-3: WiFi boshqaruvi, proshivka va ESP32-CAM korpusi

Creality Ender-3 printerini telefon yoki kompyuter brauzeridan boshqarish loyihasi. Printer displeyi o'rniga
ESP32-CAM ulanadi: u web sahifa ochadi, G-code'ni o'z microSD kartasidan printerga yuboradi va kamera
tasvirini ko'rsatadi.

```
Brauzer / slicer ──WiFi──► ESP32-CAM ──UART (EXP1)──► Creality V4.2.2 (Marlin 2.1.3)
```

> **Yuklashdan oldin printer platasidagi versiya yozuvini o'qing.** Asosiy proshivka faqat **V4.2.2** uchun.
> V4.2.3'da xuddi shu pin stol isitgichini boshqaradi, u yerda bu proshivka xavfli.

## Funksiyalar

**Chop etish**
- G-code ESP32'dagi kartadan yuboriladi: kompyuter o'chsa yoki WiFi uzilsa ham chop etish davom etadi
- Pauza, davom ettirish, bekor qilish, favqulodda to'xtatish
- Jarayon, qolgan vaqt va 15 daqiqalik harorat grafigi
- Tugagach isitgichlar o'chadi, soplo modeldan yuqoriga ko'tarilib chetga chiqadi

**Boshqaruv va xizmat**
- O'qlarni siljitish, harorat, ventilator, tezlik, Z ni chop etish paytida sozlash, G-code konsoli
- 9 nuqtali qo'lda stol kalibrovkasi
- Filament almashtirish, fayldagi `M600` ham ishlaydi

**Fayllar va kamera**
- Fayllarni brauzerdan yuklash, papkalar, nomini o'zgartirish, o'chirish
- Creality Print yoki OrcaSlicer'dan to'g'ridan-to'g'ri yuborish
- Kartani tarmoq papkasi sifatida ochish (WebDAV)
- Kamera tasviri
- Skriptlar uchun HTTP API

**Xavfsizlik va yangilash**
- Web sahifa parol bilan himoyalangan
- Marlin'ning termal himoyasi yoqilgan; ESP32 o'chib qolsa, isitgichlar 10 daqiqadan keyin o'chadi
- ESP32 proshivkasi WiFi orqali yangilanadi

## Repo tuzilishi

| Papka | Ichida nima bor |
|---|---|
| [Custom-firmware/wifi-bridge/](Custom-firmware/wifi-bridge/) | ESP32-CAM proshivkasi va web ilova |
| [Custom-firmware/wifi-bridge/3D-case/](Custom-firmware/wifi-bridge/3D-case/) | ESP32-CAM korpusi va ramaga mahkamlagich |
| [Custom-firmware/patches/](Custom-firmware/patches/) | Marlin'ga kiritilgan Ender-3 o'zgarishlari |
| `Custom-firmware/printer-marlin/` | Marlin 2.1.3, submodule |
| `Ender-3/` | Creality'ning rasmiy fayllari (chizmalar, sxemalar, eski proshivka), submodule |

`Ender-3/` faqat ma'lumot uchun, proshivkani yig'ishga kerak emas. Undagi plata hujjatlari eski V1.1.2 uchun.

## Kerakli narsalar

- Creality V4.2.2 platali Ender-3
- AI-Thinker ESP32-CAM (quvvatni printerdan oladi)
- 4 ta Dupont sim
- FAT32 formatidagi microSD: ESP32 uchun (32 GB gacha) va printerni proshivka qilish uchun
- ESP32-CAM'ni yuklash uchun USB-UART adapter yoki USB'li MB taglik
- Kompyuterda Git va [PlatformIO](https://platformio.org/install/cli)

## Foydalanish

### 1. Reponi olish

```
git clone <repo manzili> Ender-3-firmware
cd Ender-3-firmware
git submodule update --init --depth 1 Custom-firmware/printer-marlin
git -C Custom-firmware/printer-marlin apply ../patches/printer-marlin-ender3.patch
```

Oxirgi buyruq Marlin'ga Ender-3 sozlamalarini qo'shadi, busiz proshivka bu printerga mos bo'lmaydi.
Creality fayllari ham kerak bo'lsa (taxminan 370 MB): `git submodule update --init --depth 1 Ender-3`

### 2. ESP32-CAM'ga yuklash

Printer simlari ESP32'dan **uzilgan** bo'lsin, 5V ham.

```
cd Custom-firmware/wifi-bridge
pio run -t upload
```

Adapter ulanishi va GPIO 0 haqida: [batafsil qo'llanma](Custom-firmware/README.md#ishga-tushirish).

### 3. Printerga yuklash

Repo ildizidan:

```
cd Custom-firmware/printer-marlin
pio run
```

1. `.pio/build/ender3_v422/firmware-*.bin` faylini microSD ildiziga nusxalang, boshqa `.bin` qolmasin.
2. Printerni o'chiring, kartani printerga qo'ying, yoqing va 30 soniya kuting.
3. USB orqali (115200) `M502`, keyin `M500` yuboring.
4. `M119` va `M105` bilan endstop va haroratni tekshiring. Birinchi `G28` paytida qo'lingiz quvvat tugmasida tursin.

### 4. Simlarni ulash

Printerni o'chiring, displeyni uzib, ESP32-CAM'ni uning EXP1 ulagichiga ulang:

![ESP32-CAM va Creality V4.2.2 ulanish sxemasi](docs/esp32cam-ulanish.png)

| Printer | EXP1 pin | ESP32-CAM |
|---|---|---|
| PB10 (TX) | 3 | U0R (RX0, GPIO 3) |
| PB11 (RX) | 4 | U0T (TX0, GPIO 1) |
| GND | 9 | GND |
| 5V | 10 | 5V |

ESP32-CAM quvvatni EXP1'dagi 5V pinidan oladi. Kamera yoki WiFi ishlaganda ESP32 qayta yonib ketsa, unga alohida
5V 2A manba bering. Bunda EXP1'dagi 5V simini uzing, GND esa umumiy qolsin: ikkita 5V manbani birga ulamang.

GPIO 12 ni bo'sh qoldiring. Pin raqamlari va ularni multimetr bilan topish:
[EXP1 ulanishi](Custom-firmware/README.md#exp1-ulanishi-v422).

### 5. Birinchi kirish

1. microSD kartani ESP32-CAM'ga qo'yib, uni yoqing.
2. `Ender3-Setup` WiFi tarmog'iga ulaning, parol `12345678`.
3. `http://192.168.4.1/` ni oching va o'z kirish parolingizni yarating.
4. Sozlamalar sahifasida uy WiFi'ingizni tanlang.

Shundan keyin manzil: `http://ender3.local/`. Ochilmasa, routerdagi IP manzilni yozing.

### 6. Chop etish

- **Brauzerdan:** Fayllar sahifasida G-code'ni yuklab, chop etishni bosing.
- **Slicer'dan:** printer turi **Octo/Klipper**, manzil `<ESP32 IP>:81`, API Key o'rniga web ilova paroli.

Parol esdan chiqsa, ESP32 kartasining ildiziga `reset-password.txt` nomli bo'sh fayl qo'yib, qayta yoqing.

## ESP32-CAM korpusi

Bolt va gayka kerak emas, hamma detal 3D printerda chiqariladi. Fayllar:
[Custom-firmware/wifi-bridge/3D-case/](Custom-firmware/wifi-bridge/3D-case/)

| Fayl | Soni | Vazifasi |
|---|---|---|
| `esp32cam-printed-case.stl` | 1 | korpus |
| `esp32cam-printed-cap.stl` | 1 | orqa qopqoq, simlar pastidan chiqadi |
| `esp32cam-printed-key.stl` | 1 | platani ushlab turadigan kalit |
| `esp32cam-printed-arm.stl` | 1 | buriladigan richag |
| `esp32cam-printed-clamp.stl` | 1 | rama qisqichi |
| `esp32cam-printed-screw-x3.stl` | 3 | qo'l vinti |

- Support kerak emas, fayllar stolga to'g'ri yotqizilgan. Qatlam 0,2 mm, vintlarga 100% to'ldirish.
- Avval bitta vint va qisqichni chiqarib, rezbasi buralishini tekshiring.
- Qisqichni ramaning **tepadagi gorizontal profiliga** qo'ying. Vertikal ustunlarda X o'qi g'ildiraklari yuradi.
- `esp32cam-case.blend` hamma detalning Blender manbasi. `esp32-*`, `wire` va `mount` nomli STL'lar oldingi variantlar.

## Ishlab chiqish

- Testlar: `cd Custom-firmware/wifi-bridge && pio test -e native`
- Marlin sozlamalarini o'zgartirsangiz, patch'ni ham yangilang. Asosiy repodagi `git status` bu
  o'zgarishlarni ko'rsatmaydi. Repo ildizidan:

  ```
  cd Custom-firmware/printer-marlin
  git add -N ini/ender3.ini
  git diff --binary > ../patches/printer-marlin-ender3.patch
  ```

HTTP API, boshqa platalar va barcha sozlamalar: [Custom-firmware/README.md](Custom-firmware/README.md)

## Ehtiyot bo'ling

- Printerni qarovsiz qoldirmang.
- Aloqa shifrlanmagan HTTP. Faqat uy tarmog'ida ishlating, portlarini internetga ochmang.

## Litsenziya

Marlin va Creality'ning Ender-3 fayllari GPL-3.0 litsenziyasida. Manbalar:
[MarlinFirmware/Marlin](https://github.com/MarlinFirmware/Marlin),
[Creality3DPrinting/Ender-3](https://github.com/Creality3DPrinting/Ender-3).
