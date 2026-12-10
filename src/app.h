// Application state shared by input, drawing and UI.
#pragma once
#include "cmd.h"
#include "game.h"
#include "render.h"

struct Versus;

enum Screen { SCR_MENU, SCR_GAME };

// UI scale: follows the window size (1.0 at 1600x900); every pixel size in the UI goes through ui()
extern float g_ui;
inline float ui(float px) { return px * g_ui; }
struct ImFont;
extern ImFont* g_fontTitle; // the UI font at twice the size, for titles
// placement condition for a window: ImGuiCond_Always the first time the window is placed at the current UI scale
// (so it is laid out again after the scale changed, even if it was closed then), otherwise FirstUseEver
int uiCond(const char* window);

struct App {
    Screen screen = SCR_MENU;
    Game g;
    Camera cam;
    int speed = 1;          // 0 pause, 1,2,4
    float realTime = 0;

    // tools
    BType tool = B_NONE;    // building to place (B_NONE = select)
    bool bulldoze = false;
    bool clearMode = false; // empty belts (their items go back to the HQ warehouse)
    int buildDir = 0;
    int selB = -1;          // selected building
    bool rallyMode = false;

    // mouse
    float mx = 0, my = 0;
    V2 hover{0, 0};
    int hx = -1, hy = -1;   // hovered tile
    bool lmbDown = false;
    bool boxSel = false;
    float boxX0 = 0, boxY0 = 0;
    int lastBeltX = -1, lastBeltY = -1;
    bool panning = false, orbiting = false;
    // graphics options (saved in iron_arsenal.cfg)
    int shadows = 2;        // 0 off, 1 soft blobs, 2 real-time (projected from the sun)
    bool scenery = true;    // farms and woods outside the map
    bool showOptions = false;
    // order feedback: markers that pop up where units were sent, right-drag to set the facing
    struct Marker { float x, y, ang, t; int kind; }; // kind 0 move, 1 take cover, 2 dig in
    std::vector<Marker> markers;
    bool rmbDown = false, rDrag = false;
    float rStartX = 0, rStartY = 0, rSx = 0, rSy = 0; // ground and screen point where the right button went down
    float panX = 0, panY = 0;
    float grabX = 0, grabY = 0; // ground point held while middle-dragging
    float lastRClickT = -10, lastRClickX = 0, lastRClickY = 0; // double right-click = sprint there
    // direct control (E): the unit this player drives with WASD and aims with the mouse; -1 none
    int dcUnit = -1;
    Cmd dcSent;            // the last control state sent (a new one goes out when it changes)
    float dcSendT = 0;
    bool dcPending = false; // asked for it, the order hasn't landed yet

    // windows
    bool showLogistics = false, showLabour = false, showArmory = false, showDesign = false;
    bool showIntel = true, showHelp = false, showStats = false;
    int designSel = 0;
    int bureauMode = 0;           // Design Bureau: 0 vehicles, 1 infantry squads
    int squadSel = 0;
    // 3D design preview, drawn after ImGui over the rectangle the design bureau reserves
    bool pvOn = false;
    float pvX = 0, pvY = 0, pvW = 0, pvH = 0, pvSpin = 0.6f, pvZoom = 1;
    bool pvXray = true;
    int pvSelPart = -1;
    Design pvDesign;
    bool restartConfirm = false;

    // versus (versus.cpp): the link to the other player's computer; null in single player
    Versus* vs = nullptr;
    bool showLobby = false, showResearch = false, leaveConfirm = false;
    // the Design Bureau edits drafts in a versus game: the designs the simulation uses change when the
    // orders that carry them come round (see syncDrafts)
    std::vector<Design> draftDesigns;
    std::vector<SquadDesign> draftSquads;
    bool drafting = false;        // the drafts are swapped into the game while the UI is drawn
    int limitEditB = -1, limitEdit = 0; // the stock limit slider being dragged (shown until the order lands)
    int dragTileX = -1, dragTileY = -1; // last tile bulldozed / emptied in this drag (one order per tile)

    App() { cam.persp = true; }
    void startGame(Faction f, unsigned seed = 0); // seed 0: a new random battlefield
    void startVersus(Faction f0, unsigned seed, int me); // both computers: the same faction for side 0 and seed
    void cmd(Cmd c);              // an order from this computer's player (see cmd.h)
    void deleteDesign(int i);     // from the Design Bureau
    void deleteSquad(int i);
    void lookHome();              // the camera on the player's own factory, the front ahead
};

void drawWorld(App& a, Batch& b);
// --gallery: loose figures drawn on the map (a line-up of every soldier pose)
struct PoseDemo {
    float x, y, facing;
    int faction, pose, weapon;
    float phase;
};
extern std::vector<PoseDemo> g_poseDemo;
void loadOptions(App& a);
void saveOptions(const App& a);
// send the selected units to (px, py): infantry clicked next to cover takes cover there (unless plain);
// faced = right-dragged, ang = the heading to take on arrival
void issueOrder(App& a, float px, float py, bool faced, float ang, bool plain, bool run = false);
void orderDigSelected(App& a);
void orderCoverSelected(App& a);
// Gates of Hell style orders for the selected units (stance, fire mode, ammunition, stop) and direct control
void orderSelected(App& a, int cmdType, int value);
void toggleDirect(App& a);   // take direct control of the (first) selected unit, or let go
void drawWorldOverlay(App& a);   // ImGui background-list text & bars
void drawUI(App& a);
void researchWindow(App& a);      // versus (versus.cpp)
void lobbyWindow(App& a);         // host or join a versus game (versus.cpp)
void versusFrame(App& a, float dt); // versus: the network and the simulation's ticks (versus.cpp)
void versusOverlay(App& a);       // versus: waiting, connection lost, the end of the game (versus.cpp)
void beginDrafts(App& a);         // versus: the bureau's drafts in place for the UI
void endDrafts(App& a);           // ... and the orders for what changed
void drawMenu(App& a);
Color factionColor(Faction f, bool infantry);
void designWindow(App& a);  // the Design Bureau (designer.cpp)
void squadEditor(App& a);   // its infantry page (squads.cpp)
// palette items of the Design Bureau: every one can be dragged onto the drawings
enum DesignItemCat { IC_PART, IC_ENGINE, IC_GUN, IC_TURRET, IC_ROOF, IC_WHEEL, IC_TRACK, IC_SUSP, IC_ROLLER, IC_ARMOUR, IC_CARRIAGE };
// drop item (cat, id) at (u, v) metres in a view (0 side, 1 front, 2 top; -1 = clicked in the palette, no place).
// false and why if it is refused (the design is then unchanged)
bool designerDrop(Design& d, const Tech& t, Faction f, int view, int cat, int id, float u, float v, std::string& msg);
// what the Design Bureau shows, for the automatic tests: its handles on screen, the selected plate, a refused edit
struct DesignerProbe { int kind, body, prof, idx; bool mirror; int view; float x, y; };
extern std::vector<DesignerProbe> g_designerProbe;
extern std::string g_designerMsg;
extern int g_designerSel[3];
extern float g_designerTabs[4][2]; // centres of the Selected / Vehicle / Stats / Armour tabs (for the tests)
// mouse input made up by the automatic tests (fed to ImGui after the real input)
struct FakeMouse { bool on = false; float x = 0, y = 0; bool down[3] = {false, false, false}; float wheel = 0; };
extern FakeMouse g_fakeMouse;
void drawDesignPreview3D(App& a, Batch& b, const Design& d, float x, float y, float w, float h, float spin);
