#pragma once
// Spoolman 0.27.1 REST API (/api/v1/...) reimplemented for ESP32. The web client is the original one.
#include <functional>
#include <stdint.h>
#include <string>
#include <utility>
#include <vector>
struct SpOdp {
    int kod = 200;
    std::string tresc, typ = "application/json";
    std::vector<std::pair<std::string, std::string>> nagl;
}; // response: status, body, content type, extra headers
SpOdp spoolman(const std::string &method, const std::string &path /* after /api/v1, without the query */, const std::string &query,
               const std::string &body);
struct SpZdarzenie {
    std::string zasob, tresc;
    int id;
    std::string reader; // tag scans only
}; // change event for websockets: resource, JSON, id
std::vector<SpZdarzenie> spoolmanZdarzenia(); // events since the previous call
extern std::string spoolmanClient; // address of the device that asks, names a tag reader that sends no id
void spoolmanStart();
std::string spoolmanBackup();                    // the whole database as JSON
bool spoolmanRestore(const std::string &backup); // false = not a backup, nothing was changed
std::string spoolmanMetrics();                   // Prometheus text format
// Replaces the database with the one of another Spoolman. fetch(path after /api/v1, answer) = HTTP status, 0 = no connection.
// Returns "" or what failed: "connect", "answer", "space"; then nothing was changed. count = vendors, filaments, spools.
std::string spoolmanImport(const std::function<int(const std::string &, std::string &)> &fetch, int count[3]);
bool spoolmanPlik(std::string path, const uint8_t *&data, size_t &size, const char *&type, bool &immutable); // web client file, gzipped
