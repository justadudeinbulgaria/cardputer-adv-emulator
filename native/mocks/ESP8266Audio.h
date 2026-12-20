#pragma once
#include "Arduino.h"
#include "FS.h"
#include <functional>
class AudioStatus { public: static constexpr int STATUS_SOUND = 0; void RegisterMetadataCB(void (*fn)(void*, const char*, bool, const char*), void *d){(void)fn;(void)d;} void RegisterStatusCB(void (*fn)(void*, int, const char*), void *d){(void)fn;(void)d;} };
class AudioFileSource {
public:
    AudioStatus status;
    virtual ~AudioFileSource() = default;
    virtual bool open(const char *f) { (void)f; return true; }
    virtual uint32_t read(void *d, uint32_t l) { (void)d;(void)l; return 0; }
    virtual bool seek(int32_t p, int d) { (void)p;(void)d; return true; }
    virtual bool close() { return true; }
    virtual bool isOpen() { return false; }
    virtual uint32_t getSize() { return 0; }
    virtual uint32_t getPos() { return 0; }
};
class AudioFileSourceFS : public AudioFileSource { public: AudioFileSourceFS(FS &fs, const char *p=""){(void)fs;(void)p;} };
class AudioFileSourceSD : public AudioFileSource { public: AudioFileSourceSD(const char *p=""){(void)p;} };
class AudioFileSourcePROGMEM : public AudioFileSource { public: AudioFileSourcePROGMEM(const void *d=nullptr, uint32_t l=0){(void)d;(void)l;} };
class AudioFileSourceID3 : public AudioFileSource { public: explicit AudioFileSourceID3(AudioFileSource *s){(void)s;} void RegisterMetadataCB(void (*fn)(void*, const char*, bool, const char*), void *d){(void)fn;(void)d;} };
class AudioFileSourceBuffer : public AudioFileSource { public: AudioFileSourceBuffer(AudioFileSource *s, int sz){(void)s;(void)sz;} };
class AudioFileSourceHTTPStream : public AudioFileSource { public: explicit AudioFileSourceHTTPStream(const char *u=""){(void)u;} };
class AudioFileSourceICYStream : public AudioFileSourceHTTPStream { public: explicit AudioFileSourceICYStream(const char *u=""):AudioFileSourceHTTPStream(u){} };
class AudioFileSourceFunction : public AudioFileSource {
public:
    AudioFileSourceFunction(float sec = 1.0f, int ch = 1, int sr = 8000, int bits = 16) { (void)sec;(void)ch;(void)sr;(void)bits; }
    bool addAudioGenerators(std::function<float(const float)> fn) { (void)fn; return true; }
};
class AudioOutput {
public:
    virtual ~AudioOutput() = default;
    virtual bool SetRate(int hz) { (void)hz; return true; }
    virtual bool SetBitsPerSample(int bits) { (void)bits; return true; }
    virtual bool SetChannels(int ch) { (void)ch; return true; }
    virtual bool SetGain(float f) { (void)f; return true; }
    virtual bool begin() { return true; }
    virtual bool ConsumeSample(int16_t sample[2]) { (void)sample; return true; }
    virtual bool stop() { return true; }
};
class AudioOutputI2S : public AudioOutput {
public:
    enum { EXTERNAL_I2S = 0, INTERNAL_DAC = 1, INTERNAL_PDM = 2 };
    AudioOutputI2S(int port = 0, int output_mode = EXTERNAL_I2S, int dma_buf_count = 8, int use_apll = 0) { (void)port;(void)output_mode;(void)dma_buf_count;(void)use_apll; }
    bool SetPinout(int bclk, int wclk, int dout, int mclk = -1) { (void)bclk;(void)wclk;(void)dout;(void)mclk; return true; }
    bool SetOutputModeMono(bool m) { (void)m; return true; }
};
class AudioOutputI2SNoDAC : public AudioOutputI2S { public: explicit AudioOutputI2SNoDAC(int port = 0) : AudioOutputI2S(port) {} };
class AudioGenerator {
protected: bool _running = false;
public:
    AudioStatus status;
    virtual ~AudioGenerator() = default;
    virtual bool begin(AudioFileSource *s, AudioOutput *o) { (void)s;(void)o; _running = false; return true; }
    virtual bool loop() { return _running; }
    virtual bool stop() { _running = false; return true; }
    virtual bool isRunning() { return _running; }
};
class AudioGeneratorMP3 : public AudioGenerator {};
class AudioGeneratorWAV : public AudioGenerator {};
class AudioGeneratorAAC : public AudioGenerator {};
class AudioGeneratorFLAC : public AudioGenerator {};
class AudioGeneratorMIDI : public AudioGenerator { public: void SetSoundfont(AudioFileSource *s){(void)s;} void SetSampleRate(int r){(void)r;} };
class AudioGeneratorMOD : public AudioGenerator { public: void SetBufferSize(int s){(void)s;} void SetSampleRate(int r){(void)r;} void SetStereoSeparation(int s){(void)s;} };
class AudioGeneratorRTTTL : public AudioGenerator {};
class ESP8266SAM { public: void Say(AudioOutput *out, const char *str){(void)out;(void)str;} void SetVoice(int v){(void)v;} };
class AudioGeneratorOpus : public AudioGenerator {};
