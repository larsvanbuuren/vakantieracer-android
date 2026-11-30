// Kleine AVI-lezer met Cinepak-decoder (eigen implementatie) voor de personagefilmpjes in MenuData
// (sjonnie.avi, oudjes.avi, hippie.avi, sjaak.avi, smaksie.avi: 'cvid' 320×240, 15 fps, 50 beelden, geen geluid).
// Origineel: TfrmWinRace.FormShow speelt static.ini [charN] video in pnlMovie (224,144 308×233);
// medWinnerNotify spoelt terug en speelt opnieuw zodra hij stopt (herhalen).
#pragma once
#include <cstdint>
#include <string>
#include <vector>

class CinepakAvi {
public:
    bool load(const std::string& path);
    int width() const { return w_; }
    int height() const { return h_; }
    int frames() const { return (int)chunks_.size(); }
    double fps() const { return fps_; }
    // Decodeert t/m beeld n (vanaf het laatst gedecodeerde, of opnieuw vanaf 0) en geeft RGBA (w×h×4) terug.
    const std::vector<uint8_t>& frame(int n);

private:
    struct Strip { uint8_t v4[256][6], v1[256][6]; };
    void decode(const uint8_t* d, size_t n);
    void block(int x, int y, const uint8_t* e[4], bool v1);
    std::vector<uint8_t> file_;
    std::vector<std::pair<size_t, size_t>> chunks_;  // (offset, grootte) van de beeldchunks
    std::vector<Strip> strips_;
    std::vector<uint8_t> rgba_;
    int w_ = 0, h_ = 0, cur_ = -1;
    double fps_ = 15;
};
