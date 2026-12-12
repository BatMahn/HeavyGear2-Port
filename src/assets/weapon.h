// Weapon definitions: MstrWpns.bin (FUN_1008da70) entries parsed like FUN_100ee440.
#pragma once
#include <string>
#include <vector>

#include "../core/fs.h"

namespace hg2 {

struct WeaponDef {
    int classId = 0;            // leading u32 (147..231: weapon family)
    int family = 0;             // factory keyword for an authored hardpoint
    std::string name;           // Weapon_Name, e.g. "LMG"
    std::string pof;            // POF
    std::string fireSound, bulletSound, emptySound, damagedSound;
    float nextRoundTime = 0.5f; // seconds between rounds
    float velocity = 200;       // Bullet_Velocity (stored negative in the data)
    float minRange = 0, maxRange = 200;
    int burst = 1;
    float nextBurst = 0;
    int ammunition = 0;         // 0 = melee / unlimited
    int reticle = 0;
    int type = 0;               // 1 two-handed, 2 melee, 3 grenade, 7 remote grenade, 0x84 haywire
    float damage = 0, collateralRadius = 0, mortarAngle = 0;
    int trailEffect = -1, flashEffect = -1, autoBurst = 0;
    std::vector<std::string> geometry;  // weapon model LODs
    std::string bulletGeometry;
    bool beam() const {
        return family ? family == 0xb7 || family == 0xb8 || family == 0xb9 || family == 0xbe || family == 0xbf
                      : velocity >= 900;
    }
    bool mortar() const {
        return family ? family == 0xbc || family == 0xbd : classId == 0xe2;
    }
    bool guidedMissile() const { return trailEffect >= 70 && trailEffect <= 72; }
    bool guidedMortar() const { return classId == 0xe2 && (name == "LGM" || name == "HGM"); }
    bool indirectLauncher() const { return classId == 0xe2 || classId == 0xda || classId == 0xdb; }
};

bool parseWeaponDef(const uint8_t* data, size_t size, WeaponDef& out);  // token stream, without the master table's class
bool loadWeapons(const Bytes& data, std::vector<WeaponDef>& out);
// Weapon family name prefix for a gear hardpoint keyword (0xb3..0xc3).
const char* weaponForHardpointKeyword(int keyword);

}  // namespace hg2
