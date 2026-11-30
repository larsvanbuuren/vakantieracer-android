#include "audio.h"

#include <map>

#include <SDL.h>

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <fstream>

// ---------------------------------------------------------------- WAV lezen (PCM 8/16 bit)
static bool parseWav(const Bytes& d, std::vector<float>& out, int& channels, int& rate) {
    if (d.size() < 12 || std::memcmp(d.data(), "RIFF", 4) || std::memcmp(d.data() + 8, "WAVE", 4)) return false;
    size_t p = 12;
    int bits = 16; bool fmt = false;
    while (p + 8 <= d.size()) {
        uint32_t len; std::memcpy(&len, d.data() + p + 4, 4);
        const uint8_t* c = d.data() + p + 8;
        if (p + 8 + len > d.size()) len = (uint32_t)(d.size() - p - 8);
        if (!std::memcmp(d.data() + p, "fmt ", 4) && len >= 16) {
            uint16_t tag, ch, bps; uint32_t sr;
            std::memcpy(&tag, c, 2); std::memcpy(&ch, c + 2, 2); std::memcpy(&sr, c + 4, 4); std::memcpy(&bps, c + 14, 2);
            if (tag != 1) return false;
            channels = ch; rate = (int)sr; bits = bps; fmt = true;
        } else if (!std::memcmp(d.data() + p, "data", 4) && fmt) {
            if (bits == 16) {
                out.resize(len / 2);
                for (size_t i = 0; i < out.size(); i++) { int16_t s; std::memcpy(&s, c + i * 2, 2); out[i] = s / 32768.f; }
            } else if (bits == 8) {
                out.resize(len);
                for (size_t i = 0; i < len; i++) out[i] = (c[i] - 128) / 128.f;
            } else return false;
            return channels >= 1 && channels <= 2;
        }
        p += 8 + len + (len & 1);
    }
    return false;
}

bool writeWav(const std::string& path, const std::vector<float>& stereo, int rate) {
    std::ofstream f(path, std::ios::binary);
    if (!f) return false;
    uint32_t dataLen = (uint32_t)(stereo.size() * 2), riff = 36 + dataLen, fmtLen = 16, sr = rate, br = rate * 4;
    uint16_t tag = 1, ch = 2, align = 4, bits = 16;
    f.write("RIFF", 4); f.write((char*)&riff, 4); f.write("WAVE", 4);
    f.write("fmt ", 4); f.write((char*)&fmtLen, 4); f.write((char*)&tag, 2); f.write((char*)&ch, 2);
    f.write((char*)&sr, 4); f.write((char*)&br, 4); f.write((char*)&align, 2); f.write((char*)&bits, 2);
    f.write("data", 4); f.write((char*)&dataLen, 4);
    for (float s : stereo) { int16_t v = (int16_t)std::clamp(s * 32767.f, -32768.f, 32767.f); f.write((char*)&v, 2); }
    return true;
}

// ---------------------------------------------------------------- mixer
bool Audio::openDevice() {
    if (SDL_InitSubSystem(SDL_INIT_AUDIO) != 0) { SDL_LogError(SDL_LOG_CATEGORY_APPLICATION, "audio: %s\n", SDL_GetError()); return false; }
    SDL_AudioSpec want{}, have{};
    want.freq = kRate; want.format = AUDIO_F32SYS; want.channels = 2; want.samples = 1024;
    want.callback = &Audio::callback; want.userdata = this;
    dev_ = SDL_OpenAudioDevice(nullptr, 0, &want, &have, 0);
    if (!dev_) { SDL_LogError(SDL_LOG_CATEGORY_APPLICATION, "audio: %s\n", SDL_GetError()); return false; }
    SDL_PauseAudioDevice(dev_, 0);
    return true;
}

void Audio::close() { if (dev_) { SDL_CloseAudioDevice(dev_); dev_ = 0; } }

void Audio::callback(void* self, unsigned char* stream, int len) {
    static_cast<Audio*>(self)->mix(reinterpret_cast<float*>(stream), len / (int)(2 * sizeof(float)));
}

int Audio::load(const Archive& ar, const std::string& wavName) {
    Bytes d; Sample s;
    if (!ar.read(lower(wavName), d) || !parseWav(d, s.data, s.channels, s.rate)) {
        SDL_LogError(SDL_LOG_CATEGORY_APPLICATION, "geluid niet gelezen: %s\n", wavName.c_str()); return -1;
    }
    std::lock_guard<std::mutex> l(mu_);
    samples_.push_back(std::move(s));
    return (int)samples_.size() - 1;
}

