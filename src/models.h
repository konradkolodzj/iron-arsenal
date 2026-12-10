// 3D models built from shaded, textured meshes: vehicles, guns, soldiers and the train.
#pragma once
#include "game.h"
#include "render.h"

// how a model is tinted this frame
struct ModelFx {
    float hit = 0;    // 0..1 flash toward white when hit
    float burnt = 0;  // 0..1 charred (wrecks)
    float recoil = 0; // 0..1 gun recoil (1 = just fired)
    float alpha = 1;  // see-through (designer x-ray view)
};

enum SoldierPose { SP_STAND, SP_WALK, SP_AIM, SP_KNEEL, SP_PRONE, SP_SEATED, SP_LOADER, SP_DEAD, SP_DIG, SP_RUN, SP_CROUCH, SP_CROUCHWALK, SP_CRAWL };

// tanks, half-tracks and armoured cars (L.kind), positioned on the ground at (x,y)
void drawVehicleModel(Iso& iso, const Look& L, float x, float y, float facing, float turret, float trackPhase, const ModelFx& fx);
// towed / emplaced anti-tank gun with its crew
void drawATGunModel(Iso& iso, const Look& L, float x, float y, float facing, float turret, int crew, const ModelFx& fx);
// tow truck (Opel Blitz / ZiS-5 style)
void drawTruckModel(Iso& iso, float x, float y, float facing, int faction, float wheelPhase, const ModelFx& fx);
// one soldier; weapon is a WeaponId (W_NONE, W_RIFLE, W_MG, W_ATRIFLE). phase: the walk cycle (radians), or for
// SP_DEAD which way he lies (0, 1, 2)
void drawSoldier(Iso& iso, float x, float y, float z, float facing, int faction, int pose, float phase, int weapon, float hit = 0);
// soldier.cpp: the man himself (drawSoldier adds the model tint)
void drawHuman(Iso& iso, float x, float y, float z, float facing, int faction, int pose, float phase, int weapon, float hit, float alpha);
// tank locomotive and its wagons on the rail at x = 1
void drawTrainModel(Iso& iso, const Train& t);
// length of the gun barrel for a tier (tiles), for muzzle flashes
float gunLength(int tier);
