// Geluid: eenvoudige mixer (SDL-audio of offline naar een buffer) + motorgeluid en botsingen
// volgens sound.ini / car_snd.ini.
//
// sound.ini [SndTypes]: N = NAAM, bestand.wav, ?, volume (0..100), ?, ?, groep.
// car_snd.ini [CarN] (N = autonummer uit Car_cfg): GearA = geluidstype (toerental-loop),
//   GearAk = toonhoogte_laag, toonhoogte_hoog, volume_laag, volume_hoog per versnelling k;
//   Stat/Statk idem voor stationair; Start = startgeluid; MinRpm/MaxRpm.
// AANNAMES (de afspeelcode in snd_main.cpp is nog niet ontleed): toonhoogte = 1 + waarde/100,
//   lineair tussen laag en hoog over MinRpm..MaxRpm; volume = waarde/100 × typevolume/100;
//   stationair mengt weg naarmate de auto rijdt/gas geeft; GearB en Cylinders nog ongebruikt.
#pragma once
#include <mutex>
#include <string>
#include <vector>

#include "assets.h"
#include "mathx.h"

class Audio {
public:
    static constexpr int kRate = 44100;
    bool openDevice();                 // SDL-audio; zonder: alleen offline mixen
    void close();
    int load(const Archive& ar, const std::string& wavName);  // sample-id of −1
    // groep: volume uit het optiesmenu (gSettings) wordt in de mixer toegepast
    enum Group { GroupFx = 0, GroupMusic = 1, GroupVoice = 2 };
    int play(int sample, float volume, float pitch = 1.f, bool loop = false, int group = GroupFx);  // stem-id of −1
    void set(int voice, float volume, float pitch);
    void stop(int voice);
    void stopAll();
    float sampleSeconds(int sample);  // lengte van een geladen sample (s), 0 als onbekend
    int sampleCount();               // aantal geladen samples (voor trimSamples)
    void trimSamples(int keep);      // samples vanaf `keep` vrijgeven (eerst stopAll)
    bool isOpen() const { return dev_ != 0; }
    // eigen WAV-bytes (bv. uit MenuData of Menu.exe) laden; sample-id of −1
    int loadBytes(const Bytes& wav);
    void mix(float* stereo, int frames);  // offline of vanuit de callback
    // geluidsstroom (bv. het introfilmpje): stereo, eigen samplefrequentie, wordt bij de stemmen gemengd
    void streamPush(const float* stereo, int frames, int rate, int group = GroupMusic);
    void streamClear();
    float streamBuffered();  // seconden die nog in de buffer zitten
    float master = 0.6f;
    float groupGain[3] = {1, 1, 1};  // Fx, Music, Voice

private:
    struct Sample { std::vector<float> data; int channels = 1, rate = kRate; };
    struct Voice { int sample = -1; double pos = 0; float vol = 0, pitch = 1; bool loop = false, active = false; int group = 0; };
    std::vector<Sample> samples_;
    std::vector<Voice> voices_;
    std::vector<float> stream_;      // stereo, op streamRate_
    double streamPos_ = 0;
    int streamRate_ = kRate, streamGroup_ = GroupMusic;
    std::mutex mu_;
    unsigned dev_ = 0;
    static void callback(void* self, unsigned char* stream, int len);
};

struct SoundTypes {
    struct T { std::string file; float volume = 100, range = 0, interval = 0; int id = -1; };  // range 0..4000, interval 0..100
    bool load(const std::string& dataDir);
    const T* find(const std::string& name) const;
    const T* byId(int id) const;
    std::vector<std::pair<std::string, T>> list;
};

// Omgevingsgeluiden (World::soundSpots). Origineel: DirectSound-3D-bron op het object (FUN_0043cbd0).
// AANNAMES (velden sound.ini: naam, bestand, vlag, volume, bereik 0..4000, getal 0..100, groep):
//   bereik = hoorafstand in meters (volume (1 − d/bereik)²); laatste getal 0 = doorlopend in een lus,
//   anders los geluid dat ongeveer elke N..2N seconden opnieuw klinkt zolang de speler binnen bereik is.
class AmbientSounds {
public:
    void load(const Archive& ar, const SoundTypes& st, const std::vector<std::pair<Vec3, int>>& spots, Audio& a);
    void update(const Vec3& listener, float dt);  // listener in wereldeenheden
    void stop();
private:
    struct Src { Vec3 pos; int sample = -1; float vol = 1, range = 100, interval = 0, wait = 0; int voice = -1; };
    std::vector<Src> src_;
    Audio* a_ = nullptr;
};

class EngineSound {
public:
    bool load(const Archive& ar, const std::string& dataDir, const SoundTypes& st, Audio& a, int carIndex);
    void start(bool startSound = true);
    // rpm, versnelling (1..6), gas 0..1, snelheid m/s; gain = volume (tegenstanders: op afstand zachter)
    void update(float rpm, int gear, float throttle, float speed, float gain = 1.f);
private:
    struct Range { float p0 = 0, p1 = 0, v0 = 90, v1 = 90; };
    Audio* a_ = nullptr;
    int rpmSample_ = -1, statSample_ = -1, startSample_ = -1, shiftSample_ = -1;
    float rpmVol_ = 95, statVol_ = 95, startVol_ = 100, shiftVol_ = 75;
    int rpmVoice_ = -1, statVoice_ = -1;
    std::vector<Range> gearA_, stat_;
    float minRpm_ = 800, maxRpm_ = 6000;
    int lastGear_ = 1;
};

// Botsgeluiden: SOFT/MID/HARD_CAR_HIT naar botsimpuls (FUN_0043bd60: < 18000 / < 25000 / daarboven N·s),
// willekeurig 1 van 2, zachter op afstand van de luisteraar.
class HitSounds {
public:
    bool load(const Archive& ar, const SoundTypes& st, Audio& a);
    void hit(const Vec3& pos, float impulse, const Vec3& listener);  // impuls in N·s
private:
    Audio* a_ = nullptr;
    int soft_[2] = {-1, -1}, mid_[2] = {-1, -1}, hard_[2] = {-1, -1};
    float softV_ = 70, midV_ = 70, hardV_ = 80;
    int n_ = 0;
};

// Muziek per etappe (raser.ini): [MAPS] N = …, kolom 9 = index in [MUSIC] (namen van sound.ini-types,
// groep MUSIC); MUSICVOLUME 0..100. Speelt als loop. Geeft de stem terug (−1 = geen).
int playEtappeMusic(const Archive& ar, const std::string& dataDir, const SoundTypes& st, Audio& a, int etappe,
                    std::string* name = nullptr);

bool writeWav(const std::string& path, const std::vector<float>& stereo, int rate);
