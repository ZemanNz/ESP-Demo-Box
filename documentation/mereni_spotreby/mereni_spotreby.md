# Měření spotřeby proudu a porovnání s datasheety – ESP-Demo-Box

Datum měření: 2026-12-27  
Napájecí zdroj: **12 V / 2 A (24 W)**  
Step-down měniče: **2× LM2596S** (`12 V → 5 V` a `12 V → 6,5 V`)  
Vstupní měřič: **DSN-VC288** (na vstupu `12 V` před oběma step-down měniči)  
Měřicí postup: sériově zapojený ruční multimetr na měřené větvi (`6,5 V` / `5 V`) + souběžný odečet z vestavěného panelmetru `DSN-VC288`. Testovací firmware bez USB/Serialu je na git větvi `power-test`.

---

## 1. Naměřená data – větev `6,5 V` (serva)

| Stav / zátěž | $I_{6{,}5\text{ V}}$ [A] | $P_{6{,}5\text{ V}}$ [W] | $U_{\text{in}}$ [V] | $I_{\text{in}}$ [A] | $P_{\text{in}}$ [W] | $\Delta P_{\text{in}}$ nad klid [W] | Poznámka |
|---|---:|---:|---:|---:|---:|---:|---|
| Klid (nic se nehýbe) | 0,0174 | 0,11 | 12,1 | 0,26 | 3,15 | 0,00 | základní odběr celého boxu |
| Chytré servo LX-16A (zátěž / kostka – max) | 1,14 | 7,41 | 11,8 | 0,90 | 10,62 | 7,47 | krátkodobě / záběr |
| Chytré servo LX-16A (ustálené s kostkou) | 1,00 | 6,50 | 11,8 | 0,90 | 10,62 | 7,47 | **η ≈ 85,5 %** |
| Klasické servo (šipka – pohyb) | 0,35 | 2,28 | 12,0 | 0,43 | 5,16 | 2,01 | krátký pohyb |
| Kontinuální servo (konstantní jízda) | 0,20 | 1,30 | 12,1 | 0,38 | 4,60 | 1,45 | **η ≈ 81,7 %** |
| Kontinuální servo (špička rozjezdu) | ~1,00 | ~6,50 | 12,0 | 0,53 | 6,36 | 3,21 | občas blikne 1 A |
| **Všechno dohromady (maximum)** | **1,60** | **10,40** | **11,8** | **1,20** | **14,16** | **11,01** | **rezerva zdroje ~0,80 A (~40 %)** |

---

## 2. Naměřená data – spodní panel, větev `5 V` (`ESP32-WROOM-32`)

| Krok / stav | $I_{5\text{ V}}$ [mA] | $\Delta I$ vs. krok 0 [mA] | $P_{5\text{ V}}$ [W] | $U_{\text{in}}$ [V] | $I_{\text{in}}$ [A] | $P_{\text{in}}$ [W] | Poznámka |
|---|---:|---:|---:|---:|---:|---:|---|
| 0: Samotné ESP32 (vše OFF, Wi-Fi OFF) | 49,0 | 0,0 | 0,245 | 12,2 | 0,10 | 1,22 | základ po resetu |
| 1: Light Sleep | 11,5 | −37,5 | 0,058 | 12,2 | — | — | panelmetr 0,00 A (pod rozlišením) |
| 2: + OLED SSD1306 (text) | 51,2 | +2,2 | 0,256 | 12,2 | — | — | panelmetr bliká 0,00–0,10 A |
| 2 + 1× LED u přepínače (`SW1`) | 52,2 | +3,2 | 0,261 | 12,2 | — | — | **+1,0 mA** za 1. LED |
| 2 + 2× LED u přepínače (`SW1 + SW2`) | 53,2 | +4,2 | 0,266 | 12,2 | — | — | **+1,0 mA** za 2. LED |
| 3: OLED SSD1306 (celá bílá – MAX) | 74,2 | +25,2 | 0,371 | 12,15 | 0,12 | 1,46 | **+23,0 mA** oproti textu |
| 4: OLED text + WS2812B (bílá, jas 8) | 61,5 | +12,5 | 0,308 | 12,2 | 0,11 | 1,34 | **+10,3 mA** za pásek (provozní jas) |
| 5: OLED text + WS2812B (bílá, jas 255 – MAX) | 370,0 | +321,0 | 1,850 | 12,1 | 0,24 | 2,90 | **+318,8 mA** za pásek (rozsah 10 A) |

---

## 3. Naměřená data – horní panel, větev `5 V` (`ESP32-S3`)