int Audio::play(int sample, float volume, float pitch, bool loop, int group) {
    if (sample < 0) return -1;
    std::lock_guard<std::mutex> l(mu_);
    size_t i = 0;
    while (i < voices_.size() && voices_[i].active) i++;
    if (i == voices_.size()) { if (voices_.size() >= 32) return -1; voices_.emplace_back(); }
    voices_[i] = {sample, 0.0, volume, pitch, loop, true, std::clamp(group, 0, 2)};
    return (int)i;
}

float Audio::sampleSeconds(int id) {
    std::lock_guard<std::mutex> l(mu_);
    if (id < 0 || id >= (int)samples_.size()) return 0;
    const Sample& s = samples_[id];
    return (float)(s.data.size() / std::max(1, s.channels)) / (float)std::max(1, s.rate);
}

void Audio::streamPush(const float* stereo, int frames, int rate, int group) {
    std::lock_guard<std::mutex> l(mu_);
    streamRate_ = rate; streamGroup_ = std::clamp(group, 0, 2);
    stream_.insert(stream_.end(), stereo, stereo + frames * 2);
}

void Audio::streamClear() {
    std::lock_guard<std::mutex> l(mu_);
    stream_.clear(); streamPos_ = 0;
}

float Audio::streamBuffered() {
    std::lock_guard<std::mutex> l(mu_);
    return (float)(stream_.size() / 2 - streamPos_) / (float)std::max(1, streamRate_);
}

void Audio::set(int v, float volume, float pitch) {
    if (v < 0) return;
    std::lock_guard<std::mutex> l(mu_);
    if (v < (int)voices_.size()) { voices_[v].vol = volume; voices_[v].pitch = pitch; }
}

void Audio::stopAll() {
    std::lock_guard<std::mutex> l(mu_);
    for (auto& v : voices_) v.active = false;
}

int Audio::sampleCount() {
    std::lock_guard<std::mutex> l(mu_);
    return (int)samples_.size();
}

void Audio::trimSamples(int keep) {
    std::lock_guard<std::mutex> l(mu_);
    for (auto& v : voices_) if (v.sample >= keep) v.active = false;
    if (keep >= 0 && keep < (int)samples_.size()) samples_.resize(keep);
}

int Audio::loadBytes(const Bytes& d) {
    Sample s;
    if (!parseWav(d, s.data, s.channels, s.rate)) return -1;
    std::lock_guard<std::mutex> l(mu_);
    samples_.push_back(std::move(s));
    return (int)samples_.size() - 1;
}

void Audio::stop(int v) {
    if (v < 0) return;
    std::lock_guard<std::mutex> l(mu_);
    if (v < (int)voices_.size()) voices_[v].active = false;
}

void Audio::mix(float* out, int frames) {
    std::fill(out, out + frames * 2, 0.f);
    std::lock_guard<std::mutex> l(mu_);
    for (auto& v : voices_) {
        if (!v.active) continue;
        const Sample& s = samples_[v.sample];
        size_t n = s.data.size() / s.channels;
        if (n < 2) { v.active = false; continue; }
        double step = (double)s.rate / kRate * v.pitch;
        const float g = v.vol * master * groupGain[v.group];
        for (int f = 0; f < frames; f++) {
            if (v.pos >= n - 1) {
                if (!v.loop) { v.active = false; break; }
                v.pos = std::fmod(v.pos, (double)(n - 1));
            }
            size_t i = (size_t)v.pos; float t = (float)(v.pos - i);
            float L, R;
            if (s.channels == 1) { L = R = s.data[i] + (s.data[i + 1] - s.data[i]) * t; }
            else {
                L = s.data[i * 2] + (s.data[i * 2 + 2] - s.data[i * 2]) * t;
                R = s.data[i * 2 + 1] + (s.data[i * 2 + 3] - s.data[i * 2 + 1]) * t;
            }
            out[f * 2] += L * g;
            out[f * 2 + 1] += R * g;
            v.pos += step;
        }
    }
    if (!stream_.empty()) {  // geluidsstroom, lineair herbemonsterd naar kRate
        size_t n = stream_.size() / 2;
        double step = (double)streamRate_ / kRate;
        float g = master * groupGain[streamGroup_];
        int f = 0;
        for (; f < frames && streamPos_ + 1 < n; f++) {
            size_t i = (size_t)streamPos_; float t = (float)(streamPos_ - i);
            out[f * 2] += (stream_[i * 2] + (stream_[i * 2 + 2] - stream_[i * 2]) * t) * g;
            out[f * 2 + 1] += (stream_[i * 2 + 1] + (stream_[i * 2 + 3] - stream_[i * 2 + 1]) * t) * g;
            streamPos_ += step;
        }
        size_t used = std::min(n - 1, (size_t)streamPos_);  // verbruikte frames weggooien
        if (used > 0) { stream_.erase(stream_.begin(), stream_.begin() + used * 2); streamPos_ -= used; }
    }
    for (int i = 0; i < frames * 2; i++) out[i] = std::clamp(out[i], -1.f, 1.f);
}

