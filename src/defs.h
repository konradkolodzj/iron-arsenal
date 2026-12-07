// Static game data: items, buildings, recipes, weapons, designs, enemies.
#pragma once
#include <array>
#include <cstdint>
#include <memory>
#include <string>
#include <utility>
#include <vector>

constexpr float PI_F = 3.14159265358979f;

enum Faction { F_GERMANY = 0, F_USSR = 1 };

struct Color {
    float r, g, b, a;
    Color(float r_ = 1, float g_ = 1, float b_ = 1, float a_ = 1) : r(r_), g(g_), b(b_), a(a_) {}
    Color operator*(float k) const { return Color(r * k, g * k, b * k, a); }
    Color withA(float na) const { return Color(r, g, b, na); }
};

// ---------------------------------------------------------------- items
enum Item : uint8_t {
    I_NONE,
    I_ORE, I_COAL, I_WOOD, I_RUBBER,           // raw (arrive by train)
    I_STEEL, I_PLATE, I_HULL, I_CASTING,       // metal
    I_TRACK, I_WHEEL, I_MECH, I_ENGINE,        // running gear
    I_RBARREL, I_STOCK,                        // small arms parts
    I_RIFLE, I_MG, I_ATRIFLE,                  // small arms
    I_GUN1, I_GUN2, I_GUN3, I_GUN4, I_GUN5,    // gun barrels (by tier)
    I_COUNT
};

struct ItemInfo {
    const char* name;
    Color col;
    int importPrice; // per unit when ordered by train (0 = not importable)
    int wagonCap;    // units per wagon
    int sellPrice;   // export price from HQ stock
};
extern const ItemInfo ITEMS[I_COUNT];
const char* itemName(int it, Faction f);
inline Item gunItem(int tier) { return (Item)(I_GUN1 + tier - 1); }
using ItemCounts = std::array<int, I_COUNT>;

// ---------------------------------------------------------------- buildings
enum BType {
    B_NONE, B_HQ, B_BELT, B_INSERTER, B_PLATFORM,
    B_FURNACE, B_ROLLING, B_PRESS, B_FOUNDRY, B_MACHINESHOP, B_WOODSHOP,
    B_SMALLARMS, B_WHEELSHOP, B_ENGINEWORKS, B_GUNWORKS, B_ASSEMBLY,
    B_TRENCH,
    B_COUNT
};

struct BuildingDef {
    const char* name;
    int w, h;
    int cost;
    int workers;
    float height;
    Color col;
    float hp;
    const char* desc;
};
extern const BuildingDef BDEFS[B_COUNT];
inline bool isMachine(int t) { return t >= B_FURNACE && t <= B_ASSEMBLY; }

struct Recipe {
    BType machine;
    const char* name;
    std::vector<std::pair<Item, int>> in;
    Item out;
    int outN;
    float time;
    int gunTier; // required unlocked gun tier (0 = none)
};
extern const std::vector<Recipe> RECIPES;
std::vector<int> recipesFor(int btype);

// ---------------------------------------------------------------- weapons
enum WeaponId { W_NONE, W_RIFLE, W_MG, W_ATRIFLE, W_GUN1, W_GUN2, W_GUN3, W_GUN4, W_GUN5, W_COUNT };
// shell types, War Thunder style: they differ in normalisation, ricochet angles and behind-armour effect
enum Shell { SH_BALL, SH_AP, SH_APHE, SH_APCBC, SH_HEAT };
struct Weapon {
    const char* name;
    float pen;      // mm of flat (0 deg) armour it defeats at point blank
    float dmgHard;  // damage vs vehicles when penetrating
    float dmgSoft;  // damage vs infantry / crews
    float range;    // tiles
    float reload;   // seconds
    float acc;      // base hit chance
    float caliber;  // mm (overmatch)
    int shell;      // Shell
    float penLoss;  // fraction of penetration lost per tile of range
};
extern const Weapon WEAPONS[W_COUNT];
struct ShellInfo {
    const char* name;
    float normalize; // degrees the shell turns into the plate
    float ricoStart; // ricochet becomes possible at this impact angle (deg)
    float ricoFull;  // ...and certain at this one
    float afterPen;  // damage multiplier after a penetration
};
extern const ShellInfo SHELLS[5];
inline WeaponId gunWeapon(int tier) { return tier <= 0 ? W_MG : (WeaponId)(W_GUN1 + tier - 1); }
const char* gunName(int tier, Faction f);
const char* gunShort(int tier, Faction f);
const char* gunDesignName(int tier, Faction f); // e.g. "7.5 cm PaK 40" (AT gun design names)

