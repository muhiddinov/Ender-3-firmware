# Ender-3 WiFi boshqaruvi (displeysiz)

```
Brauzer (telefon, planshet, laptop) ──WiFi / HTTP──► ESP32-CAM ──UART 250000, EXP1──► Creality V4.2.x, GD32F303RET6 (Marlin 2.1.3)
```

G-code fayl avval ESP32-CAM'dagi microSD kartaga saqlanadi, keyin printerga satrma-satr yuboriladi. Shuning uchun
kompyuter o'chsa yoki WiFi uzilsa ham chop etish davom etadi.

| Papka | Vazifasi |
|---|---|
| `printer-marlin/` | Printer platasi uchun Marlin 2.1.3 |
| `wifi-bridge/` | ESP32-CAM uchun WiFi ko'prik, web ilova, file server va kamera |

## PlatformIO muhitlari

| Papka | Muhit | Qachon |
|---|---|---|
| `printer-marlin` | `ender3_v422` | V4.2.2, 32-bit, SD karta orqali yuklanadi (asosiy) |
| | `ender3_v112` | eski 8-bitli V1.1.2, USB, 57600 bootloader |
| | `ender3_v112_optiboot` | V1.1.2, Optiboot bootloader (115200) |
| | `ender3_v112_usbasp` | V1.1.2, bootloader yo'q, USBasp programmator bilan |
| `wifi-bridge` | `esp32cam` | AI-Thinker ESP32-CAM (asosiy) |
| | `esp32s3_devkit_16mb` | zaxira: ESP32-S3 N16R8 |
| | `esp32s3_devkit` | zaxira: ESP32-S3, 8 MB flash |
| | `native` | protokol testlari, kompyuterda |

**Plata haqida.** Printerdagi chip **GD32F303RET6** (32-bit, STM32F103RE bilan mos). Loyihadagi
`Ender-3/Ender-3 PCB` hujjatlari eski 8-bitli V1.1.2 uchun, bu printerga tegishli emas.

> **Yuklashdan oldin platadagi versiya yozuvini o'qing.** `ender3_v422` faqat **V4.2.2** uchun.
> V4.2.3'da PB10 stol isitgichini boshqaradi, bu proshivka u yerda xavfli. V4.2.7 uchun
> alohida muhit kerak.
>
> SD slot ustidagi harf motor drayverini bildiradi. Bu printerda **H8**: TMC2225, Marlin'da
> `TMC2208_STANDALONE`. Boshqa harf bo'lsa, `Configuration.h` dagi `ENDER3_DRIVER` ni o'zgartiring.

## EXP1 ulanishi (V4.2.2)

![ESP32-CAM va Creality V4.2.2 ulanish sxemasi](../docs/esp32cam-ulanish.png)

Displey olib tashlanadi, uning o'rnida USART3 ishlatiladi. Ikkala tomon ham 3.3V, shuning uchun
**kuchlanish bo'luvchi kerak emas**.

| Printer | Marlin'da EXP1 pin | ESP32-CAM |
|---|---|---|
| PB10 = TX | 3 | GPIO 3 (U0R) |
| PB11 = RX | 4 | GPIO 1 (U0T) |
| GND | 9 | GND |
| +5V | 10 | 5V |

ESP32-CAM quvvatni EXP1'dagi 5V pinidan oladi. Kamera yoki WiFi ishlaganda ESP32 qayta yonib ketsa, unga alohida
5V 2A manba bering. Bunda EXP1'dagi 5V simini uzing, GND esa umumiy qolsin: ikkita 5V manbani birga ulamang.

- Raqamlash ulagichda boshqacha yozilgan bo'lishi mumkin. Avval multimetr bilan GND va +5V'ni
  toping, qolganini shulardan sanang.
- **GPIO 12 ni bo'sh qoldiring**, aks holda ESP32-CAM ishga tushmasligi mumkin.
- Favqulodda to'xtatishdan keyin printerni o'chirib yoqing, so'ng sahifada "Qayta ulash" ni bosing.
- Eski 8-bitli V1.1.2'da pinlar boshqa va signal 5V: u yerda TX uchun 1 kΩ / 2 kΩ bo'luvchi shart.

microSD karta FAT32 formatida bo'lsin (32 GB gacha). Kartani plata yoniq paytda almashtirish mumkin:
sahifada "Kartani chiqarish" ni bosing, kartani oling. Yangi karta bir necha soniyada o'zi aniqlanadi.
Chop etish paytida kartani olmang.

## Klonlash

`Ender-3/` va `Custom-firmware/printer-marlin/` rasmiy repolarning submodule'lari. Marlin'ga kiritilgan
o'zgarishlar `patches/printer-marlin-ender3.patch` faylida, klonlagandan keyin uni bir marta qo'llang:

