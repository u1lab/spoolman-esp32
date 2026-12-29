#pragma once
// A phone app (for example Simply NFC) reads the tag and sends its content to POST /nfc. The board finds the spool and shows it.
#include <stdint.h>
#include <string>
struct NfcCard {
    uint32_t nr = 0;           // 0 = nothing scanned
    int id = 0;                // spool in the database, 0 = new
    bool described = false;    // the tag itself says what the filament is (OpenSpool)
    int similar = 0;           // spools with the same maker, material and colour
    float left = 0, total = 0; // grams
    std::string uid, vendor, material, name, color, location;
};
std::string nfcScan(const std::string &content); // "" = accepted, otherwise the reason
NfcCard nfcCard();                               // the last scan, empty after 90 seconds
std::string nfcLink(uint32_t nr, int spool);     // remember which spool this tag belongs to
std::string nfcAdd(uint32_t nr);                 // add the spool described by the tag
bool polish();                                   // language of the screen, follows the phone
void setPolish(bool pl);
int spoolCount();
