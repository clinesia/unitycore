#if defined _unitycore_pairing_included
    #endinput
#endif
#define _unitycore_pairing_included

native bool:UC_BeginPair(playerid);
native bool:UC_FinishPair(playerid, bool:accepted, const code[]);
native bool:UC_IsPaired(playerid);

native bool:UC_AssignVehicle(viewerid, vehicleid, const assetId[]);
native bool:UC_RemoveVehicle(viewerid, vehicleid);
native bool:UC_AssignHeldWeapon(viewerid, subjectid, const assetId[]);
native bool:UC_RemoveHeldWeapon(viewerid, subjectid);