Podsvícení 2,8" TFT displeje je hardwarově zapojeno natvrdo na `+3,3 V`, takže je součástí základu (`krok 0` i `krok 1`).

| Krok / stav | $I_{5\text{ V}}$ [mA] | $\Delta I$ krok [mA] | $P_{5\text{ V}}$ [W] | $U_{\text{in}}$ [V] | $I_{\text{in}}$ [A] | $P_{\text{in}}$ [W] | Poznámka |
|---|---:|---:|---:|---:|---:|---:|---|
| 0: Samotné ESP32-S3 + TFT podsvícení | 200 | 0 | 1,00 | 12,1 | 0,17 | 2,06 | základ (rozsah 10 A) |
| 1: Light Sleep (+ TFT podsvícení) | 137 | −63 *(vs. 0)* | 0,69 | 12,1 | 0,15 | 1,81 | měřeno přesněji na `mA` rozsahu |
| 2: + aktivní čtení senzorů | 200 | < 10 | 1,00 | 12,1 | 0,17 | 2,06 | pod rozlišením `10 A` |
| 3: + TFT bílá obrazovka (SPI) | 200 | < 10 | 1,00 | 12,1 | 0,17 | 2,06 | pod rozlišením `10 A` |
| 4: + LCD 1602 (backlight ON + text) | 230 | **+30** | 1,15 | 12,1 | 0,18 | 2,18 | podsvícení LCD |
| 5: + 3 horní LED (`IR+ULT+LASER`) | 230 | < 10 | 1,15 | 12,1 | 0,18 | 2,18 | součet 5+6+7 = +20 mA |
| 6: + TCS34725 LED (`PWM 160`) | 230 | < 10 | 1,15 | 12,1 | 0,18 | 2,18 | součet 5+6+7 = +20 mA |
| 7: + bzučák (1 kHz) | 250 | **+20** *(5+6+7)* | 1,25 | 12,1 | 0,18 | 2,18 | 3 LED + TCS LED + bzučák |
| 8: + 7-segment `888` (21 segmentů) | 390 | **+140** | 1,95 | 12,1 | 0,25 | 3,02 | **~6,7 mA / segment** |
| 9: + Wi-Fi AP zapnuté | 480 | **+90** | 2,40 | 12,1 | 0,28 | 3,39 | Wi-Fi AP bez klienta |
| 10: + WS2812B bílá (`jas 25` – provozní) | 510 | **+30** | 2,55 | 12,1 | 0,29 | 3,51 | **~3,8 mA / LED** |
| 11: + WS2812B bílá (`jas 255` – MAX) | 800 | **+320** *(vs. 9)* | 4,00 | 12,0 | 0,42 | 5,04 | **~40,0 mA / LED** |

---

## 4. Porovnání po jednotlivých součástkách: Naměřené vs. Teoretické (datasheet)