// ---------------------------------------------------------------- tech / designs
struct Tech {
    int gunTier = 1;
    bool halftrack = false;
    bool medium = false;
    bool heavy = false;
    bool cast = false;
    bool large = false;
    bool wide = false;
    bool torsion = false;
};

enum DKind { DK_TANK, DK_HALFTRACK, DK_ATGUN };
enum Chassis { CH_LIGHT, CH_MEDIUM, CH_HEAVY }; // weight class (fielded vehicles)
enum TrackT { TR_NARROW, TR_STANDARD, TR_WIDE, TR_NONE }; // TR_NONE: no tracks, the wheels drive (a wheeled vehicle)
enum Susp { SU_LEAF, SU_CHRISTIE, SU_TORSION };
// old turret classes, still used to describe enemy vehicles
enum TurretT { TU_NONE, TU_SMALL, TU_MED_WELDED, TU_MED_CAST, TU_LARGE_CAST, TU_COUNT };

// ---------------------------------------------------------------- armour (sloped plates)
struct Plate {
    float t = 0; // thickness, mm
    float a = 0; // slope from vertical, degrees
};
float losThickness(Plate p);   // t / cos(a): line-of-sight thickness for a level shot from straight ahead
// one flat armour plate of a designed vehicle, as the shells see it
struct ArmorFace {
    float nx = 0, ny = 0, nz = 0; // outward normal (hull frame; turret plates in the turret frame)
    float area = 0;               // m^2
    float t = 0;                  // mm (cast steel already discounted)
    bool turret = false;
    bool low = false;             // lower side plate behind the running gear
    std::vector<float> tri;       // triangles, 9 floats each (metres; turret: x/y from the ring centre, z from the ground)
};
struct ArmorSet {
    Plate hf, hs, hr;     // upper hull: front (glacis), side, rear
    Plate hfl, hsl, hrl;  // lower hull: front, side (behind the running gear), rear
    Plate tf, ts, tr;     // turret (or gun shield): front, side, rear
    bool turret = false;
    bool openTop = false; // crew exposed to small-arms fire
    // projected areas (m^2) of [upper hull, lower hull, turret] seen from the front, the side and the rear:
    // a shot lands on each part in proportion to the area it presents
    float aF[3] = {1, 1, 1}, aS[3] = {1, 1, 1}, aR[3] = {1, 1, 1};
    // designed vehicles: every plate on its own (shells pick one by the area it shows them)
    std::shared_ptr<const std::vector<ArmorFace>> faces;
    float wheelCover = 0;  // share of the lower side hidden behind road wheels
    float wheelArmor = 0;  // extra mm a road wheel adds in front of the lower side
};