// ---------------------------------------------------------------- sound.ini
bool SoundTypes::load(const std::string& dataDir) {
    Ini ini;
    if (!ini.load(dataDir + "/sound.ini")) return false;
    if (auto* s = ini.section("SndTypes"))
        for (auto& [k, v] : *s) {
            auto p = splitCsv(v);
            if (p.size() < 4) continue;
            T t; t.file = p[1]; t.volume = std::strtof(p[3].c_str(), nullptr);
            t.id = std::atoi(k.c_str());
            if (p.size() > 4) t.range = std::strtof(p[4].c_str(), nullptr);
            if (p.size() > 5) t.interval = std::strtof(p[5].c_str(), nullptr);
            list.push_back({lower(p[0]), t});
        }
    return !list.empty();
}

const SoundTypes::T* SoundTypes::find(const std::string& name) const {
    std::string n = lower(name);
    for (auto& [k, t] : list) if (k == n) return &t;
    return nullptr;
}

// ---------------------------------------------------------------- motorgeluid
bool EngineSound::load(const Archive& ar, const std::string& dataDir, const SoundTypes& st, Audio& a, int carIndex) {
    a_ = &a;
    Ini ini;
    if (!ini.load(dataDir + "/car_snd.ini")) return false;
    std::string sec = "car" + std::to_string(carIndex);
    auto ld = [&](const std::string& type, int& sample, float& vol) {
        if (const auto* t = st.find(type)) { sample = a.load(ar, t->file); vol = t->volume; }
    };
    ld(ini.get(sec, "geara"), rpmSample_, rpmVol_);
    ld(ini.get(sec, "stat"), statSample_, statVol_);
    ld(ini.get(sec, "start"), startSample_, startVol_);
    ld(ini.get(sec, "switchgear", "SWITCH_GEAR"), shiftSample_, shiftVol_);
    auto ranges = [&](const std::string& key, std::vector<Range>& out) {
        for (int k = 0; k < 8; k++) {
            auto p = splitCsv(ini.get(sec, key + std::to_string(k)));
            if (p.size() < 4) break;
            out.push_back({std::stof(p[0]), std::stof(p[1]), std::stof(p[2]), std::stof(p[3])});
        }
    };
    ranges("geara", gearA_);
    ranges("stat", stat_);
    std::string v = ini.get(sec, "minrpm"); if (!v.empty()) minRpm_ = std::stof(v);
    v = ini.get(sec, "maxrpm"); if (!v.empty()) maxRpm_ = std::stof(v);
    return rpmSample_ >= 0;
}

const SoundTypes::T* SoundTypes::byId(int id) const {
    for (auto& [n, t] : list) if (t.id == id) return &t;
    return nullptr;
}

void AmbientSounds::load(const Archive& ar, const SoundTypes& st, const std::vector<std::pair<Vec3, int>>& spots, Audio& a) {
    a_ = &a; src_.clear();
    std::map<std::string, int> loaded;
    for (auto& [pos, id] : spots) {
        const SoundTypes::T* t = st.byId(id);
        if (!t) continue;
        Src s;
        s.pos = pos;
        auto it = loaded.find(t->file);
        s.sample = it != loaded.end() ? it->second : (loaded[t->file] = a.load(ar, t->file));
        if (s.sample < 0) continue;
        s.vol = t->volume / 100.f;
        s.range = std::max(10.f, t->range);
        s.interval = t->interval;
        s.wait = t->interval * (float)(std::rand() % 100) / 100.f;  // niet allemaal tegelijk
        src_.push_back(s);
    }
}

void AmbientSounds::update(const Vec3& listener, float dt) {
    if (!a_) return;
    for (auto& s : src_) {
        float d = length(s.pos - listener) * 0.1f;  // meters (1 m = 10 eenheden)
        float g = d < s.range ? (1.f - d / s.range) * (1.f - d / s.range) : 0.f;
        if (s.interval <= 0) {  // doorlopend: lus alleen binnen bereik
            if (g > 0 && s.voice < 0) s.voice = a_->play(s.sample, 0, 1.f, true, Audio::GroupFx);
            if (g <= 0 && s.voice >= 0) { a_->stop(s.voice); s.voice = -1; }
            if (s.voice >= 0) a_->set(s.voice, s.vol * g, 1.f);
        } else {  // los: om de N..2N s
            s.wait -= dt;
            if (g > 0 && s.wait <= 0) {
                a_->play(s.sample, s.vol * g, 1.f, false, Audio::GroupFx);
                s.wait = s.interval * (1.f + (float)(std::rand() % 100) / 100.f) + a_->sampleSeconds(s.sample);
            }
        }
    }
}