| Součástka | Napětí | Naměřeno | Teorie – typ. (datasheet) | Teorie – max. (datasheet) | Zhodnocení / proč se liší |
|---|---:|---:|---:|---:|---|
| **ESP32-S3** (aktivní, 240 MHz, Wi-Fi OFF) | 3,3 V | **~63 mA** *(200 − 137)* | 66,2 mA *(perif. OFF)* / 81,3 mA *(ON)* | — | Úžasná shoda s datasheetem Espressif! |
| **ESP32-S3** (Wi-Fi AP zapnuté) | 3,3 V | **+90 mA** | 88–91 mA *(Wi-Fi RX)* | 283–340 mA *(TX špička)* | Skvěle sedí na průměrný odběr bez aktivního přenosu. |
| **ESP32-S3** (Light Sleep – celý horní panel) | 5 V | **137 mA** | 0,24 mA *(samotný čip)* | — | Rozdíl tvoří HW podsvícení TFT (~70–80 mA) + DevKit + klidové senzory. |
| **ESP32-WROOM-32** (aktivní, Wi-Fi OFF) | 5 V | **49,0 mA** | 30–68 mA *(240 MHz)* | — | Přesně uprostřed datasheetového rozsahu. |
| **ESP32-WROOM-32** (Light Sleep – celý spodní panel) | 5 V | **11,5 mA** | 0,8 mA *(samotný čip)* | — | Zbytek (~10 mA) bere USB-UART převodník, LDO a napájecí LED na DevKitu. |
| **2,8" TFT ST7789** (podsvícení + řadič) | 3,3 V | **součást kroku 0** *(cca 75–90 mA)* | ~76 mA *(BL 70 mA + IC 6 mA)* | ~95 mA *(BL 80 mA + IC 15 mA)* | Podsvícení je natvrdo na 3,3 V; rozdíl bílá vs. černá < 10 mA. |
| **LCD 1602 + PCF8574** (podsvícení ON) | 5 V | **+30 mA** | ~21,2 mA *(edge BL)* | ~41,6 mA *(array až 100 mA)* | Odpovídá edge-lit podsvícení + kontrastnímu trimru. |
| **0,96" OLED SSD1306** (text) | 3,3 V | **+2,2 mA** | ~10–17 mA *(50 % pixelů)* | — | Malé procento rozsvícených pixelů = velmi nízký odběr. |
| **0,96" OLED SSD1306** (celá bílá – MAX) | 3,3 V | **+25,2 mA** | 23,1 mA | 28,9 mA | Přesně uprostřed mezi typ. a max. z datasheetu! |
| **WS2812B** (8 LED, bílá, jas 255 – horní) | 5 V | **+320 mA** *(40,0 mA/LED)* | ~288 mA *(V6: 36 mA/LED)* | 480 mA *(60 mA/LED)* | Přesně v reálném rozsahu (PJRC 33,5–52,5 mA/LED). |
| **WS2812B** (8 LED, bílá, jas 255 – spodní) | 5 V | **+318,8 mA** *(39,9 mA/LED)* | ~288 mA *(V6: 36 mA/LED)* | 480 mA *(60 mA/LED)* | Shoda obou pásků na **0,4 %**! |
| **WS2812B** (provozní jas: horní 25 / spodní 8) | 5 V | **+30 mA / +10,3 mA** | ~31–47 mA / ~10–15 mA | — | Perfektní škálování s nastaveným jasem. |
| **7-segment `888` + `74HC595`** (21 seg.) | 3,3/5 V | **+140 mA** *(~6,7 mA/seg.)* | ~10 mA/seg. *(~210 mA)* | 30 mA/seg. | Nižší proud díky předřadným odporům a úbytku na 74HC595. |
| **LED u `SW1` a `SW2`** (spodní panel) | 3,3 V | **+1,0 mA / ks** | 1–5 mA *(s větším odporem)* | 20 mA | Úsporné indikační diody. |
| **3× horní LED (`IR+ULT+LASER`) + TCS LED + bzučák** | 3,3/5 V | **+20 mA** *(dohromady)* | ~15–60 mA *(senzory + bzučák)* | — | Bzučák je PWM/tón (střída), LEDky mají ochranné odpory. |
| **Aktivní senzory** (`VL53L0X`, `LSM6DS3`, `TCS34725`, `HC-SR04`, `DHT11`) | 3,3/5 V | **< 10 mA** *(celkem, na 10 A)* | VL53: 19 mA; LSM: 1,25 mA; TCS: 0,24 mA; HC-SR04: 2,8–15 mA; DHT11: 0,3 mA | VL53: 40 mA špička | Většinu času běží periodicky (100–1500 ms), takže průměr je pod 10 mA. |
| **Chytré servo LX-16A** (zátěž / kostka) | 6,5 V | **1,00–1,14 A** | 0,10 A *(naprázdno)* | 2,4–3,0 A *(stall)* | Zátěž s kostkou bezpečně pod stall limitem (díky AutoStop). |
| **Klasické servo** (`MG995` / `MG996R`, šipka) | 6,5 V | **0,35 A** | 0,17–0,30 A *(naprázdno)* | 1,2–1,8 A *(stall)* | Mírná zátěž za chodu přesně odpovídá datasheetu. |
| **Kontinuální servo** (lineární posuv) | 6,5 V | **0,20 A** *(špička ~1,0 A)* | ~0,20–0,30 A | 1,2–1,8 A *(stall)* | Ustálená jízda = datasheet; rozjezdová špička ~1 A. |
| **Step-down `LM2596S`** (12 V → 6,5 V / 5 V) | 12 V | **η ≈ 81,7–85,5 %** *(6,5 V)* | **η ≈ 80 %** *(12→5 V @ 3 A)*, $I_Q$ = 5 mA | $I_Q$ = 10 mA max | Naše data přesně odpovídají TI datasheetu! |

---

## 5. Analýza step-down měničů `LM2596S` a klidové režie

Z naměřených dvojic $(P_{\text{out}}, P_{\text{in}})$ vyšly tyto charakteristiky:

