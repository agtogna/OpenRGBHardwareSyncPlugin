#ifndef CONTROLLERZONEMANAGER_H
#define CONTROLLERZONEMANAGER_H

#include "ControllerZone.h"

class ControllerZoneManager
{
public:
    static std::vector<ControllerZone*> GetControllerZones();
    static int DirectModeIndex(RGBControllerInterface*);
    static bool SupportsDirectMode(RGBControllerInterface*);

};

#endif // CONTROLLERZONEMANAGER_H
