// World state and simulation.
#pragma once
#include <cmath>
#include <deque>
#include <random>
#include <string>
#include <vector>

#include "defs.h"

// map width: 112 in single player; a versus map is wider, with a factory at each end (Game::init sets it)
extern int MAP_W;
constexpr int MAP_W_SP = 112;
constexpr int MAP_W_VS = 160;
constexpr int MAP_H = 52;
constexpr int RAIL_X = 0;        // rail occupies columns 0..1
constexpr int FRONT_X = 48;      // x >= FRONT_X is the battlefield (side 1 of a versus game: mirrored, see Game::sideX)
constexpr int HQ_X = 43, HQ_Y = 24;
constexpr float BELT_SPEED = 2.0f;   // tiles / s
constexpr float BELT_SPACING = 0.25f;
constexpr int MACHINE_OUT_CAP = 10;
constexpr int PLATFORM_CAP = 200;

extern const int DX[4];
extern const int DY[4];

struct Cmd;

struct BeltItem {
    Item item;
    float pos; // 0..1 along the belt direction
};

struct Building {
    bool alive = true;
    BType type = B_NONE;
    int owner = 0;        // the side it belongs to (always 0 in single player)
    int x = 0, y = 0, w = 1, h = 1;
    int dir = 0;
    float hp = 1;
    // machines
    int recipe = -1;
    int design = -1;
    ItemCounts in{};
    ItemCounts out{};
    float progress = 0;
    bool working = false;
    float prodEff = 0.6f; // HOI4-style production efficiency, grows with experience
    int limit = 0;        // pause while the HQ warehouse holds >= limit of the product (0 = never)
    std::string status;
    int rr = 0;
    // assembly hall: bill of materials of the selected design (refreshed every tick)
    ItemCounts need{};
    float buildTime = 30;
    int moneyCost = 0;
    bool designValid = false;
    // platform
    Item filter = I_NONE;
    // belt: two lanes like Factorio, [0] on the left and [1] on the right of the travel direction;
    // each sorted front (highest pos) first
    std::vector<BeltItem> lane[2];
    int beltCount() const { return (int)(lane[0].size() + lane[1].size()); }
    // inserter
    Item held = I_NONE;
    float armT = 0; // 0..1 swing progress
    bool armBusy = false;
};

enum UKind { UK_INF, UK_VEHICLE, UK_ATGUN };

// one man of an infantry squad (visual: the squad is simulated as a whole, its men spread out around it)
struct Soldier {
    float x = 0, y = 0, facing = 0, phase = 0;
    bool moving = false;
    bool fixed = false;          // has a spot of his own (foxhole or cover) instead of a place in the formation
    float fx = 0, fy = 0;
    bool hole = false;           // ...that spot is his foxhole
    bool cover = false;          // ...behind this cover object
    float cx = 0, cy = 0, cstr = 0;
    int weapon = 0;              // squads from the bureau: what he carries (W_RIFLE, W_MG, W_ATRIFLE); 0 = the old fixed squads
    bool slot = false;           // ...and his own place in the formation drawn there
    float sx = 0, sy = 0;
};
// squad orders (Unit::order)
enum { ORD_NONE, ORD_DIG, ORD_COVER, ORD_PRONE };
// a foxhole dug by a soldier; stays on the map
struct Foxhole { float x, y, depth; int owner; };
// something a soldier can take cover behind (inside = he lies in it: crater, foxhole)
struct CoverObj { float x, y, str, r; bool inside; };
// a dead soldier left on the field (fades after a while); a shell burst throws him (z, v: in the air)
struct Fallen {
    float x, y, facing, t;
    int faction, weapon;
    int lie = 0; // how he lies: on his back, face down, on his side
    float z = 0, vx = 0, vy = 0, vz = 0, spin = 0;
};
// Gates of Hell style unit settings (players' orders)
enum Stance { ST_AUTO, ST_STAND, ST_CROUCH, ST_PRONE };
enum FireMode { FM_FREE, FM_RETURN, FM_HOLD }; // fire at will, return fire, hold fire
enum AmmoSel { AM_AUTO, AM_AP, AM_HE };        // guns: pick the shell by target, or always this one
// how a man of a squad holds himself right now (Game::manPosture)
enum Posture { PO_STAND, PO_CROUCH, PO_PRONE, PO_DUG };

// battlefield props (visual only): ruined houses, barbed wire, anti-tank obstacles
struct Ruin { float x, y, w, h; int seed; };
struct WirePost { float x, y; bool gap; };
struct Hedgehog { float x, y, ang; };