// what a vehicle looks like (drives the 3D model)
enum LookKind { LK_TANK, LK_HALFTRACK, LK_ARMCAR, LK_ATGUN };
enum WheelStyle { WS_BOGIE, WS_CHRISTIE, WS_TORSION, WS_INTERLEAVED, WS_TYRE }; // WS_TYRE: rubber tyre, never under a track
constexpr int WHEEL_TYPES = 5;
enum TurretShape { TS_NONE, TS_ROUND_SMALL, TS_BOX, TS_HEX_CAST, TS_ROUND_CAST, TS_BIG_BOX, TS_OPEN, TS_BP_WELDED, TS_BP_CAST };
enum Paint { PT_GREY, PT_DUNKELGELB, PT_GREEN };
struct BodyMesh; // triangles of a designed hull and turret (blueprint.cpp)
struct Look {
    int kind = LK_TANK;
    float len = 1.2f, wid = 0.7f; // hull (tiles)
    float hullH = 0.2f;           // upper hull height above the track top
    float trackH = 0.22f;         // track run height
    float trackW = 0.14f;
    float glacis = 10;            // upper front plate, deg from vertical
    float sideSlope = 0;          // upper side plates
    float rearSlope = 10;
    bool superstructure = true;   // German box hull overhanging the tracks
    int wheels = 6;
    int wheelStyle = WS_TORSION;
    bool returnRollers = true;
    bool frontDrive = true;
    int turret = TS_BOX;
    float turretX = 0;            // turret ring along the hull (fraction of len)
    float turretS = 1;            // turret scale
    int gun = 1;                  // 0 MG, 1..5 tier
    bool muzzleBrake = false;
    bool skirts = false;
    bool cupola = true;
    bool hullMG = true;
    bool casemate = false;
    int paint = PT_GREY;
    int faction = 0;
    // AT gun
    int shield = 6;
    int atWheels = 2;
    bool splitTrail = true;
    float shieldA = 25, shieldW = 0.36f, shieldH = 0.22f; // tiles
    // built in the designer (tiles, degrees)
    bool bp = false;
    float lfp = 45, rearL = 30;   // lower front / rear plate slopes
    float tLen = 0, tWid = 0, tH = 0, aTF = 0, aTS = 0, aTR = 0;
    bool openTop = false;
    int nSeats = 0;               // people drawn in open vehicles and around AT guns
    float seat[12][3] = {};       // hull frame, z = bottom of the seat box
    int seatType[12] = {};
    // free-form hull and turret from the designer (shared: every tank of a design uses the same mesh)
    std::shared_ptr<const BodyMesh> mesh;
    int nwx = 0;                  // road wheels at chosen places (tiles along the hull); 0 = evenly spaced
    float wx[16] = {};
    int wt[16] = {};              // each wheel's type (WheelStyle)
    bool tracked = true;          // false: the wheels run on the ground (wheeled vehicle)
    float trackX0 = 0, trackX1 = 0; // track run (tiles) when it does not span the whole hull (half-tracks built in the bureau)
    int rollers = 3;              // return rollers per side
    bool coax = true;             // old designs: a coaxial MG beside the gun
    int nMG = 0;                  // machine guns placed in the bureau: x, y, z (tiles; turret ones in the turret frame), turret
    float mg[8][4] = {};
};

// ---------------------------------------------------------------- blueprints (the vehicle designer)
// Every tank / half-track is a blueprint: a hull and turret built from plates (thickness and slope each),
// with crew seats and modules placed inside. Metres, hull frame: x forward from the hull centre, y left,
// z up from the ground.
constexpr float M_PER_TILE = 4.5f; // 1 map tile is about 4.5 m
constexpr float BP_CLEAR = 0.4f;   // belly height above the ground

enum PlateId {
    PL_UFP, PL_LFP, PL_SIDE, PL_SIDE_L, PL_REAR, PL_REAR_L, PL_ROOF, PL_FLOOR,
    PL_TF, PL_TS, PL_TR, PL_TROOF,
    PL_COUNT
};
const char* plateName(int pl, DKind k = DK_TANK);

enum PartType {
    PA_DRIVER, PA_GUNNER, PA_LOADER, PA_COMMANDER, PA_RADIO, PA_PASSENGER, // seats
    PA_ENGINE, PA_TRANSMISSION, PA_FUEL, PA_AMMO, PA_RADIOSET,              // modules
    PA_MG,                                                                  // a machine gun: fires only if a crewman can reach it
    PA_COUNT
};
struct PartInfo {
    const char* name;
    const char* tag;    // short label drawn in the editor
    float sx, sy, sz;   // box size (m); the engine's comes from the engine choice
    float mass;         // tonnes
    bool crew;          // a person (seat)
    Color col;
    const char* desc;
};
extern const PartInfo PARTS[PA_COUNT];
inline bool isCrew(int t) { return t >= PA_DRIVER && t <= PA_RADIO; }
inline bool isPerson(int t) { return t >= PA_DRIVER && t <= PA_PASSENGER; }
const char* partName(int type, DKind k);

struct Part {
    int type = PA_DRIVER;
    float x = 0, y = 0, z = 0; // centre x / y, bottom z
};

// Free-form armour: a hull or turret is the solid inside its side outline (seen from the right: u = x forward,
// v = z up; a closed polygon with any number of corners) and within its half cross-section (u = y out from the
// centre line, v = z up; corners from the bottom to the top, mirrored on the other side). Each corner carries the
// thickness of the plate that runs from it to the next corner, so every facet is its own plate.
struct BPt { float u = 0, v = 0, t = 10; };
struct Body {
    std::vector<BPt> side;  // closed outline, counter-clockwise
    std::vector<BPt> cross; // v never decreases; the first / last corner sit at the outline's bottom / top
};

enum TurretBP { TB_NONE, TB_WELDED, TB_CAST }; // TB_NONE: casemate (or an open gun mount on an open-top hull)
const char* turretBPName(int t);