1. **Účinnost `LM2596S` na `6,5 V` větvi (delta metoda, bez zkreslení klidovým odběrem):**
   - **LX-16A (ustálené s kostkou):** $\Delta P_{6{,}5\text{ V}} = 6{,}39\text{ W}$, $\Delta P_{\text{in}} = 7{,}47\text{ W}$ → **$\eta = 85{,}5\,\%$**
   - **Kontinuální servo (konstantní jízda):** $\Delta P_{6{,}5\text{ V}} = 1{,}19\text{ W}$, $\Delta P_{\text{in}} = 1{,}45\text{ W}$ → **$\eta = 81{,}7\,\%$**
   - **Srovnání s datasheetem TI (`LM2596`):** uvádí **80 % typ.** pro `12 V → 5 V @ 3 A`; při vyšším výstupním napětí `6,5 V` je účinnost přirozeně o pár procent vyšší (**82–86 %**).

2. **Celková účinnost `5 V` větve horního panelu (krok 11):**
   - $P_{5\text{ V}} = 4{,}00\text{ W}$, $P_{\text{in}} = 5{,}04\text{ W}$ → **$\eta_{\text{celk.}} = 79{,}4\,\%$** (prakticky přesně na hodnotě TI datasheetu!).

3. **Společná klidová režie obou měničů + panelmetru (lineární regrese):**
   - Horní panel (`0..11`): $P_{\text{in}} \approx \mathbf{1{,}05\text{ W}} + 0{,}985 \cdot P_{5\text{ V}}$
   - Spodní panel (`0, 3, 4, 5`): $P_{\text{in}} \approx \mathbf{1{,}03\text{ W}} + 1{,}018 \cdot P_{5\text{ V}}$
   - Obě nezávislá měření potvrzují konstantní režii **~1,04 W (~86 mA při 12 V)** za oba step-downy naprázdno (jejich klidový proud `I_Q = 5 mA` × 2 = ~`0,12 W`, indikační LEDky a spínací ztráty) + samotný vestavěný panelmetr `DSN-VC288`.
   - *(Pozn.: sklon blízký ~1,00 místo ~1,18 je dán malou přesností/offsetem levného panelmetru `DSN-VC288` při nízkých proudech `0,10–0,42 A` a rozlišením `0,01 A`.)*

---

## 6. Celková výkonová bilance boxu vs. zdroj `12 V / 2 A (24 W)`

| Režim | Horní 5 V | Spodní 5 V | Serva 6,5 V | $P_{\text{out}}$ celkem | Odhad $P_{\text{in}}$ (η ≈ 85 %) | Odhad $I_{12\text{ V}}$ | Rezerva zdroje (2 A) |
|---|---:|---:|---:|---:|---:|---:|---:|
| **Typický provoz** (Wi-Fi, jas 25/8, 1 servo) | 2,55 W | 0,31 W | 2,28 W | **5,13 W** | **6,04 W** | **0,50 A** | **1,50 A (75 %)** |
| **Extrémní maximum** (vše na 100 % + 3 serva) | 4,00 W | 1,85 W | 10,40 W | **16,25 W** | **19,12 W** | **1,59 A** | **0,41 A (20 %)** |

**Závěr:** Zdroj **12 V / 2 A (24 W)** bezpečně pokryje i absolutně maximální špičkové zatížení všech modulů najednou s rezervou cca **20 % (0,41 A)**; v běžném provozu je zatížen jen přibližně na **25 % (0,50 A)**.

---