// decor codes (Game::decor): 0 none, 1 crater, 2 bush, 3 scorch, 4 tree, 5 pine,
// 6 rock, 7 shattered tree, 9 ruin, 10 hedgerow, 12 road
enum { DC_ROCK = 6, DC_STUMP = 7, DC_RUIN = 9, DC_HEDGE = 10, DC_ROAD = 12 };

struct Unit {
    int id = 0;
    bool alive = true;
    int team = 0; // the side: 0 = player, 1 = enemy (single player: the computer's waves; versus: the other player)
    UKind kind = UK_INF;
    std::string name;
    float x = 0, y = 0;
    float facing = 0, turret = 0;
    float hp = 1, maxHp = 1;
    int men = 0, maxMen = 0;
    float armorF = 0, armorS = 0;
    float speed = 0.5f;
    float turnRate = 2.0f;
    float traverse = 2.0f;
    bool casemate = false;
    bool hasTurret = false;
    WeaponId w1 = W_NONE, w2 = W_NONE, w3 = W_NONE; // w3: a squad's third kind of weapon
    float rl1 = 0, rl2 = 0, rl3 = 0;
    bool designed = false;     // a squad from the bureau: every man fires his own weapon
    float size = 1;
    int target = -1;      // unit id
    int targetB = -1;     // building index
    float scanT = 0;
    bool hasMove = false;
    float mx = 0, my = 0;
    bool hasPost = false;   // where an idle defender stands guard (it may step out a little to engage)
    float postX = 0, postY = 0;
    bool selected = false;
    bool towed = false;
    bool moving = false;
    int chassis = 0;
    DKind dk = DK_TANK;
    int gunTier = 0;
    int turretType = TU_NONE;
    int enemyType = -1;
    int wave = 0;
    float flash = 0;
    float lastFired = -100; // game time of the last shot (reveals concealed units)
    float bob = 0;
    ArmorSet arm;          // vehicles / gun shields
    Look look;             // 3D model description
    float trackPhase = 0;  // distance driven (animates tracks and wheels)
    // crew and modules inside (War Thunder-style damage): what a penetrating shell can hit
    std::vector<VPart> parts;
    HullShape shape;       // hull geometry (m) for where shells enter
    bool hasShape = false;
    int crewTotal = 0, crewAlive = 0;
    bool immobile = false; // engine / transmission / driver out
    int wheels = 0;        // road wheels per side (designed tanks)
    int wheelsLost[2] = {0, 0};
    bool trackOut = false; // too many road wheels shot off: immobilised
    float moveAcc = 0.55f; // hit chance kept while moving
    bool gunOut = false;   // nobody left to fire the main gun
    bool twinMG = false;   // coaxial + bow MG (or two placed MGs manned)
    int mgParts = 0;       // machine guns placed in the bureau (they need a living crewman beside them)
    bool wheeled = false;  // runs on tyres: a shot-off tyre slows it, losing most of a side's wheels stops it
    float burnT = 0;       // on fire
    float stunT = 0;       // crew reshuffling after a casualty
    float reloadK = 1, accK = 1, scanK = 1;
    float cover = 0;       // AT guns: share of the crew behind the shield
    int cargo = 0;         // infantry riding inside, dismount at the rally point
    std::vector<Soldier> troops; // infantry: the men, each walking to his place in the formation
    int order = ORD_NONE;  // infantry: dig in / take cover / prone where it stands
    int stance = ST_AUTO;  // infantry: stand / crouch / prone (auto: the men decide)
    int fireMode = FM_FREE;
    int ammo = AM_AUTO;    // guns: AP or HE
    bool running = false;  // infantry sprinting to its move order: faster, but it doesn't stop to shoot
    float shotAtT = -100;  // game time it was last shot at (return fire, the men duck)
    // direct control (a player steers it: WASD, aims and fires with the mouse)
    bool dc = false;
    float dcMx = 0, dcMy = 0;  // infantry: the way to walk (map, length 0..1); vehicles: x throttle -1..1, y steer -1..1
    float dcAx = 0, dcAy = 0;  // the aim point on the map
    int dcFire = 0;            // bit 1: main weapon trigger held, bit 2: machine gun trigger held
    bool dcSprint = false;
    float dig = 0;         // foxholes dug, 0..1
    bool hasFace = false;  // turn to faceAng on arrival (right-drag)
    float faceAng = 0;
};

