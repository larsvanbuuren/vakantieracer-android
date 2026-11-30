// Delphi-formulieren (DFM, binair "TPF0") uit de RCDATA-resources van een PE-bestand (Menu.exe).
// Zie tools/dfm.py voor dezelfde lezer in Python (met uitvoer naar tekst/bestanden).
#pragma once
#include <map>
#include <string>
#include <vector>

#include "assets.h"

struct DfmComp {
    std::string name, cls;
    std::map<std::string, std::string> props;  // getallen als tekst, strings/idents/sets als tekst
    std::map<std::string, Bytes> bins;          // binaire eigenschappen (DIB, Picture.Data, lettertype, wav)
    std::vector<DfmComp> kids;

    const DfmComp* find(const std::string& n) const;  // zoekt recursief op naam
    int num(const std::string& key, int def = 0) const;
    std::string str(const std::string& key, const std::string& def = "") const;
    const Bytes* bin(const std::string& key) const;
};

// Leest alle formulieren uit een PE-bestand; sleutel = resourcenaam (bv. "TFRMMAINSCREEN").
bool loadDfmForms(const Bytes& exe, std::map<std::string, DfmComp>& forms, std::string& err);