## 7. Referenční zdroje (datasheety pro citace v práci)
- **ESP32-S3:** https://documentation.espressif.com/esp32-s3_datasheet_en.pdf
- **ESP32-WROOM-32:** https://documentation.espressif.com/esp32-wroom-32_datasheet_en.pdf
- **ST7789V2 / 2,8" TFT:** https://www.buydisplay.com/download/manual/ER-TFT028A3-4_Datasheet.pdf ; https://www.buydisplay.com/download/ic/ST7789V2.pdf
- **LCD 1602 & PCF8574:** https://www.vishay.com/docs/37484/lcd016n002bcfhet.pdf ; https://www.ti.com/lit/ds/symlink/pcf8574.pdf
- **OLED SSD1306 (0,96"):** https://cdn-shop.adafruit.com/datasheets/UG-2864HSWEG01.pdf
- **WS2812B:** https://www.world-semi.com/downloads/datasheets/en/ws2812b-v6-1.0.pdf ; https://cdn.sparkfun.com/assets/e/6/1/f/4/WS2812B-LED-datasheet.pdf
- **74HC595 & 7-segment:** https://www.ti.com/lit/ds/symlink/sn74hc595.pdf ; https://www.kingbright.com/attachments/file/psearch/000/00/00/KCSA03-105(Ver.16A).pdf
- **TCS34725 & bílá LED:** https://cdn-shop.adafruit.com/datasheets/TCS34725.pdf ; https://www.we-online.com/components/products/datasheet/158302250.pdf
- **VL53L0X:** https://www.st.com/resource/en/datasheet/vl53l0x.pdf
- **LSM6DS3:** https://content.arduino.cc/assets/st_imu_lsm6ds3_datasheet.pdf
- **HC-SR04:** https://www.handsontec.com/dataspecs/sensor/SR-04-Ultrasonic.pdf
- **DHT11:** https://media.digikey.com/pdf/Data%20Sheets/Adafruit%20PDFs/DHT11_ProdManual.pdf
- **LX-16A:** https://www.hiwonder.com/products/lx-16a?variant=45023933431895
- **MG996R / MG995:** https://towerpro.com.tw/product/mg996r/ ; https://towerpro.com.tw/product/mg995-robot-servo-180-rotation/
- **LM2596S:** https://www.ti.com/lit/ds/symlink/lm2596.pdf

---

## 8. Porovnání s ostatními pracemi v dokumentaci

| Práce | Co uvádí / naměřila | Naše měření (ESP-Demo-Box) | Zhodnocení |
|---|---|---|---|
| **Stanislav Chlup** – *Prezentační využití LED panelů* | `96× WS2812B` na plný jas = `3,44 A` (**~35,8 mA/LED**, 512 LED = 18,3 A); běžně omezuje jas na `0–100` (~40 %) | `8× WS2812B` na jas `255` = horní `+320 mA` (**40,0 mA/LED**), spodní `+318,8 mA` (**39,9 mA/LED**); provozně `jas 25` / `jas 8` | O ~11 % víc na LED než u Standy (kratší pásek = menší úbytek napětí). Stejný závěr: plný jas oslňuje a zahřívá se. |
| **Marek Bayer** – *Puck Collect* (`Mat_prace_9.pdf`) | `MG995` *(z datasheetu)*: klidový `10 mA`, bez zátěže `170 mA` *(bez vlastního měření proudu)*; u `TCS34725` uvádí optimální vzdálenost ~1 cm | Celá `6,5 V` větev v klidu (3 serva): `17,4 mA`; klasické servo v pohybu: `350 mA`; kontinuální servo: `200 mA` | Velmi dobrá shoda s katalogem i reálným chováním pod lehkou zátěží. |
| **Bakalářská práce – kufr** (`bakalarka_kufr.pdf`) | `2× LM2596` (`24 V → 5 V`, `24 V → 8 V`), zdroj `24 V / 5 A` (`120 W`) volený součtem maxim | `2× LM2596S` (`12 V → 5 V`, `12 V → 6,5 V`), zdroj `12 V / 2 A` (`24 W`); typicky `0,50 A` (`6,0 W`), max. `1,59 A` (`19,1 W`) | Stejná koncepce 2 měničů; díky reálnému měření a bilanci výkonů bezpečně stačí výrazně kompaktnější zdroj. |
| **Ostatní práce** (*Bear Rescue*, *Měření dat ESP32*, *Ryšavý*) | Bez tabulek měření proudu jednotlivých součástek | Kompletní rozpis po větvích i součástkách | Výrazně silnější experimentální sekce elektro. |

---

## 9. Čisté srovnání: Naměřeno vs. Teorie (pouze hodnoty)

| Součástka | Naměřeno | Teorie |
|---|---:|---:|
| ESP32-S3 (aktivní, Wi-Fi OFF) | 63 mA | 66 mA |
| ESP32-S3 (Wi-Fi AP) | 90 mA | 90 mA |
| ESP32-WROOM-32 (aktivní, Wi-Fi OFF) | 49 mA | 49 mA |
| ESP32-WROOM-32 (Light Sleep – panel) | 11,5 mA | 10,8 mA |
| 2,8" TFT ST7789 (podsvícení + IC) | 80 mA | 76 mA |
| LCD 1602 + PCF8574 (podsvícení ON) | 30 mA | 21 mA |
| 0,96" OLED SSD1306 (text) | 2,2 mA | 17 mA |
| 0,96" OLED SSD1306 (celá bílá) | 25,2 mA | 23,1 mA |
| WS2812B horní pásek (8 LED, jas 255) | 320 mA | 288 mA |
| WS2812B spodní pásek (8 LED, jas 255) | 318,8 mA | 288 mA |
| WS2812B (1 LED, jas 255) | 40 mA | 36 mA |
| WS2812B horní pásek (8 LED, jas 25) | 30 mA | 31 mA |
| WS2812B spodní pásek (8 LED, jas 8) | 10,3 mA | 10 mA |
| 7-segment `888` + `74HC595` (21 segmentů) | 140 mA | 210 mA |
| 1 segment 7-segmentovky | 6,7 mA | 10 mA |
| LED u přepínače SW1 | 1,0 mA | 2 mA |
| LED u přepínače SW2 | 1,0 mA | 2 mA |
| 3× horní LED + TCS LED + bzučák | 20 mA | 40 mA |
| Chytré servo LX-16A (zátěž / kostka) | 1000 mA | 100 mA |
| Klasické servo MG995/MG996R (pohyb) | 350 mA | 170 mA |
| Kontinuální servo (konstantní jízda) | 200 mA | 200 mA |
| Step-down LM2596S (účinnost 6,5 V) | 85,5 % | 80 % |

*(Pro graf v práci jsou v tabulce použity reprezentativní bodové hodnoty: u ESP32-WROOM-32 střed 30–68 mA, u Light Sleep včetně ~10 mA DevKit desky, u WS2812B novější revize 36 mA/LED, u LX-16A katalogová hodnota naprázdno vs. naše měření pod zátěží.)*

---

## 10. Podrobné výpočty účinností step-down měničů `LM2596S` a dimenzování zdroje

### 10.1 Výpočet účinnosti na `6,5 V` větvi (delta metoda)
Delta metoda odečítá klidový stav celého boxu, čímž eliminuje konstantní vlastní odběr panelmetru `DSN-VC288` a obou měničů naprázdno:

- **Klidový stav (bez pohybu serv):**
  $$P_{6{,}5,\text{klid}} = U_{6{,}5} \cdot I_{6{,}5,\text{klid}} = 6{,}5 \cdot 0{,}0174 = 0{,}113\text{ W}$$
  $$P_{\text{in,klid}} = U_{\text{in}} \cdot I_{\text{in,klid}} = 12{,}1 \cdot 0{,}26 = 3{,}146\text{ W}$$

- **A) Chytré servo LX-16A (ustálená zátěž s kostkou):**
  $$P_{6{,}5} = 6{,}5 \cdot 1{,}00 = 6{,}50\text{ W} \quad\Rightarrow\quad \Delta P_{\text{out}} = 6{,}50 - 0{,}113 = \mathbf{6{,}387\text{ W}}$$
  $$P_{\text{in}} = 11{,}8 \cdot 0{,}90 = 10{,}62\text{ W} \quad\Rightarrow\quad \Delta P_{\text{in}} = 10{,}62 - 3{,}146 = \mathbf{7{,}474\text{ W}}$$
  $$\eta_{6{,}5,\text{LX}} = \frac{\Delta P_{\text{out}}}{\Delta P_{\text{in}}} \cdot 100\,\% = \frac{6{,}387}{7{,}474} \cdot 100\,\% = \mathbf{85{,}5\,\%}$$