struct Blueprint {
    // hull
    float len = 4.8f;  // nose to tail at the fender line
    float wid = 1.6f;  // lower hull between the tracks (the superstructure also covers the tracks)
    float lowH = 0.65f; // belly to the fender line
    float upH = 0.5f;  // fender line to the roof
    float aUFP = 20, aLFP = 40, aSide = 0, aRear = 12, aRearL = 30; // plate slopes, deg from vertical
    bool openTop = false;
    // turret
    int turret = TB_WELDED;
    float tx = 0.2f;   // turret centre (= ring centre) along the hull
    float tLen = 1.6f, tWid = 1.4f, tH = 0.65f;
    float aTF = 10, aTS = 18, aTR = 10;
    float thick[PL_COUNT] = {30, 25, 15, 15, 15, 10, 10, 6, 30, 15, 15, 8}; // mm
    std::vector<Part> parts;
    // the real shape (the numbers above only seed it: see shapeFromParams)
    Body hull, tur;            // hull in the hull frame; turret from its ring centre and its base
    float trackH = 1.05f;      // top of the track run above the ground (m)
    float gunZ = -1;           // gun trunnion height (turret: above the turret base; casemate: above the ground); < 0 = automatic
};
// (re)build the hull and turret outlines from the simple numbers (len, wid, slopes, thick[] ...)
void shapeFromParams(Blueprint& b, float trackW);

struct EngineOpt { const char* name; float hp, mass, sx, sy, sz; int engines; int tech; }; // tech 0 none, 1 medium, 2 heavy
extern const EngineOpt ENGINES[4];
constexpr int ENGINE_COUNT = 4;
float trackWidthM(int tracks);

struct Design {
    std::string name = "New design";
    DKind kind = DK_TANK;
    int gun = 1;          // 0 = machine gun only
    bool coaxMG = true;   // coaxial MG next to the main gun (a radio operator seat adds a bow MG)
    // running gear and power (tanks; half-tracks use the engine only)
    int tracks = TR_STANDARD;
    int roadWheels = 5;   // per side
    int wheelStyle = WS_TORSION; // the wheels themselves, whatever springs them
    std::vector<float> wheelX;   // road wheel centres along the hull (m); empty = evenly spaced
    std::vector<int> wheelT;     // each wheel's type (WheelStyle), in step with wheelX; empty = all wheelStyle
    int rollers = 3;      // return rollers per side
    int susp = SU_LEAF;
    int engine = 0;
    Blueprint bp;
    // AT gun (bp.parts holds the crew positions; x forward from the axle)
    int atWheels = 2;
    int shield = 6;       // shield thickness mm
    float shieldA = 25;   // lean back from vertical, deg
    float shieldW = 1.6f; // m
    float shieldH = 1.0f; // m
    bool splitTrail = false;
};

// outline maths (blueprint.cpp)
float outlineArea(const std::vector<BPt>& p);                   // signed, > 0 counter-clockwise
bool outlineSimple(const std::vector<BPt>& p);                  // closed, no crossing or touching edges
bool inOutline(const std::vector<BPt>& p, float u, float v);
void outlineSpans(const std::vector<BPt>& p, float v, std::vector<float>& us); // where the line v crosses it
float outlineTop(const std::vector<BPt>& p, float u);           // highest v of the outline at u (-1e9 if none)
float crossHalfW(const std::vector<BPt>& c, float v, int side); // side -1 just below v, +1 just above, 0 the wider
void fixBody(Body& b);                                          // counter-clockwise, cross-section in step with the outline
void outlineBounds(const std::vector<BPt>& p, float& u0, float& u1, float& v0, float& v1);

// derived hull / turret geometry (metres)
struct HullShape {
    Body hull, tur;                    // the outlines (turret: from the ring centre and the turret base)
    float trackW = 0.4f, W = 2.4f;     // track width, overall width
    float trackIn = 0.8f;              // inner edge of the tracks (y)
    float zB = 0, zF = 0, zR = 0;      // belly, top of the track run, highest point of the hull
    float x0 = 0, x1 = 0;              // hull rear / front extremes
    float xN = 0, xT = 0;              // front / rear end of the track run
    bool turret = false;
    bool cast = false;                 // rounded cast turret
    bool openTop = false;
    float tx = 0, tz0 = 0;             // turret ring centre along the hull, turret base height
    float tx0 = 0, tx1 = 0;            // turret rear / front extremes (hull frame)
    float tw = 0, tH = 0, tz1 = 0;     // turret widest half width, height, top
    float ring = 0;                    // turret ring diameter
    float frontAt(float z) const;      // hull front x at height z
    float rearAt(float z) const;
    float halfWAt(float z) const;      // hull half width at height z
    float topAt(float x) const;        // hull top at x
    float tFrontAt(float h) const;     // turret front x (from the ring centre) at h above its base
    float tRearAt(float h) const;
    float tHalfWAt(float h) const;
    bool inHull(float x, float y, float z) const;
    bool inTurret(float x, float y, float z) const;
};
HullShape hullShape(const Design& d);

