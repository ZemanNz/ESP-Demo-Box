# Přehled příloh – ESP-Demo-Box

Datum aktualizace: 2026-12-29  
Tento soubor drží pořádek v tom, **co patří přímo na konec Word/PDF dokumentu** (kapitola *Přílohy*) a **co patří do elektronické přílohy `.zip`** (odevzdání na Teams).

---

## 1. Přílohy přímo v dokumentu (PDF / kroužková vazba)

| Příloha | Název | Co obsahuje | Kde se na ni odkazuje | Stav |
|---|---|---|---|---|
| **Příloha A** | Celková 3D sestava kufříku | Render bez černého pozadí `documentation/onshape/Celkova_Sestava.png` (+ případně přehledové fotky hotového kufru) | Kapitola `3.1` | ✅ PNG hotové |
| **Příloha B** | Kompletní elektrická schémata (KiCad) | Všechny 3 listy na samostatné strany A4 v plném rozlišení: napájení a propojení (`zapojeni`), horní panel (`horni`), spodní panel (`dolni`) | Kapitola `4.1` (hodnoty `R9`, `R10`, `C1`–`C6`, `D1`–`D3`…) | ⏳ Ještě vyexportovat finální 3× A4 PDF/PNG z KiCadu |
| **Příloha C** | Kompletní tabulky měření spotřeby | Všechna naměřená data po větvích (`6,5 V`, spodní `5 V`, horní `5 V`), srovnání s datasheety a podrobný výpočet účinnosti `LM2596S` (z `documentation/mereni_spotreby/mereni_spotreby.md`) | Kapitola `4.2` | ✅ Data hotová, stačí vložit do Wordu |

---

## 2. Elektronická příloha (`ESP-Demo-Box_prilohy.zip`)

- **KiCad projekt:** celá složka `documentation/zapojeni/` + finální PDF schémat
- **3D modely:** složka `hardware/3D/modelovane/` (`.step` / `.stl`)
- **Zdrojový kód firmwaru:** horní panel, spodní panel, DOOM + všech `14` výukových příkladů (`examples/`) *(+ odkaz na GitHub: https://github.com/ZemanNz/ESP-Demo-Box)*
- **Naměřená data:** `documentation/mereni_spotreby/mereni_spotreby.csv` (+ případně `.xlsx`)
- **Fotky a krátká videa:** finální fotky hotového kufříku a krátké video ukázky (módy, autopilot, DOOM)