```
git submodule update --init --depth 1
cd Custom-firmware/printer-marlin
git apply ../patches/printer-marlin-ender3.patch
```

Marlin sozlamalarini o'zgartirsangiz, patch'ni yangilang (`printer-marlin` ichida):

```
git add -N ini/ender3.ini
git diff --binary > ../patches/printer-marlin-ender3.patch
```

## Ishga tushirish

1. **ESP32-CAM** (printerga boradigan to'rttala sim uzilgan holda).
   USB'li MB taglik bilan to'g'ridan-to'g'ri ulang. USB-UART adapter bilan: 5V, GND,
   adapter TX → U0R, adapter RX → U0T, GPIO 0 → GND, so'ng RST tugmasini bosing.
   ```
   cd wifi-bridge
   pio run -t upload
   pio device monitor
   ```
   Yuklagandan keyin GPIO 0 ni uzing va RST ni bosing.
   `Ender3-Setup` tarmog'iga ulaning (parol `12345678`), `http://192.168.4.1/` ni oching,
   kirish parolini yarating va Sozlamalar sahifasida uy WiFi'sini tanlang. Keyin manzil `http://ender3.local/` bo'ladi.
2. **Printer** (V4.2.2). Kompyuterda yig'ing:
   ```
   cd printer-marlin
   pio run
   ```
   `.pio/build/ender3_v422/firmware-*.bin` faylini FAT32 microSD'ning ildiziga nusxalang, boshqa
   `.bin` bo'lmasin. Printerni o'chiring, kartani **printerga** qo'ying, yoqing va 30 soniya kuting.
   Fayl nomi har safar yangi bo'lishi kerak, aks holda bootloader uni o'tkazib yuboradi.
3. USB orqali (115200) `M502`, keyin `M500` yuboring: eski sozlamalar tozalanadi.
   So'ng `M119` va `M105` bilan endstop va haroratni tekshiring. `G28` paytida qo'lingiz
   quvvat tugmasida tursin.
4. EXP1'ni ulang. Sahifadagi holat `idle` bo'lishi kerak.

## Web ilova

Manzil: `http://ender3.local/` (ochilmasa, routerdagi IP manzil). Manba: `wifi-bridge/web/index.html`,
u firmware ichiga siqilib joylanadi, internet kerak emas.

| Sahifa | Nima bor |
|---|---|
| Kirish | birinchi marta parol yaratiladi, keyin brauzer eslab qoladi |
| Holat | chop etish jarayoni, qolgan vaqt, pauza va bekor qilish, 15 daqiqalik harorat grafigi, kamera |
| Fayllar | yuklash, papkalar, chop etish, nomini o'zgartirish, o'chirish, kartani chiqarish |
| Boshqaruv | o'qlarni siljitish, harorat, plastik, ventilator, tezlik, Z ni jonli sozlash, G-code konsoli |
| Xizmat | 9 nuqtali stol kalibrovkasi, filament almashtirish |
| Sozlamalar | WiFi, plastik haroratlari, parol, mavzu, ESP32'ni yangilash |

- **Parol esdan chiqsa:** SD karta ildiziga `reset-password.txt` nomli bo'sh fayl qo'ying va ESP32'ni
  qayta yoqing. Parol o'chadi, fayl ham o'chiriladi.
- **ESP32'ni simsiz yangilash:** `pio run`, so'ng Sozlamalar → ESP32'ni yangilash →
  `.pio/build/esp32cam/firmware.bin`. Simlarni uzish shart emas.

**Kalibrovka.** Nuqtalar X va Y bo'yicha 30, 117,5 va 205 mm da. Soplo nuqtalar orasida 5 mm balandda yuradi;
"Qog'oz, Z0" tanlansa, nuqtada stolgacha tushadi. Bu qo'lda sozlash, Marlin'da mesh saqlanmaydi.

**Filament almashtirish.** Printer bo'sh yoki pauzada bo'lganda ishlaydi. Fayldagi `M600` ham pauza qilib, soploni
chetga oladi. Uzunliklar Ender-3'ning bowden trubkasi uchun: `lib/PrinterHost/PrinterHost.h`, `kTubeMm`, `kUnloadMm`.

**Yakuniy holat.** Chop etish tugaganda ham, bekor qilinganda ham isitgichlar va ventilator o'chadi,
soplo modelning eng baland joyidan 20 mm yuqoriga chiqadi (slicer ko'proq ko'tarmoqchi bo'lsa ham), so'ng X0 Y164,5 ga (stolning 70 foizi) boradi va motorlar bo'shatiladi (`M84`). Fayl `G28` qilmagan bo'lsa,
printer siljimaydi. Qiymatlar: `lib/PrinterHost/PrinterHost.h`, `kPark...`. STOP'dan keyin harakat bo'lmaydi.

## Slicer'dan yuklash

ESP32 OctoPrint API'sining fayl yuborish qismini bajaradi. Creality Print 7.3 yoki OrcaSlicer'da turi **Octo/Klipper**,
manzil `<ESP32 IP>:81` (Sozlamalar sahifasida yozilgan), API Key esa web ilovaga kirish paroli.
IP o'zgarib qolmasligi uchun routerda ESP32'ga doimiy manzil bering.

## File server

SD karta kompyuterda tarmoq papkasi bo'lib ochiladi (WebDAV). Login ixtiyoriy, parol web ilovadagidek.

- **Linux (Files / Nautilus):** Other Locations → `dav://ender3.local:81/`
- **Windows:** WinSCP yoki Cyberduck, WebDAV, port 81 (Explorer'da sinalmagan).

Chop etilayotgan faylni o'chirish yoki almashtirish mumkin emas. Nuqta bilan boshlangan
fayllar ko'rinmaydi.

## HTTP API

Skriptlar HTTP Basic bilan kiradi (login ixtiyoriy, parol web ilovadagidek). Parolsiz so'rovga 401,
boshqa veb-saytlardan kelgan so'rovga 403 qaytadi. Xato bo'lsa javob `{"ok":false,"error":"..."}`.

**Port 80, boshqaruv** (fayl uzatilayotganda ham javob beradi):

| So'rov | Vazifa |
|---|---|
| `GET /api/status` | holat, haroratlar, progress |
| `GET /api/camera.jpg` | kameradan bitta kadr |
| `POST /api/print` `path=` | chop etishni boshlash |
| `POST /api/pause` `resume` `cancel` | pauza, davom, bekor |
| `POST /api/command` `gcode=` | bitta G-code (chop etish paytida faqat M-buyruqlar) |
| `POST /api/continue` | M0/M1 yoki qizish kutishini tugatish |
| `POST /api/estop` | darhol to'xtatish (M112) |
| `POST /api/reset` | xatodan keyin qayta ulanish |
| `POST /api/wifi` `ssid=` `password=` | WiFi sozlash |
| `GET /api/wifi/scan` | tarmoqlarni qidirish, `scanning` false bo'lguncha takrorlang |
| `POST /api/jog` `x=` `y=` `z=` `e=` | nisbiy siljitish, mm |
| `POST /api/level` `x=` `y=` (0..2) `low=0\|1`, `POST /api/level/done` | stol nuqtasiga borish, tugatish |
| `POST /api/filament` `action=unload\|load\|purge\|stop` `temp=` | filament almashtirish |
| `GET /api/history` | harorat tarixi, 0,1 °C birlikda |
| `GET /api/log?after=` | printer javoblari |
| `GET /api/info`, `POST /api/presets` `presets=` | qurilma ma'lumoti, plastik haroratlari |
| `GET /api/session`, `POST /api/setup` `login` `logout` `password` | kirish |
| `POST /api/update` | multipart `file`, ESP32 firmware'i |
| `POST /api/restart` | ESP32'ni qayta yoqish |

**Port 81, fayllar:**

| So'rov | Vazifa |
|---|---|
| `GET /api/files?path=/` | papka ichi va bo'sh joy |
| `POST /api/files?path=/` | multipart `file`; `print=true` qo'shilsa darhol chop etadi |
| `GET /api/download?path=` | faylni yuklab olish |
| `DELETE /api/files?path=` | fayl yoki papkani (ichidagilari bilan) o'chirish |
| `POST /api/eject` | SD kartani xavfsiz chiqarish |
| `POST /api/mkdir` `path=` | yangi papka |
| `POST /api/move` `from=` `to=` | ko'chirish yoki nomini o'zgartirish |

```
curl -u ender3:PAROL -F print=true -F file=@model.gcode "http://ender3.local:81/api/files?path=/"
```

## Xavfsizlik

- Marlin'da termal himoya yoqilgan. ESP32 o'chib qolsa, soplo 10 daqiqa harakatsiz tursa
  isitgichlar o'chadi (`HOTEND_IDLE_TIMEOUT`, soplo 180 °C dan issiq bo'lsa).
- Aloqa shifrlanmagan HTTP. Faqat uy tarmog'ida ishlating, portni internetga ochmang.
- Printerni qarovsiz qoldirmang.

## Reja

1. ~~PlatformIO muhitlari, Marlin sozlamasi, WiFi ko'prik, file server, kamera~~
2. Real platada sinov: ~~proshivka, endstop, motorlar, qizdirish, ulanish~~, kichik model
3. ~~ESP32 ichidagi web ilova, login, WiFi orqali yangilash~~ (platada sinash qoldi)

## Testlar

`cd wifi-bridge && pio test -e native`

Marlin GPL-3.0 litsenziyasida, manbasi: github.com/MarlinFirmware/Marlin, 2.1.3.
