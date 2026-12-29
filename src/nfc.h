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
// "Write to tag" in the web page: the phone app asks what to write, writes it and says which tag it was
struct NfcWrite {
    uint32_t nr = 0; // 0 = nothing to write
    int id = 0;
    bool done = false;
};
NfcWrite nfcWrite();                    // waits three minutes
std::string nfcWriteStart(int spool);   // 0 = cancel
std::string nfcWritten(uint32_t nr, const std::string &uid); // links the tag to that spool, also when it had another one
bool polish();                                   // language of the screen, follows the phone
void setPolish(bool pl);
int spoolCount();
