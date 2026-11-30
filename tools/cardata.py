#!/usr/bin/env python3
"""Lees PHYS%d.DAT (rijfysica) en CARS%d.DAT (AI-tegenstanders) naar JSON.

Afgeleid uit car_twk.cpp in spel.dat (Ghidra):
  PHYS: fwrite(&DAT_005177e0, 0xf0, 20)  -> FUN_00421f70
  CARS: fwrite(&DAT_00516e28, 0x7c, 20)  -> FUN_00422b00
Veldnamen komen uit de teksten van het verborgen tweak-menu (raser.ini TWEAK_MODE=1).
Arrays van 3 = upgrade-niveaus (standaard / upgrade 1 / upgrade 2).
Het %d in de bestandsnaam is vermoedelijk de league/moeilijkheid (DAT_0054cc46).

Gebruik: cardata.py <cd-data-map> <uitvoer.json>
"""
import json
import struct
import sys

# (naam, offset, aantal floats)
PHYS_FIELDS = [
    ('massa', 0x00, 1),                    # "Adjust car weight"
    ('gewicht_voor', 0x04, 1),             # "car weight share front"
    ('gewicht_achter', 0x08, 1),           # "car weight share rear"
    ('wielstraal', 0x0c, 1),               # "wheel radius"
    ('afstand_voor', 0x10, 1),             # "Current distance" (vermoedelijk zwaartepunt-vooras)
    ('afstand_achter', 0x14, 1),           # idem achteras
    ('frontaal_oppervlak', 0x18, 1),       # "surface exposed to air"
    ('max_stuurhoek', 0x1c, 1),            # radialen
    ('max_remkracht', 0x20, 1),
    ('motor_A_max_vermogen', 0x24, 3),     # "Parameter A: max power"
    ('motor_B_piekpositie', 0x30, 3),      # "Parameter B: peak position"
    ('motor_C_basiskracht', 0x3c, 3),      # "Parameter C: default force"
    ('versnellingen', 0x48, 18),           # 3 bakken x 6 verhoudingen
    ('max_toerental', 0x90, 3),            # "Maximum RPM in gear" (per niveau)
    ('band2_A_steilheid', 0x9c, 3),        # Magic Formula II; welke as voor/achter is nog onzeker
    ('band2_B_afval', 0xa8, 3),
    ('band2_C_afvalmoment', 0xb4, 3),
    ('band1_A_steilheid', 0xc0, 3),
    ('band1_B_afval', 0xcc, 3),
    ('band1_C_afvalmoment', 0xd8, 3),
    ('band_wrijvingsfactor', 0xe4, 3),
]
CARS_FIELDS = [
    ('onbekend_00', 0x00, 6),
    ('acceleratie_per_versnelling', 0x18, 6),
    ('onbekend_30', 0x30, 6),
    ('max_snelheid_per_versnelling', 0x48, 6),
    ('schakel_omhoog', 0x60, 1),
    ('schakel_omlaag', 0x64, 1),
    ('onbekend_68', 0x68, 1),
    ('remkracht', 0x6c, 1),
    ('wrijving', 0x70, 1),
    ('onbekend_74', 0x74, 1),
    ('stuursnelheid', 0x78, 1),
]


def unpack(data, base, fields):
    out = {}
    for name, off, n in fields:
        v = list(struct.unpack_from(f'<{n}f', data, base + off))
        if name == 'versnellingen':
            v = [v[i:i + 6] for i in range(0, 18, 6)]
        out[name] = v[0] if n == 1 else [round(x, 6) for x in v] if name != 'versnellingen' else v
    return out


def main():
    datadir, outpath = sys.argv[1:3]
    result = {}
    for lvl in range(3):
        p = open(f'{datadir}/Phys{lvl}.dat', 'rb').read()
        c = open(f'{datadir}/cars{lvl}.dat', 'rb').read()
        result[f'league{lvl}'] = {
            'phys': [unpack(p, i * 0xf0, PHYS_FIELDS) for i in range(20)],
            'cars': [unpack(c, i * 0x7c, CARS_FIELDS) for i in range(20)],
        }
    json.dump(result, open(outpath, 'w'), indent=1)
    print('geschreven:', outpath)


if __name__ == '__main__':
    main()