struct Tracer { float x0, y0, x1, y1, t, big; float z0 = 0.45f, z1 = 0.2f; };
// purely visual: smoke, dust, steam
struct Puff {
    float x, y, z, vx, vy, vz;
    float t, life, size, grow;
    Color col;
};
// knocked-out vehicles stay on the field and burn for a while
struct Wreck {
    Look look;
    float x, y, facing, turret;
    float t = 0;
};
struct Boom { float x, y, t, size; };
// an HE shell burst (visual): flash, fireball, the blast ring on the ground
struct Blast { float x, y, t, cal; };
// earth and stones thrown up by a burst (visual)
struct Debris { float x, y, z, vx, vy, vz, t, life, size; Color col; };
// a fresh shell hole (visual)
struct Crater { float x, y, r, t; };
struct FloatText { float x, y, t; std::string text; Color col; };
struct Message { std::string text; float t; Color col; };

struct Train {
    int state = 0;     // 0 none, 1 dispatched (off-map), 2 arriving, 3 unloading, 4 leaving
    float timer = 0;
    float y = -20;     // y of locomotive front
    float dist = 0;    // distance travelled (wheel animation)
    float speed = 0;   // tiles / s
    std::vector<std::pair<Item, int>> wagons;
    float unloadAcc = 0;
    float stuckT = 0;
};

constexpr float WAVE_FIRST = 420;    // seconds until the first attack
constexpr float WAVE_INTERVAL = 330; // between attacks (waves can overlap)

struct Front {                       // a wave that has been launched
    int number = 0;
    std::vector<std::pair<float, int>> queue; // spawn delay, enemy type
    float clock = 0;
};

struct WaveState {
    int number = 1;             // the NEXT wave to arrive
    float timer = WAVE_FIRST;   // seconds until it attacks
    std::vector<int> intel;     // its EnemyTypes
    std::vector<Front> fronts;  // waves still fighting
    bool active() const { return !fronts.empty(); }
};

enum Speed { SPD_PAUSE = 0, SPD_1 = 1, SPD_2 = 2, SPD_4 = 4 };

// versus games: technology is researched with money (in single player it comes with the waves beaten)
enum ResearchId { RS_HALFTRACK, RS_GUN2, RS_MEDIUM, RS_GUN3, RS_GUN4, RS_HEAVY, RS_GUN5, RS_COUNT };
struct ResearchDef {
    const char* name;  // English (N_), "%s" = the gun's name in the side's own army
    int gunTier;       // the gun it brings (0 none)
    int cost;
    float time;        // seconds
    int needs;         // research that must be finished first (-1 none)
};
extern const ResearchDef RESEARCH[RS_COUNT];
void applyResearch(Tech& t, int r);
std::string researchName(int r, Faction f); // in the player's language, with the side's own gun name
constexpr float GRANT_FIRST = 420, GRANT_INTERVAL = 330; // versus: when the ministry sends money (the waves' timing)

// One player's war effort: the factory's money and stock, the designs, the trains. Single player: side 0 is
// the player, side 1 the computer's waves (only its faction is used). Versus: one side per player.
struct Side {
    Faction faction = F_GERMANY;
    int money = 2500;
    float moneyAcc = 0;
    int workers = 12;
    int trucks = 0;
    int trucksUsed = 0;
    Tech tech;
    ItemCounts stock{};        // HQ armory
    ItemCounts produced{};     // statistics
    int vehiclesBuilt = 0;
    std::vector<Design> designs;
    std::vector<SquadDesign> squads; // infantry squads designed in the bureau (recruited in the armory)
    Train train;
    std::vector<std::pair<Item, int>> trainOrder; // what to order (item, wagons)
    bool trainRepeat = false;
    float trainRetry = 0;
    bool trainWarned = false;
    float rallyX = 52.5f, rallyY = 26.5f;
    // versus
    int research = -1;         // the research under way (ResearchId), -1 none
    float researchLeft = 0;    // its seconds to go
    unsigned researched = 0;   // a bit per ResearchId finished
    int grants = 0;            // ministry allocations received so far (the state funding grows with each)
    std::deque<Message> log;   // what this side's player is told
};

struct Game {
    std::mt19937 rng{1234};

    float time = 0;
    bool versus = false;  // two players on one map; the two computers run the same simulation step by step
    int me = 0;           // the side this computer's player commands. The simulation never reads it (or the two copies would differ)
    Side sd[2];
    Side& my() { return sd[me]; }
    const Side& my() const { return sd[me]; }
    Side& foe() { return sd[1 - me]; }
    const Side& foe() const { return sd[1 - me]; }

    std::vector<Building> buildings;
    std::vector<int> grid;     // building index per tile or -1
    std::vector<Unit> units;
    int nextUnitId = 1;

    WaveState wave;
    bool gameOver = false;
    int winner = -1;           // versus: the side that took the other's HQ
    bool paused = false;       // versus: a player paused the game (both simulations wait)
    bool victory = false;
    bool victoryShown = false;
    int wavesSurvived = 0;

