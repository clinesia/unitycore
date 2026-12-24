#include <open.mp>
#include <unitycore_pairing>

#define REQUEST_FILE "pairing-test-request.txt"
new viewer, control, car, wrongCar;
new departedViewer;
main() {}

public OnGameModeInit()
{
    car = CreateVehicle(560, 2489.0, -1658.0, 13.2, 0.0, 1, 1, -1);
    wrongCar = CreateVehicle(411, 2493.0, -1658.0, 13.2, 0.0, 1, 1, -1);
    viewer = NPC_Create("PairingViewer");
    control = NPC_Create("StockControl");
    NPC_Spawn(viewer);
    NPC_Spawn(control);
    NPC_SetWeapon(viewer, WEAPON_AK47);
    SetTimer("PairingTestTick", 100, true);
    printf("pairing_test ready viewer=%d control=%d vehicle=%d", viewer, control, car);
}

forward PairingTestTick();
public PairingTestTick()
{
    if (!fexist(REQUEST_FILE))
        return;
    new File:file = fopen(REQUEST_FILE, io_read);
    if (!file)
        return;
    new request[40];
    fread(file, request);
    fclose(file);
    fremove(REQUEST_FILE);

    switch (request[0])
    {
        case 'P':
        {
            strdel(request, 0, 1);
            new bool:began = UC_BeginPair(viewer);
            new bool:paired = UC_FinishPair(viewer, true, request);
            printf("pairing_test pair begin=%d accept=%d", began, paired);
        }
        case 'A':
        {
            new bool:stockAssigned = UC_AssignVehicle(control, car, "variant_a");
            new bool:unknown = UC_AssignVehicle(viewer, car, "missing");
            new bool:kind = UC_AssignVehicle(viewer, car, "weapon_a");
            new bool:model = UC_AssignVehicle(viewer, wrongCar, "variant_a");
            new bool:vehicle = UC_AssignVehicle(viewer, car, "variant_a");
            new bool:weapon = UC_AssignHeldWeapon(viewer, viewer, "weapon_a");
            printf("pairing_test assign stock=%d unknown=%d kind=%d model=%d vehicle=%d weapon=%d armed=%d",
                stockAssigned, unknown, kind, model, vehicle, weapon, GetPlayerWeapon(viewer));
        }
        case 'R':
        {
            new bool:vehicle = UC_RemoveVehicle(viewer, car);
            new bool:weapon = UC_RemoveHeldWeapon(viewer, viewer);
            printf("pairing_test remove vehicle=%d weapon=%d", vehicle, weapon);
        }
        case 'W':
        {
            NPC_SetWeapon(viewer, WEAPON_AK47);
            print("pairing_test equipped");
        }
        case 'V':
        {
            printf("pairing_test respawn requested=%d", SetVehicleToRespawn(car));
        }
        case 'D':
        {
            new oldCar = car;
            DestroyVehicle(car);
            car = CreateVehicle(560, 2489.0, -1658.0, 13.2, 0.0, 1, 1, -1);
            NPC_SetWeapon(viewer, WEAPON_FIST);
            printf("pairing_test destroy old=%d new=%d", oldCar, car);
        }
        case 'C':
        {
            departedViewer = viewer;
            NPC_Destroy(viewer);
            SetTimer("ReconnectViewer", 400, false);
        }
        case 'S':
        {
            printf("pairing_test status paired=%d control=%d", UC_IsPaired(viewer), UC_IsPaired(control));
        }
        case 'X':
        {
            SendRconCommand("exit");
        }
    }
}

public OnVehicleSpawn(vehicleid)
{
    if (vehicleid == car)
        printf("pairing_test respawned vehicle=%d", vehicleid);
    return 1;
}

forward ReconnectViewer();
public ReconnectViewer()
{
    viewer = NPC_Create("ReplacementViewer");
    NPC_Spawn(viewer);
    printf("pairing_test reconnect old=%d new=%d paired=%d", departedViewer, viewer, UC_IsPaired(viewer));
}
