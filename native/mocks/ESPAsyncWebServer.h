#pragma once
#include "Arduino.h"
#include "FS.h"
#include <functional>
typedef uint8_t WebRequestMethodComposite;
#define HTTP_GET     0x01
#define HTTP_POST    0x02
#define HTTP_DELETE  0x04
#define HTTP_PUT     0x08
#define HTTP_PATCH   0x10
#define HTTP_HEAD    0x20
#define HTTP_OPTIONS 0x40
#define HTTP_ANY     0x7f
class AsyncWebParameter { String _n, _v; public: const String &name() const { return _n; } const String &value() const { return _v; } size_t size() const { return 0; } bool isFile() const { return false; } bool isPost() const { return false; } };
class AsyncWebHeader { String _n, _v; public: const String &name() const { return _n; } const String &value() const { return _v; } };
class AsyncWebServerResponse { public: virtual ~AsyncWebServerResponse() = default; bool addHeader(const String &n, const String &v){(void)n;(void)v;return true;} void setCode(int c){(void)c;} };
class AsyncResponseStream : public AsyncWebServerResponse, public Print { public: size_t write(uint8_t) override { return 1; } };
class AsyncWebServerRequest {
public:
    File _tempFile;
    String url() const { return "/"; }
    String host() const { return "192.168.4.1"; }
    WebRequestMethodComposite method() const { return HTTP_GET; }
    bool hasParam(const String &n, bool post = false, bool file = false) const { (void)n;(void)post;(void)file; return false; }
    bool hasArg(const char *n) const { (void)n; return false; }
    size_t args() const { return 0; }
    String arg(const String &n) const { (void)n; return ""; }
    String arg(size_t i) const { (void)i; return ""; }
    String argName(size_t i) const { (void)i; return ""; }
    bool hasHeader(const String &n) const { (void)n; return false; }
    const AsyncWebHeader *getHeader(const String &n) const { (void)n; static AsyncWebHeader h; return &h; }
    const AsyncWebParameter *getParam(const String &n, bool post = false, bool file = false) const { (void)n;(void)post;(void)file; return nullptr; }
    const AsyncWebParameter *getParam(size_t i) const { (void)i; return nullptr; }
    size_t params() const { return 0; }
    bool authenticate(const char *u, const char *p) { (void)u;(void)p; return true; }
    void requestAuthentication() {}
    void redirect(const String &url) { (void)url; }
    void send(int code, const String &contentType = String(), const String &content = String()) { (void)code;(void)contentType;(void)content; }
    void send(int code, const String &contentType, const uint8_t *data, size_t len) { (void)code;(void)contentType;(void)data;(void)len; }
    void send(FS &fs, const String &path, const String &contentType = String(), bool download = false) { (void)fs;(void)path;(void)contentType;(void)download; }
    void send(AsyncWebServerResponse *response) { delete response; }
    AsyncWebServerResponse *beginResponse(int code, const String &contentType = String(), const String &content = String()) { (void)code;(void)contentType;(void)content; return new AsyncWebServerResponse(); }
    AsyncWebServerResponse *beginResponse(int code, const String &contentType, const uint8_t *data, size_t len) { (void)code;(void)contentType;(void)data;(void)len; return new AsyncWebServerResponse(); }
    AsyncWebServerResponse *beginResponse(FS &fs, const String &path, const String &contentType = String(), bool download = false) { (void)fs;(void)path;(void)contentType;(void)download; return new AsyncWebServerResponse(); }
    AsyncWebServerResponse *beginResponse_P(int code, const String &contentType, const uint8_t *data, size_t len) { (void)code;(void)contentType;(void)data;(void)len; return new AsyncWebServerResponse(); }
    AsyncWebServerResponse *beginChunkedResponse(const String &contentType, std::function<size_t(uint8_t*, size_t, size_t)> cb) { (void)contentType;(void)cb; return new AsyncWebServerResponse(); }
    AsyncResponseStream *beginResponseStream(const String &contentType) { (void)contentType; return new AsyncResponseStream(); }
};
typedef std::function<void(AsyncWebServerRequest *request)> ArRequestHandlerFunction;
typedef std::function<void(AsyncWebServerRequest *request, const String &filename, size_t index, uint8_t *data, size_t len, bool final)> ArUploadHandlerFunction;
typedef std::function<void(AsyncWebServerRequest *request, uint8_t *data, size_t len, size_t index, size_t total)> ArBodyHandlerFunction;
class AsyncWebHandler {
public:
    virtual ~AsyncWebHandler() = default;
    virtual bool canHandle(AsyncWebServerRequest *request) const { (void)request; return false; }
    virtual bool canHandle(AsyncWebServerRequest *request) { (void)request; return false; }
    virtual void handleRequest(AsyncWebServerRequest *request) { (void)request; }
    virtual bool isRequestHandlerTrivial() const { return true; }
    AsyncWebHandler &setFilter(std::function<bool(AsyncWebServerRequest *)> fn) { (void)fn; return *this; }
};
static inline bool ON_AP_FILTER(AsyncWebServerRequest *r) { (void)r; return true; }
static inline bool ON_STA_FILTER(AsyncWebServerRequest *r) { (void)r; return true; }
class AsyncCallbackWebHandler : public AsyncWebHandler {};
class AsyncStaticWebHandler : public AsyncWebHandler { public: AsyncStaticWebHandler &setDefaultFile(const char *f){(void)f; return *this;} AsyncStaticWebHandler &setAuthentication(const char *u, const char *p){(void)u;(void)p; return *this;} };
class DefaultHeaders { public: static DefaultHeaders &Instance() { static DefaultHeaders d; return d; } void addHeader(const String &n, const String &v){(void)n;(void)v;} };
class AsyncWebSocketClient { public: uint32_t id() const { return 1; } void text(const String &m){(void)m;} void binary(uint8_t *d, size_t l){(void)d;(void)l;} };
enum AwsEventType { WS_EVT_CONNECT, WS_EVT_DISCONNECT, WS_EVT_PONG, WS_EVT_ERROR, WS_EVT_DATA };
struct AwsFrameInfo { bool final; uint8_t opcode; uint64_t len; uint64_t index; };
#define WS_TEXT 1
#define WS_BINARY 2
class AsyncWebSocket : public AsyncWebHandler {
public:
    explicit AsyncWebSocket(const String &url) { (void)url; }
    template<typename T> void onEvent(T cb) { (void)cb; }
    void cleanupClients() {}
    size_t count() const { return 0; }
    void textAll(const String &m) { (void)m; }
    void textAll(const char *m) { (void)m; }
    void binaryAll(uint8_t *d, size_t len) { (void)d;(void)len; }
    void closeAll() {}
};
class AsyncWebServer {
private: AsyncCallbackWebHandler _h; AsyncStaticWebHandler _sh;
public:
    explicit AsyncWebServer(uint16_t port) { (void)port; }
    void begin() {}
    void end() {}
    void reset() {}
    AsyncWebHandler &addHandler(AsyncWebHandler *h) { return h ? *h : _h; }
    AsyncCallbackWebHandler &on(const char *uri, ArRequestHandlerFunction onRequest) { (void)uri;(void)onRequest; return _h; }
    AsyncCallbackWebHandler &on(const char *uri, WebRequestMethodComposite method, ArRequestHandlerFunction onRequest, ArUploadHandlerFunction onUpload = nullptr, ArBodyHandlerFunction onBody = nullptr) { (void)uri;(void)method;(void)onRequest;(void)onUpload;(void)onBody; return _h; }
    AsyncStaticWebHandler &serveStatic(const char *uri, FS &fs, const char *path, const char *cache_control = nullptr) { (void)uri;(void)fs;(void)path;(void)cache_control; return _sh; }
    void onNotFound(ArRequestHandlerFunction fn) { (void)fn; }
};
