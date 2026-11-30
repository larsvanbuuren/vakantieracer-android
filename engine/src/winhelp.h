// Leest de helpteksten uit een WinHelp-bestand (VRACER.HLP op de cd). Het menu (Menu.exe) opent per
// scherm een onderwerp via een contextnummer (|CTXOMAP), bv. 2 = Hoofdmenu, 12 = Jacques Mobiele Garage.
// Alleen tekst: plaatjes (|bm*), opmaak en koppelingen worden overgeslagen.
#pragma once
#include <map>
#include <string>
#include <vector>

struct HelpTopic {
    std::string title;
    std::vector<std::string> paras;  // Latin-1
};

// contextnummer → onderwerp
bool loadWinHelp(const std::string& path, std::map<int, HelpTopic>& out);
