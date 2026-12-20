#pragma once
#include <time.h>
static inline int year() { time_t t=time(nullptr); return localtime(&t)->tm_year+1900; }
static inline int month() { time_t t=time(nullptr); return localtime(&t)->tm_mon+1; }
static inline int day() { time_t t=time(nullptr); return localtime(&t)->tm_mday; }
static inline int hour() { time_t t=time(nullptr); return localtime(&t)->tm_hour; }
static inline int minute() { time_t t=time(nullptr); return localtime(&t)->tm_min; }
static inline int second() { time_t t=time(nullptr); return localtime(&t)->tm_sec; }