- **B) Kontinuální servo (konstantní jízda):**
  $$P_{6{,}5} = 6{,}5 \cdot 0{,}20 = 1{,}30\text{ W} \quad\Rightarrow\quad \Delta P_{\text{out}} = 1{,}30 - 0{,}113 = \mathbf{1{,}187\text{ W}}$$
  $$P_{\text{in}} = 12{,}1 \cdot 0{,}38 = 4{,}598\text{ W} \quad\Rightarrow\quad \Delta P_{\text{in}} = 4{,}598 - 3{,}146 = \mathbf{1{,}452\text{ W}}$$
  $$\eta_{6{,}5,\text{kont}} = \frac{1{,}187}{1{,}452} \cdot 100\,\% = \mathbf{81{,}7\,\%}$$

- **Srovnání s datasheetem TI (`LM2596S`):** výrobce udává $\eta_{\text{typ}} = 80\,\%$ pro `12 V → 5 V @ 3 A`. Při vyšším výstupním napětí `6,5 V` je menší poměr $U_{\text{in}}/U_{\text{out}}$ a menší úbytek na Schottkyho diodě v poměru k výstupnímu napětí, takže účinnost **81,7–85,5 %** přesně odpovídá teorii.

### 10.2 Výpočet celkové účinnosti `5 V` větve a klidové režie
- **Horní panel – krok 11 (WS2812B jas 255 + Wi-Fi + 7-seg + LCD + TFT):**
  $$P_{5,\text{max}} = 5{,}0 \cdot 0{,}80 = \mathbf{4{,}00\text{ W}}$$
  $$P_{\text{in,max}} = 12{,}0 \cdot 0{,}42 = \mathbf{5{,}04\text{ W}}$$
  $$\eta_{5,\text{celk.}} = \frac{4{,}00}{5{,}04} \cdot 100\,\% = \mathbf{79{,}4\,\%}$$

