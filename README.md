# Spoolman on ESP32

[Spoolman](https://github.com/Donkie/Spoolman) running entirely on one small ESP32-S3 board. The board is the server: no computer, no Raspberry Pi, no Docker, no cloud account.

> Unofficial community port. Not affiliated with or endorsed by the Spoolman project. Please report problems with this port here, not to Spoolman.

**[Polski opis poniżej](#po-polsku)**

## What you get

- The original Spoolman 0.27.1 web client, with all its languages (Polish included). It follows your browser language and you can change it in the settings.
- The same REST API at `/api/v1` with live updates over websocket, so programs that talk to Spoolman can use the address of the board. The API was rewritten in C++; the original server is Python.
- The SpoolmanDB filament catalogue, stored on the board and available offline.
- Your data stays on the board. Its only traffic to the internet is setting the clock (NTP).

## Hardware

An ESP32-S3 **with 16 MB of flash and 8 MB of octal PSRAM** (often sold as "N16R8"). ESP8266 boards (Wemos D1, NodeMCU) are too small.

**With a screen (optional):** the Waveshare ESP32-S3-Touch-AMOLED-1.8 uses `spoolman-waveshare-amoled-18.bin`. It shows the scanned spool, its colour and the grams left.

## NFC tags with a phone

An app that sends the content of a tag to a web address (for example Simply NFC) can use `http://ADDRESS-OF-THE-BOARD/nfc`. A known spool appears on the screen. For a new tag, open the same address in a browser and choose the spool it belongs to, or add a new one (OpenSpool tags describe themselves). The tag is only read, nothing is written to it.

## Installation

1. Download `spoolman-esp32-s3-n16r8.bin` from **Releases**.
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

## Good to know

- **No password, just like the original Spoolman.** Anyone on your home network can open and change it. Do not expose it to the internet. The setup network password is public too, so finish the setup right after starting the board.
- No automatic backups. Open `/backup` (for example `http://spoolman.local/backup`) to download all spools to a file or restore them, also before installing a new version.
- The database is one file, rewritten after every change. It is meant for a home collection of spools, not for thousands of them.
- Changes compared with the original client: links to Google Fonts and the offline service worker are removed, and "Report an issue" points to this repository.
- The QR scanner inside the web page needs HTTPS, which browsers require for the camera, so it does not work here. Use the normal camera app of your phone.
- With a screen, `/screen.png` is a picture of what it shows.
- Not included: external databases (PostgreSQL, MySQL), Prometheus metrics, CSV/JSON export through the API, import of an existing Spoolman database.

## Tests

`test/compare.py` sends the same requests to the original Spoolman 0.27.1 and to this port and compares the answers:

```
pio run -e native
python3 test/compare.py .pio/build/native/program http://127.0.0.1:7912
```

The second address is an original Spoolman with an **empty** database; the test writes to it.

## Licence

MIT. Spoolman is (c) 2023 Daniel Hultgren, SpoolmanDB is (c) 2024 Donkie, both MIT. See `LICENSE` and `assets/LICENSE-*.txt`. The screen uses M5GFX (MIT) and the DejaVu fonts (`assets/fonts/LICENSE_DEJAVU`).

---

## Po polsku

Spoolman działający w całości na jednej małej płytce ESP32-S3. Płytka sama jest serwerem: bez komputera, Raspberry Pi, Dockera i konta w chmurze.

> Nieoficjalna wersja zrobiona przez społeczność. Niezależna od projektu Spoolman i przez niego niezatwierdzona. Problemy z tą wersją zgłaszaj tutaj.

- Oryginalna strona Spoolmana 0.27.1. Po polsku otworzy się sama, jeśli przeglądarka jest po polsku; język można też zmienić w ustawieniach.
- To samo API pod `/api/v1`, więc programy znające Spoolmana mogą używać adresu płytki.
- Katalog filamentów jest na płytce i działa bez internetu.

**Instalacja**

1. Pobierz z **Releases** plik `spoolman-esp32-s3-n16r8.bin`. Potrzebny jest ESP32-S3 z 16 MB pamięci flash i 8 MB PSRAM (N16R8).
2. Podłącz płytkę przez USB i wgraj plik poleceniem podanym wyżej. To zastępuje poprzedni program. Przed aktualizacją pobierz kopię szpul ze strony `/backup`.
3. Połącz telefon z Wi-Fi `Spoolman-ESP32`, hasło `spoolman`. Jeśli strona nie otworzy się sama, wpisz `http://192.168.4.1`.
4. Wybierz domową sieć. Strona pokaże nowy adres, zwykle działa też `http://spoolman.local`.

**Tagi NFC telefonem:** w aplikacji, która wysyła treść tagu (np. Simply NFC), wpisz `http://ADRES-PŁYTKI/nfc`. Znana szpula pokaże się na ekranie płytki Waveshare AMOLED 1.8. Przy nowym tagu otwórz ten sam adres w przeglądarce i wskaż szpulę albo dodaj nową. Tag jest tylko czytany.

**Warto wiedzieć**

- Nie ma hasła, tak jak w oryginale: każdy w domowej sieci może zmieniać szpule. Nie wystawiaj tego do internetu.
- Skaner QR na stronie nie działa, bo przeglądarki dają dostęp do aparatu tylko przez HTTPS. Użyj zwykłego aparatu w telefonie.
- Nie ma automatycznych kopii. Pod adresem `http://spoolman.local/backup` pobierzesz wszystkie szpule do pliku albo je przywrócisz, także przed wgraniem nowej wersji.