// every plate of a body, with its 3D shape
struct PlateGeo {
    int prof = 0, idx = 0;       // 0 side outline edge, 1 cross-section segment (one on each side)
    float t = 0;                 // mm
    float nx = 0, ny = 0, nz = 0; // outward normal (cross-section plates: the +y one)
    float area = 0;              // m^2 (cross-section plates: one side)
    float slope = 0;             // deg from vertical (0 upright, 90 flat)
    float cz = 0;                // centre height
    bool open = false;           // open-top roof: not there
    std::vector<float> tri;      // triangles, 9 floats each (cross-section plates: the +y one; mirror y for the other)
};
void bodyPlates(const Body& b, bool openTop, float topV, std::vector<PlateGeo>& out);
// what a plate is for (PL_UFP, PL_SIDE, ...) from where it faces
int plateRole(const PlateGeo& g, bool turret, float zF);
std::string bodyPlateName(const Blueprint& bp, int body, int prof, int idx, float zF);
void bodyPlateNames(const std::vector<PlateGeo>& P, bool turret, float zF, std::vector<std::string>& out);
void setRoleThick(Design& d, int role, float mm);
// how much harder a plate is to make than an upright or flat one (0 = easy, ~1 = steeply sloped)
float plateWork(float slopeDeg);
// road wheel radius (m) and evenly spaced centres along the track run
float wheelRadius(int style, float trackH);
int wheelTypeAt(const Design& d, int i);       // type of wheel i (per-wheel type, else the design's wheel style)
bool roadWheelType(int t);                     // runs inside a track (everything but tyres)
// the track run along the hull (m): from the hull ends, or around the road wheels when tyres share the side
void trackRun(const Design& d, const HullShape& s, float& xa, float& xb);
void autoWheelX(int style, int n, float xa, float xb, float trackH, std::vector<float>& out);
void wheelPositions(const Design& d, const HullShape& s, std::vector<float>& out);

struct BodyMesh {
    HullShape S;                          // metres
    std::vector<float> hull, open, tur;   // triangles (tiles): hull, open-top floor, turret (turret frame)
    float gunX = 0, gunZ = 0;             // barrel origin (tiles; turret frame if there is a turret)
};
std::shared_ptr<const BodyMesh> buildBodyMesh(const Design& d, const HullShape& s);
void buildArmorFaces(const Design& d, const HullShape& s, std::vector<ArmorFace>& out);

// one module / crew member of a fielded vehicle (box in metres; turret parts in the turret frame)
struct VPart {
    int type = 0;
    bool dead = false;
    bool turret = false;
    float x0 = 0, x1 = 0, y0 = 0, y1 = 0, z0 = 0, z1 = 0;
};

