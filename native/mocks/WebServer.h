#pragma once
#include "Arduino.h"
#include "ESPAsyncWebServer.h"
#include <functional>

class WebServer {
public:
    explicit WebServer(uint16_t port = 80) { (void)port; }
    void begin() {}
    void close() {}
    void stop() {}
    void handleClient() {}
    void on(const String &uri, std::function<void()> fn) { (void)uri; (void)fn; }
    void on(const String &uri, int method, std::function<void()> fn) { (void)uri; (void)method; (void)fn; }
    void onNotFound(std::function<void()> fn) { (void)fn; }
    void send(int code, const char *content_type = nullptr, const String &content = String()) {
        (void)code; (void)content_type; (void)content;
    }
    void sendHeader(const String &name, const String &value, bool first = false) {
        (void)name; (void)value; (void)first;
    }
    bool hasArg(const String &name) const { (void)name; return false; }
    String arg(const String &name) const { (void)name; return ""; }
    String arg(int i) const { (void)i; return ""; }
    int args() const { return 0; }
    String uri() const { return "/"; }
};