- **Spodní panel – krok 5 (WS2812B jas 255 + OLED):**
  $$P_{5,\text{sp}} = 5{,}0 \cdot 0{,}370 = \mathbf{1{,}85\text{ W}}, \qquad P_{\text{in,sp}} = 12{,}1 \cdot 0{,}24 = \mathbf{2{,}90\text{ W}}$$
  $$\eta_{5,\text{sp,celk.}} = \frac{1{,}85}{2{,}90} \cdot 100\,\% = \mathbf{63{,}8\,\%}$$
  *(Při nízké zátěži sráží celkovou účinnost konstantní klidová režie **~1,04 W** obou `LM2596S` a panelmetru `DSN-VC288`.)*

- **Klidová režie z lineární regrese ($P_{\text{in}} = P_{\text{režie}} + k \cdot P_{\text{out}}$):**
  - Horní panel (všechny kroky `0–11`): $P_{\text{in}} = \mathbf{1{,}05\text{ W}} + 0{,}985 \cdot P_{5\text{ V}}$
  - Spodní panel (kroky `0, 3, 4, 5`): $P_{\text{in}} = \mathbf{1{,}03\text{ W}} + 1{,}018 \cdot P_{5\text{ V}}$
  - Průměrná ztrátová režie celého napájecího řetězce:
    $$P_{\text{režie}} \approx \mathbf{1{,}04\text{ W}} \quad\Rightarrow\quad I_{\text{režie,12 V}} = \frac{1{,}04}{12{,}1} \approx \mathbf{86\text{ mA}}$$
  *(Skládá se z klidového proudu obou `LM2596S`, jejich indikačních LED diod, spínacích ztrát a spotřeby samotného panelmetru `DSN-VC288`.)*

### 10.3 Dimenzování zdroje `12 V / 2 A` – srovnání s metodou bakalářské práce
V referenční bakalářské práci (`bakalarka_kufr.pdf`) byl zdroj **`24 V / 5 A` (`120 W`)** zvolen konzervativním **součtem maximálních katalogových proudů** (~`5 A`), bez ohledu na převod výkonu přes step-down měniče. Kdybychom stejnou „naivní“ metodu použili u našeho kufru:

1. **Naivní součet maximálních proudů na výstupech (chybný odhad proudu z `12 V`):**
   - Horní `5 V` MAX (datasheet): `0,34 A` (Wi-Fi TX) + `0,095 A` (TFT) + `0,042 A` (LCD) + `0,21 A` (7-seg) + `0,48 A` (8× WS2812B) + `0,08 A` (senzory/LED/bzučák) = **`1,25 A`**
   - Spodní `5 V` MAX (datasheet): `0,24 A` (Wi-Fi TX) + `0,029 A` (OLED) + `0,48 A` (8× WS2812B) = **`0,75 A`**
   - `6,5 V` serva STALL (datasheet): `3,0 A` (LX-16A) + `1,8 A` (MG995) + `1,8 A` (kont.) = **`6,60 A`**
   - *Naivní součet proudů:* `1,25 + 0,75 + 6,60` = **`8,60 A`** — zdroj `2 A` by se na první pohled zdál beznadějně slabý!

