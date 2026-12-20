#pragma once
#include "Arduino.h"
#include "WiFiClient.h"
#include "WiFiClientSecure.h"
#include <utility>
#include <vector>

#define HTTP_CODE_OK 200
#define HTTPC_STRICT_FOLLOW_REDIRECTS 1
#define HTTPC_FORCE_FOLLOW_REDIRECTS 2

class HTTPClient {
private:
    String _url;
    WiFiClient _ownedClient;
    int _size = -1;
    int32_t _connectTimeoutMs = 5000;
    uint16_t _timeoutMs = 5000;
    std::vector<std::pair<String, String>> _reqHeaders;
    std::vector<std::pair<String, String>> _respHeaders;

public:
    bool begin(const String &url);
    bool begin(WiFiClient &c, const String &url);
    void end();
    bool connected();
    void setReuse(bool canReuse) { (void)canReuse; }
    void addHeader(const String &n, const String &v, bool first = false, bool replace = true);
    void collectAllHeaders(bool collectAll = true) { (void)collectAll; }
    void collectHeaders(const char *headerKeys[], const size_t headerKeysCount) { (void)headerKeys; (void)headerKeysCount; }
    int headers() { return (int)_respHeaders.size(); }
    String header(const char *name);
    String header(size_t i) { return i < _respHeaders.size() ? _respHeaders[i].second : ""; }
    String headerName(size_t i) { return i < _respHeaders.size() ? _respHeaders[i].first : ""; }
    bool hasHeader(const char *name);
    void setConnectTimeout(int32_t ms) { _connectTimeoutMs = ms; }
    void setTimeout(uint16_t ms) { _timeoutMs = ms; }
    void setFollowRedirects(int f) { (void)f; }
    void setUserAgent(const String &ua) { addHeader("User-Agent", ua, false, true); }
    int GET() { return sendRequest("GET"); }
    int POST(const String &p) { return sendRequest("POST", p); }
    int POST(uint8_t *p, size_t sz) { return sendRequest("POST", p, sz); }
    int sendRequest(const char *type, const String &payload = "");
    int sendRequest(const char *type, uint8_t *payload, size_t size);
    int getSize() const { return _size; }
    String getString();
    WiFiClient *getStreamPtr() { return &_ownedClient; }
    WiFiClient &getStream() { return _ownedClient; }
    String errorToString(int e) { return String(e); }
};