void AmbientSounds::stop() {
    for (auto& s : src_) if (s.voice >= 0 && a_) { a_->stop(s.voice); s.voice = -1; }
}

void EngineSound::start(bool startSound) {
    if (!a_) return;
    a_->stop(rpmVoice_); a_->stop(statVoice_);  // opnieuw starten (nieuwe race): oude loops weg
    if (startSound) a_->play(startSample_, startVol_ / 100.f);
    rpmVoice_ = a_->play(rpmSample_, 0, 1, true);
    statVoice_ = a_->play(statSample_, 0, 1, true);
}

void EngineSound::update(float rpm, int gear, float throttle, float speed, float gain) {
    if (!a_) return;
    float f = std::clamp((rpm - minRpm_) / std::max(1.f, maxRpm_ - minRpm_), 0.f, 1.f);
    auto pick = [&](const std::vector<Range>& r) {
        if (r.empty()) return Range{};
        return r[std::clamp(gear - 1, 0, (int)r.size() - 1)];
    };
    Range ga = pick(gearA_), sa = pick(stat_);
    float drive = std::clamp(std::fabs(speed) / 4.f + throttle, 0.f, 1.f);  // aanname: rijden ↔ stationair
    float pA = 1.f + (ga.p0 + (ga.p1 - ga.p0) * f) / 100.f;
    float vA = (ga.v0 + (ga.v1 - ga.v0) * f) / 100.f * rpmVol_ / 100.f;
    float pS = 1.f + (sa.p0 + (sa.p1 - sa.p0) * f) / 100.f;
    float vS = (sa.v0 + (sa.v1 - sa.v0) * f) / 100.f * statVol_ / 100.f;
    a_->set(rpmVoice_, vA * (0.25f + 0.75f * drive) * gain, std::max(0.1f, pA));
    a_->set(statVoice_, vS * (1.f - 0.8f * drive) * gain, std::max(0.1f, pS));
    if (gear != lastGear_ && speed > 1.f && gain > 0.3f) a_->play(shiftSample_, shiftVol_ / 100.f * 0.7f * gain);
    lastGear_ = gear;
}

// ---------------------------------------------------------------- botsingen
bool HitSounds::load(const Archive& ar, const SoundTypes& st, Audio& a) {
    a_ = &a;
    auto ld = [&](const char* n, int& s, float& v) { if (const auto* t = st.find(n)) { s = a.load(ar, t->file); v = t->volume; } };
    ld("SOFT_CAR_HIT1", soft_[0], softV_); ld("SOFT_CAR_HIT2", soft_[1], softV_);
    ld("MID_CAR_HIT1", mid_[0], midV_); ld("MID_CAR_HIT2", mid_[1], midV_);
    ld("HARD_CAR_HIT1", hard_[0], hardV_); ld("HARD_CAR_HIT2", hard_[1], hardV_);
    return true;
}

void HitSounds::hit(const Vec3& pos, float impulse, const Vec3& listener) {
    if (!a_ || impulse < 3000.f) return;  // aanname: kleine tikjes geven geen geluid
    float dist = length(pos - listener) * 0.1f;  // 1 m = 10 eenheden
    float att = std::clamp(1.f - dist / 120.f, 0.f, 1.f);  // aanname: hoorbaar tot ~120 m
    if (att <= 0) return;
    int k = (n_++) & 1;
    if (impulse < 18000.f) a_->play(soft_[k], softV_ / 100.f * att);
    else if (impulse < 25000.f) a_->play(mid_[k], midV_ / 100.f * att);
    else a_->play(hard_[k], hardV_ / 100.f * att);
}

// ---------------------------------------------------------------- muziek
int playEtappeMusic(const Archive& ar, const std::string& dataDir, const SoundTypes& st, Audio& a, int etappe,
                    std::string* name) {
    Ini raser;
    if (!raser.load(dataDir + "/raser.ini")) return -1;
    auto map = splitCsv(raser.get("maps", std::to_string(etappe)));
    if (map.size() < 10) return -1;
    std::string track = raser.get("music", map[9]);
    const auto* t = st.find(track);
    if (!t) return -1;
    std::string vs = raser.get("sound", "musicvolume");
    float musicVol = vs.empty() ? 80.f : std::strtof(vs.c_str(), nullptr);
    int s = a.load(ar, t->file);
    if (name) *name = track + " (" + t->file + ")";
    return a.play(s, musicVol / 100.f * t->volume / 100.f, 1.f, true);
}
