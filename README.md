# Spoolman on ESP32

**Version 0.1.3** · [Polski opis](#po-polsku)

[Spoolman](https://github.com/Donkie/Spoolman) on one small ESP32-S3 board. The board is the server: no computer, no Docker, no cloud.

![Spoolman on a laptop, served by the small board next to it](docs/photo.jpg)

*The board next to the laptop is the whole server, here with 150 made-up spools. Its screen came out too dark in this photo, so the board's own screenshot was placed over it, without the local IP address.*

- The original Spoolman 0.27.1 web page, in all its languages.
- The same API at `/api/v1`, rewritten in C++, with live updates.
- The SpoolmanDB filament catalogue works offline.
- Scan a spool with your phone and see it on the optional screen.

![Spoolman served by the board](docs/web.png)

<img src="docs/photo-egg.jpg" width="420" alt="The Waveshare board in a 3D-printed egg-shaped case">

*The same Waveshare board in a 3D-printed egg-shaped case.*

![Optional screen](docs/screens.png)

**Credits:** Spoolman is made by [Daniel Hultgren (Donkie)](https://github.com/Donkie) and released under the MIT licence. The ESP32 version and its server are made by U1LAB.

> Unofficial community port, not affiliated with or endorsed by the Spoolman project. Please report problems with this port here, not to Spoolman.

## Hardware

| Board | File |
| --- | --- |
| ESP32-S3 with 16 MB flash and 8 MB PSRAM ("N16R8"), no screen | `spoolman-esp32-s3-n16r8.bin` |
| Waveshare ESP32-S3-Touch-AMOLED-1.8, with screen | `spoolman-waveshare-amoled-18.bin` |

Tested on the Waveshare board. The N16R8 file is the same program without the screen; it has not been tried on a separate board yet. ESP8266 boards (Wemos D1, NodeMCU) are too small.

## Installation

1. Download the file for your board from **Releases**.
2. Connect the board over USB and write the file at address `0x0`:

   ```
   pip install esptool
   esptool --chip esp32s3 write_flash 0x0 spoolman-esp32-s3-n16r8.bin
   ```

   This replaces the program on the board. Download a backup from `/backup` before updating.
3. Join the Wi-Fi network `Spoolman-ESP32` with your phone, password `spoolman`. Open `http://192.168.4.1` if the page does not open by itself.
4. Choose your home network. The page then shows the new address, usually also available as `http://spoolman.local`.

If the home network is gone for two minutes, the setup network appears again.

To build it yourself, install [PlatformIO](https://platformio.org) and run `pio run -e esp32-s3-n16r8 -t upload`. This way of updating keeps the saved spools.

## Moving from an existing Spoolman

Open `/backup` on the board (for example `http://spoolman.local/backup`), enter the address of the old Spoolman, for example `192.168.1.20:7912`, and press **Import from Spoolman**. The board reads spools (also archived ones), filaments, vendors, extra fields, tags and settings through the API and keeps their numbers. The old Spoolman is only read, never changed. Everything that was on the board is replaced; if anything fails, nothing is changed. Addresses with `https` do not work.

CSV and JSON export works as in the original (`/api/v1/export/spools?fmt=csv`, also `filaments` and `vendors`). Prometheus metrics are at `/metrics`, always on.

## NFC tags with a phone

**Android app:** [U1LAB Szpula](https://github.com/u1lab/u1lab-szpula-android) reads the spools, shows them from this board and writes NFC tags.

**Write to tag:** open a spool in Spoolman, press **Write to tag** and hold the phone with the app to an NTAG215 tag. The board then remembers that the tag belongs to this spool. This passed tests on a simulated tag, but is not yet confirmed on a real one.

Tag readers made for Spoolman can use `/api/v1/tag/scan`, as in the original.

An app that sends the content of a tag to a web address (for example Simply NFC) can use `http://spoolman.local/nfc`. A known spool appears on the screen. For a new tag, open the same address in a browser and choose its spool or add a new one. The board only reads what the phone sends; it does not write to the tag.

## Good to know

- **No password, just like the original Spoolman.** Anyone on your home network can open and change it. Do not expose it to the internet. The setup network password is public too, so finish the setup right after starting the board.
- No automatic backups. Open `/backup` (for example `http://spoolman.local/backup`) to download all spools to a file or restore them, also before installing a new version.
- The database is one file, rewritten after every change. It is meant for a home collection of spools, not for thousands of them.
- Changes compared with the original client: links to Google Fonts and the offline service worker are removed, "Report an issue" points to this repository, the sponsor button says clearly that it supports Donkie, the creator of Spoolman, the footer shows the version of this port and the Spoolman version it is based on, and a **Write to tag** button is added to the page of a spool.
- The QR scanner inside the web page needs HTTPS, which browsers require for the camera, so it does not work here. Use the normal camera app of your phone.
- With a screen, `/screen.png` is a picture of what it shows.
- Not included: external databases (PostgreSQL, MySQL). The board has its own.

## Tests

`test/compare.py` sends the same requests to the original Spoolman 0.27.1 and to this port and compares the answers:

```
pio run -e native
python3 test/compare.py .pio/build/native/program http://127.0.0.1:7912
```

The second address is an original Spoolman with an **empty** database; the test writes to it.

`test/transfer.py` does the same for import, export and metrics. It needs another empty original, started with `SPOOLMAN_METRICS_ENABLED=TRUE`.

## Licence

MIT. Spoolman is (c) 2023 Daniel Hultgren, SpoolmanDB is (c) 2024 Donkie, both MIT. See `LICENSE` and `assets/LICENSE-*.txt`. The screen uses M5GFX (MIT) and the DejaVu fonts (`assets/fonts/LICENSE_DEJAVU`).

---

## Po polsku

[Spoolman](https://github.com/Donkie/Spoolman) na jednej małej płytce ESP32-S3. Płytka sama jest serwerem: bez komputera, Dockera i chmury. Strona i API są takie jak w Spoolmanie 0.27.1, po polsku też.

**Autorzy:** Spoolmana stworzył Daniel Hultgren (Donkie), licencja MIT. Wersję na ESP32 i jej serwer zrobił U1LAB.

> Nieoficjalna wersja społeczności, niezależna od projektu Spoolman i przez niego niezatwierdzona. Problemy z nią zgłaszaj tutaj.

1. Pobierz z **Releases** plik dla swojej płytki (tabela wyżej).
2. Podłącz płytkę przez USB i wgraj plik poleceniem podanym wyżej. To zastępuje poprzedni program i szpule, więc przed aktualizacją pobierz kopię ze strony `/backup`.
3. Połącz telefon z Wi-Fi `Spoolman-ESP32`, hasło `spoolman`. Jeśli strona nie otworzy się sama, wpisz `http://192.168.4.1`.
4. Wybierz domową sieć. Potem otwórz `http://spoolman.local`.

**Aplikacja na Androida:** [U1LAB Szpula](https://github.com/u1lab/u1lab-szpula-android) czyta szpule, pokazuje je z tej płytki i zapisuje tagi NFC.

**Zapis na tag:** otwórz szpulę w Spoolmanie, naciśnij **Zapisz na tag** i przyłóż telefon z aplikacją do tagu NTAG215. Płytka zapamięta, że to tag tej szpuli. Zapis przeszedł próby na udawanym tagu, na prawdziwym nie jest jeszcze potwierdzony.

**Przeniesienie ze starego Spoolmana:** na stronie `/backup` wpisz jego adres, np. `192.168.1.20:7912`, i naciśnij **Przenieś ze starego Spoolmana**. Szpule zachowują numery, stary Spoolman zostaje bez zmian, a dane z płytki zostają zastąpione. Tam też pobierzesz listy do arkusza (CSV).

**Tagi NFC telefonem:** w innej aplikacji, która wysyła treść tagu (np. Simply NFC), wpisz `http://spoolman.local/nfc`. Znana szpula pokaże się na ekranie, nową dodasz pod tym samym adresem w przeglądarce.

**Warto wiedzieć:** nie ma hasła, tak jak w oryginale, więc nie wystawiaj tego do internetu. Skaner QR na stronie nie działa, bo przeglądarki wymagają do niego HTTPS. Kopie nie robią się same: pobierz je ze strony `/backup`.
