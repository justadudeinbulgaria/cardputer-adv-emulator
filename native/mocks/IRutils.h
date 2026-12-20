#pragma once
#include "IRrecv.h"
static inline bool hasACState(const decode_type_t protocol) { (void)protocol; return false; }
static inline String typeToString(const decode_type_t protocol, const bool isRepeat = false) { (void)protocol;(void)isRepeat; return "NEC"; }
static inline decode_type_t strToDecodeType(const char *str) { (void)str; return NEC; }
static inline String resultToHumanReadableBasic(const decode_results * const results) { (void)results; return ""; }
static inline String resultToSourceCode(const decode_results * const results) { (void)results; return ""; }
static inline uint16_t getCorrectedRawLength(const decode_results * const results) { return results ? results->rawlen : 0; }
static inline uint16_t *resultToRawArray(const decode_results * const decode) { (void)decode; return new uint16_t[1]{0}; }
static inline String uint64ToString(uint64_t input, uint8_t base = 16) { return String((unsigned long long)input, base); }