    std::vector<Tracer> tracers;
    std::vector<Boom> booms;
    std::vector<Blast> blasts;
    std::vector<Debris> debris;
    std::vector<Crater> craters;
    std::vector<FloatText> ftexts;
    std::vector<uint8_t> decor; // per-tile ground decoration
    std::vector<Puff> puffs;
    std::vector<Wreck> wrecks;
    std::vector<Fallen> fallen;
    std::vector<Ruin> ruins;
    std::vector<WirePost> wire;
    std::vector<Hedgehog> hedgehogs;
    std::vector<Foxhole> foxholes;
    std::vector<CoverObj> coverStatic; // rocks, ruin walls, hedges, trees, craters on the battlefield
    // the battlefield is generated from this seed: a new one every game
    unsigned mapSeed = 1;
    std::string mapReport; // what the scouts say about it
    // the dirt road that winds across the battlefield from the east (centre line, tiles)
    float roadC = MAP_H * 0.5f, roadA1 = 5.5f, roadF1 = 0.071f, roadP1 = 0.6f, roadA2 = 2.5f, roadF2 = 0.19f, roadP2 = 2.0f;
    float roadY(float x) const { return roadC + roadA1 * std::sin(x * roadF1 + roadP1) + roadA2 * std::sin(x * roadF2 + roadP2); }
    std::vector<std::vector<std::pair<float, float>>> lanes; // farm tracks off the road (polylines, tiles)
    std::minstd_rand vrng{777}; // visuals only, keeps the simulation RNG untouched
    void emitPuff(float x, float y, float z, float size, float life, Color c, float vz = 0.35f, float spread = 0.15f);
    void updateVisuals(float dt);

