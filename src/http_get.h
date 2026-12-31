#pragma once
#include <string>
// Address of another Spoolman, e.g. "192.168.1.20:7912" or "http://nas:7912/spoolman"
struct HttpAddress {
    std::string host, base; // base = path before /api/v1
    int port = 0;           // 0 = the address is not usable
};
HttpAddress httpAddress(std::string text);
int httpGet(const HttpAddress &a, const std::string &path, std::string &body); // HTTP status, 0 = no connection or an incomplete answer
