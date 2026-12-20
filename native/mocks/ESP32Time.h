#pragma once
#include "Arduino.h"
#include <sys/time.h>
class ESP32Time {
public:
    ESP32Time(long offset = 0) { (void)offset; }
    void setTime(unsigned long epoch = 1609459200, int ms = 0) { (void)ms; struct timeval tv = {(time_t)epoch, 0}; settimeofday(&tv, nullptr); }
    void setTime(int sc, int mn, int hr, int dy, int mt, int yr, int ms = 0) { (void)ms; struct tm t{}; t.tm_sec=sc; t.tm_min=mn; t.tm_hour=hr; t.tm_mday=dy; t.tm_mon=mt-1; t.tm_year=yr-1900; setTime((unsigned long)mktime(&t)); }
    unsigned long getEpoch() { return (unsigned long)time(nullptr); }
    struct tm getTimeStruct() { time_t now = time(nullptr); struct tm out{}; localtime_r(&now, &out); return out; }
    int getSecond() { return getTimeStruct().tm_sec; }
    int getMinute() { return getTimeStruct().tm_min; }
    int getHour(bool mode24 = false) { int h = getTimeStruct().tm_hour; return mode24 ? h : (h % 12); }
    int getDay() { return getTimeStruct().tm_mday; }
    int getMonth() { return getTimeStruct().tm_mon; }
    int getYear() { return getTimeStruct().tm_year + 1900; }
    String getTime(String fmt = "%H:%M:%S") { char b[64]; struct tm ts = getTimeStruct(); strftime(b, sizeof(b), fmt.c_str(), &ts); return String(b); }
    String getDateTime(bool mode = false) { (void)mode; return getTime("%Y-%m-%d %H:%M:%S"); }
};