    // ---- setup
    void init(Faction f, unsigned seed = 0); // seed 0: a random battlefield
    // a versus game: side 0 plays faction f0 (the other side the other faction), both computers pass the same seed
    void initVersus(Faction f0, unsigned seed);
    // versus: side 1's half of the map is side 0's turned half way round its centre, so both players get the same ground.
    // These turn a point (or a tile rectangle, or a direction) between side s's own view and the map; each is its own inverse.
    float sideX(int s, float x) const { return s == 0 ? x : MAP_W - x; }
    float sideY(int s, float y) const { return s == 0 ? y : MAP_H - y; }
    int sideTX(int s, int x, int w = 1) const { return s == 0 ? x : MAP_W - x - w; }
    int sideTY(int s, int y, int h = 1) const { return s == 0 ? y : MAP_H - y - h; }
    static int sideDir(int s, int d) { return s == 0 ? d : (d + 2) % 4; }
    float sideFacing(int s) const { return s == 0 ? 0.0f : PI_F; } // towards the enemy
    // ---- queries
    bool inMap(int x, int y) const { return x >= 0 && y >= 0 && x < MAP_W && y < MAP_H; }
    int at(int x, int y) const { return inMap(x, y) ? grid[y * MAP_W + x] : -1; }
    Building* bAt(int x, int y) { int i = at(x, y); return i >= 0 ? &buildings[i] : nullptr; }
    int workersNeeded(int s = 0) const;
    float workEff(int s = 0) const;
    int incomePerMin(int s = 0) const;
    int upkeepPerMin(int s = 0) const;
    int menCount(int s = 0) const;
    Unit* unitById(int id);
    int unitIndex(int id) const; // -1 if gone
    int hqIndex(int s) const;    // -1 if it has fallen
    // ---- building
    bool canPlace(BType t, int x, int y, int dir, std::string* why = nullptr, int s = 0) const;
    int place(BType t, int x, int y, int dir, bool free = false, int s = 0);
    void demolish(int idx, bool refund);
    void notify(int s, const std::string& text, Color c = Color(1, 1, 1)); // tell side s's player
    // ---- factory
    bool accepts(const Building& b, Item it) const;
    void insertItem(Building& b, Item it);
    bool beltCanEnter(const Building& belt, int lane, float pos) const;
    void beltInsert(Building& belt, int lane, Item it, float pos);
    int beltFreeLane(const Building& belt, float pos); // the emptier lane with room at pos, -1 if none
    bool beltFeeds(int x, int y, int intoDir) const;   // a belt at (x,y) pointing in direction intoDir
    // lane -1: either lane (machine output); otherwise the lane the item is on now
    bool pushToTile(int tx, int ty, Item it, int fromDir, int srcIdx, int lane = -1);
    int clearBelt(int idx);      // items go back to the HQ warehouse; returns how many
    int clearBeltLine(int idx);  // the belt and every belt connected to it
    int clearAllBelts();
    void updateFactory(float dt);
    void updateMachine(int idx, float dt, float eff);
    void updateBelt(int idx, float dt);
    void updateInserter(int idx, float dt);
    void outputMachine(int idx);
    // ---- trains & economy
    int trainOrderCost(int s = 0) const;
    bool orderTrain(bool quiet = false, int s = 0);
    void updateTrain(int s, float dt);
    void updateEconomy(int s, float dt);
    void updateResearch(int s, float dt);
    bool startResearch(int s, int r);
    // ---- recruitment
    bool recruit(int what, int s = 0); // squad design `what` (at the start: 0 rifle squad, 1 MG team, 2 AT rifle team)
    bool buyTruck(int s = 0);
    bool deleteDesign(int s, int idx); // assembly halls that built it stop, the others keep theirs
    // ---- waves & battle
    void planWave();
    void updateWaves(float dt);
    void spawnEnemy(int type, int waveNum = 0);
    int enemiesLeft() const;
    Unit& spawnPlayerInfantry(int what, int s = 0);
    Unit& spawnSquad(const SquadDesign& sd, int s = 0);  // a squad as designed: each man with his weapon at his place
    void refreshSquadWeapons(Unit& u);         // w1..w3 from what the men carry
    float infScale(const Unit& u, WeaponId w) const; // how much of a full squad's fire this weapon puts out
    void spawnVehicle(const Design& d, float x, float y, int s = 0);
    void updateBattle(float dt);
    void fire(Unit& u, WeaponId w, Unit* tgt, int bIdx);
    void damageUnit(Unit& t, const Unit& src, WeaponId w, bool he = false);
    void killUnit(Unit& t, const std::string& why);
    // HE: the shell bursts at (x, y). Every man near it may die outright (by distance, calibre and how he lies)
    void heBlast(float x, float y, WeaponId w, Unit& src, int skipId = -1); // skipId: a vehicle hit square on (its armour decides)
    void hitBuilding(Unit& u, WeaponId w, int bIdx);
    void muzzle(const Unit& u, WeaponId w, float& mx, float& my, float& mz) const;
    void heEffect(float x, float y, float cal); // the explosion itself (visual)
    void killMan(Unit& t, int i, float bx = -1, float by = -1, float power = 0); // man i of squad t falls (thrown from a burst at bx, by)
    int manPosture(const Unit& u, int i) const;
    bool fireHE(const Unit& u, const Unit* tgt, WeaponId w) const; // which shell a gun loads for this target
    void updateDirect(Unit& u, float dt);      // a unit under direct control
    void fireAt(Unit& u, WeaponId w, float ax, float ay); // direct control: a shot at a point on the map
    void updateTroops(float dt);
    void genBattlefield(int genW); // over columns 0..genW-1 (a versus game: one half, then turned round)
    void buildCover();             // coverStatic from the props on the battlefield
    // ---- infantry orders (Call to Arms style)
    void gatherCover(std::vector<CoverObj>& out) const;  // static cover + wrecks + foxholes
    void clearOrder(Unit& u);
    bool orderDig(int ui);                                // dig foxholes where the squad stands
    int orderCover(const std::vector<int>& uis, float px, float py, float radius); // men placed in cover (units of one side)
    bool takeCover(int ui);                               // cover near the squad, or go prone
    float protection(const Unit& t, float sx, float sy) const; // 0..1: share of shots stopped by cover
    bool hidden(const Unit& o) const;                     // concealed: spotted only at about half range
    static void slotOffset(const Unit& u, int i, float& lx, float& ly); // a man's place in the formation
    // destinations for a group order: line abreast across `facing`, each unit as wide as it needs
    void formation(const std::vector<int>& sel, float px, float py, float facing, std::vector<std::pair<float, float>>& out) const;
    bool splitSquad(int unitIndex);          // half the men form a new squad beside it
    bool mergeSquads(std::vector<int> idx);  // selected rifle squads become one (up to 10 men)
    void crewCasualty(Unit& t, int partIdx);
    void refreshCrew(Unit& t);
    void onWaveCleared(int n);
    void updateGrants();     // versus: the ministry's money and the growing state funding
    // ---- players' orders (cmd.cpp)
    void exec(const Cmd& c);
    void moveOrder(int s, const std::vector<int>& units, float px, float py, bool faced, float ang, bool plain);
    float moveFacing(const std::vector<int>& sel, float px, float py, bool faced, float ang) const;
    // ---- top-level
    void update(float dt);
};

float frand(std::mt19937& r, float a, float b);
int defaultLimit(Item out);
std::string fmtTime(float s);