2. **Reálný výpočet přes zachování výkonu ($P = U \cdot I$) a naměřená data:**
   - Maximální výkon všech větví (reálně naměřeno):
     $$P_{\text{out,max}} = (5{,}0 \cdot 0{,}80) + (5{,}0 \cdot 0{,}37) + (6{,}5 \cdot 1{,}60) = 4{,}00 + 1{,}85 + 10{,}40 = \mathbf{16{,}25\text{ W}}$$
   - Po započítání účinnosti `LM2596S` ($\eta \approx 85\,\%$):
     $$P_{\text{in,max}} = \frac{16{,}25}{0{,}85} = \mathbf{19{,}12\text{ W}} \quad\Rightarrow\quad I_{12\text{ V,max}} = \frac{19{,}12}{12{,}0} = \mathbf{1{,}59\text{ A}}$$
   - S připočtením maximálního výkonu zdroje $P_{\text{zdroj}} = 12 \cdot 2{,}0 = \mathbf{24{,}0\text{ W}}$:
     - **Rezerva při extrémním maximu:** $2{,}00 - 1{,}59 = \mathbf{0{,}41\text{ A}}$ (**20,5 %**, tj. `4,88 W`)
     - **Běžný provoz:** $P_{\text{out,typ}} = 2{,}55 + 0{,}31 + 2{,}28 = \mathbf{5{,}14\text{ W}}$ → $P_{\text{in,typ}} \approx \mathbf{6{,}05\text{ W}}$ → **$I_{12\text{ V,typ}} \approx \mathbf{0{,}50\text{ A}}$** (**rezerva 75 %!**)

**Proč nám `12 V / 2 A` (24 W) bezpečně stačí i oproti bakalářské práci:**
- Step-down měnič převádí **výkon**, takže proud na vstupu `12 V` je zhruba **poloviční** než proud na výstupu `5 V` / `6,5 V`.
- Chytré servo `LX-16A` má hardwarovou ochranu **AutoStop**, takže nikdy nedrží plný stall proud `3 A` trvale (měřeno max. `1,14 A`).
- LED pásky běží v provozu na snížený jas (`25` a `8` z `255`), ne na `100 %` bílou.
- Limitem není adaptér `12 V / 2 A`, ale spíš **chladicí výkon samotného `LM2596S`** na `6,5 V` větvi při trvalém proudu nad ~`2 A` (bez chladiče).

---

## 11. Provozní měření celého boxu (normální firmware na `main`)

Měření proběhlo po přehrání hlavního firmwaru z větve `main` přímo z vestavěného vstupního panelmetru `DSN-VC288` (na `12 V` větvi před oběma step-down měniči):

| Stav | $U_{\text{in}}$ [V] | $I_{\text{in}}$ [A] | $P_{\text{in}}$ [W] | Odhad $I_{\text{in}}$ (sekce 6) | Odhad $P_{\text{in}}$ (sekce 6) | Rezerva zdroje (`12 V / 2 A`) |
|---|---:|---:|---:|---:|---:|---:|
| **Typické používání** (hlavní menu, měření vzdálenosti, bez pohybu serv) | **12,1** | **0,27** | **3,27** | *(0,50 A s 1 servem)* | *(6,04 W s 1 servem)* | **1,73 A (86,5 %)** / **20,73 W (86,4 %)** |
| **Reálné provozní maximum** (`main` FW) | **11,6** | **1,61** | **18,68** | 1,59 A | 19,12 W | **0,39 A (19,5 %)** / **5,32 W (22,2 %)** |

- **Výpočty reálného příkonu:**
  $$P_{\text{in,typ}} = 12{,}1 \cdot 0{,}27 = \mathbf{3{,}27\text{ W}}$$
  $$P_{\text{in,max}} = 11{,}6 \cdot 1{,}61 = \mathbf{18{,}68\text{ W}}$$
- **Porovnání s dřívějšími daty a odhadem (sekce 1, 6 a 10.3):**
  - **Typický provoz bez pohybu serv (`0,27 A @ 12,1 V`):** téměř přesně odpovídá dříve naměřenému klidovému základu celého boxu (`0,26 A @ 12,1 V = 3,15 W` ze sekce 1, rozdíl pouze `+0,01 A` za běžící senzory a displeje). Odhad `0,50 A` ze sekce 6 zahrnoval navíc aktivní pohyb jednoho serva (`2,28 W` na `6,5 V`). Zdroj `12 V / 2 A` je tak v běžném provozu zatížen jen z cca **13,5 %**!
  - **Provozní maximum (`1,61 A @ 11,6 V`):** oproti teoretickému odhadu **1,59 A** / **19,12 W** se liší jen o **+0,02 A (+1,3 %)** u proudu a **−0,44 W (−2,3 %)** u příkonu.
- **Poznámka k poklesu napětí (voltage sag):** Při špičce `1,61 A` kleslo napětí adaptéru z klidových `12,1 V` na **`11,6 V`** ($\Delta U = 0{,}5\text{ V}$, tj. cca `4,1 %`), což je běžný úbytek na vnitřním odporu adaptéru `12 V / 2 A` a přívodních vodičích. Zdroj stále drží bezpečnou rezervu **~20 %** pod jmenovitým limitem `2 A / 24 W`.