struct DesignStats {
    float weight = 0;   // tonnes
    float power = 0;    // hp
    float speed = 0;    // tiles / s
    float hp = 0;
    float armorF = 0, armorS = 0; // line-of-sight thickness, front / side (for display & AI)
    ArmorSet arm;
    Look look;
    float turnRate = 1; // rad/s hull
    float traverse = 1; // rad/s turret / gun
    bool casemate = false;
    int crew = 0;
    int passengers = 0;
    bool bowMG = false;
    float reloadK = 1, accK = 1, scanK = 1; // crew efficiency
    float cover = 0;    // AT guns: share of the crew behind the shield
    float pressure = 0; // ground pressure kg/cm^2
    float suspLoad = 0; // weight / suspension capacity
    float rideK = 1;    // ride quality: cross-country speed factor from the suspension
    float moveAcc = 0.55f; // hit chance kept while firing on the move
    int wheels = 0;     // road wheels per side
    int mgs = 0, mgParts = 0; // machine guns with a crewman at them, and placed in all
    bool wheeled = false;     // no tracks
    int nPlates = 0, nSloped = 0; // welded plates, and how many of them are sloped
    float slopeWork = 0; // extra work for sloped plates (sum of plateWork)
    float plateMass = 0, turretMass = 0;
    float buildTime = 0;
    int moneyCost = 0;
    float size = 1;     // hit size multiplier
    ItemCounts bom{};
    HullShape shape;
    std::vector<VPart> parts;
    std::vector<int> badParts;     // indices into bp.parts with a placement problem
    std::vector<std::string> errors;
    std::vector<std::string> notes;
};
DesignStats computeStats(const Design& d, const Tech& t, Faction f = F_GERMANY);
std::vector<Design> defaultDesigns(Faction f);
// a fresh design to build by hand: a plain box hull (vehicles) or a bare gun carriage, nothing else
Design blankDesign(DKind k, Faction f);
// which machine guns have a crewman within reach (one man works one MG; the gunner may also fire a coaxial one)
void mannedMGs(const Design& d, std::vector<int>& mgIdx, std::vector<bool>& manned);
// put a machine gun next to part `crew` (coaxial beside the breech for the gunner, else in front of him); false if no room
bool placeMGNear(Design& d, int crew);
Design presetDesign(int which, Faction f); // 0 AT gun, 1 light tank, 2 half-track, 3 medium, 4 casemate, 5 heavy
const char* trackName(int t);
const char* suspName(int s);
const char* kindName(int k);

// blueprint tools (blueprint.cpp)
void partBox(const Design& d, const Part& p, float b[6]);   // x0 x1 y0 y1 z0 z1
bool breechBox(const Design& d, float b[6]);                // false if no gun breech
float breechLength(int tier);
float ringNeeded(int tier);
bool partInTurret(const Design& d, const Part& p);
// why a part can't stay where it is ("" if fine)
std::string partProblem(const Design& d, int idx);
bool autoPlace(Design& d, int type, float nearX = 1e9f, float nearY = 1e9f, float nearZ = 1e9f);
void autoLayout(Design& d);
float plateSlope(const Design& d, int pl);       // degrees from vertical
void setPlateSlope(Design& d, int pl, float deg);
float plateArea(const Design& d, int pl);         // m^2
bool plateExists(const Design& d, int pl);
// fielded parts for an enemy vehicle described by its look (cached per type)
std::vector<VPart> enemyParts(int enemyType, Faction ef, HullShape& shape);

// ---------------------------------------------------------------- enemies
enum EnemyType { E_INF, E_MG, E_ATR, E_ARMCAR, E_LIGHT, E_MED1, E_MED2, E_HEAVY, E_COUNT };
struct EnemyDef {
    float cost;    // wave budget points
    int minWave;
    bool vehicle;
    int men;       // infantry
    float hp;
    float speed;
    WeaponId w1, w2;
    int chassis;   // visual size
    bool turret;
    float size;
};
extern const EnemyDef ENEMIES[E_COUNT];
const char* enemyName(int e, Faction enemyFaction);
const ArmorSet& enemyArmor(int e, Faction enemyFaction);
Look enemyLook(int e, Faction enemyFaction);
Look designLook(const Design& d, Faction f);

// War Thunder-style impact maths
struct ImpactResult {
    bool pen = false, ricochet = false;
    float overmatch = 0;  // 0..1
    float angle = 0;      // impact angle vs plate normal, deg
    float effective = 0;  // effective thickness, mm
    float penNow = 0;     // shell penetration at that range, mm
};
// plate hit at horizontal angle `horiz` (deg between shot and plate normal in the ground plane)
ImpactResult resolveImpact(const Weapon& w, Plate p, float horizDeg, float distTiles, float rand01, float randPen);

// ---------------------------------------------------------------- infantry squads (designed in the bureau)
struct SquadMan { float x = 0, y = 0; int weapon = 1; }; // place in the formation (tiles, x forward, y left), WeaponId
struct SquadDesign {
    std::string name = "New squad";
    std::vector<SquadMan> men;
};
std::vector<SquadDesign> defaultSquads(Faction f);
int squadMoney(const SquadDesign& s);                        // recruitment money
void squadItems(const SquadDesign& s, ItemCounts& need);     // weapons taken from the armory
std::string squadProblem(const SquadDesign& s);              // "" if it can be recruited
const char* infWeaponName(int w, Faction f);                 // Kar 98k / Mosin, MG 34 / DP-27, PzB 39 / PTRD

const char* currencyName(Faction f);
const char* factionName(Faction f);
