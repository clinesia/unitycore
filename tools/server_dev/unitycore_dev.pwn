#include <open.mp>
#include <unitycore_pairing>

#define DIALOG_UNITYCORE_PAIR 27001

new testVehicles[3];

main() {}

// Owner acceptance command for this isolated development gamemode only.
public OnPlayerCommandText(playerid, cmdtext[])
{
    if (strcmp(cmdtext, "/ucpair", true) != 0)
        return 0;
    if (UC_BeginPair(playerid))
    {
        if (!ShowPlayerDialog(playerid, DIALOG_UNITYCORE_PAIR, DIALOG_STYLE_PASSWORD,
            "UnityCore development pairing", "Enter the code from UnityCoreDevLink.",
            "Pair", "Cancel"))
            UC_FinishPair(playerid, false, "");
    }
    return 1;
}

public OnDialogResponse(playerid, dialogid, response, listitem, inputtext[])
{
    if (dialogid != DIALOG_UNITYCORE_PAIR)
        return 0;
    new bool:paired = UC_FinishPair(playerid, response == 1, inputtext);
    if (response)
        SendClientMessage(playerid, -1, paired ? "UnityCore session paired." : "UnityCore pairing rejected.");
    return 1;
}

public OnGameModeInit()
{
    SetGameModeText("UnityCore loopback development");
    AddPlayerClass(7, 2495.0, -1667.0, 13.3, 0.0);
    for (new i = 0; i < sizeof(testVehicles); i++)
    {
        testVehicles[i] = CreateVehicle(560, 2489.0 + 4.0 * i, -1658.0, 13.2, 180.0, 1, 1, 60);
        printf("unitycore_dev vehicle=%d model=560", testVehicles[i]);
    }
    return 1;
}

public OnGameModeExit()
{
    print("unitycore_dev shutdown");
    return 1;
}

public OnIncomingConnection(playerid, ip_address[], port)
{
    printf("unitycore_dev incoming player=%d address=%s port=%d", playerid, ip_address, port);
    return 1;
}

public OnPlayerConnect(playerid)
{
    new version[32];
    GetPlayerVersion(playerid, version, sizeof(version));
    printf("unitycore_dev connect player=%d version=%s", playerid, version);
    return 1;
}

public OnPlayerDisconnect(playerid, reason)
{
    printf("unitycore_dev disconnect player=%d reason=%d", playerid, reason);
    return 1;
}

public OnPlayerSpawn(playerid)
{
    printf("unitycore_dev spawn player=%d", playerid);
    return 1;
}

public OnPlayerStateChange(playerid, PLAYER_STATE:newstate, PLAYER_STATE:oldstate)
{
    if (newstate == PLAYER_STATE_DRIVER || newstate == PLAYER_STATE_PASSENGER ||
        oldstate == PLAYER_STATE_DRIVER || oldstate == PLAYER_STATE_PASSENGER)
    {
        printf("unitycore_dev vehicle_state player=%d vehicle=%d from=%d to=%d",
            playerid, GetPlayerVehicleID(playerid), _:oldstate, _:newstate);
    }
    return 1;
}

public OnVehicleStreamIn(vehicleid, forplayerid)
{
    printf("unitycore_dev vehicle_in vehicle=%d viewer=%d", vehicleid, forplayerid);
    return 1;
}

public OnVehicleStreamOut(vehicleid, forplayerid)
{
    printf("unitycore_dev vehicle_out vehicle=%d viewer=%d", vehicleid, forplayerid);
    return 1;
}

public OnPlayerStreamIn(playerid, forplayerid)
{
    printf("unitycore_dev player_in player=%d viewer=%d", playerid, forplayerid);
    return 1;
}

public OnPlayerStreamOut(playerid, forplayerid)
{
    printf("unitycore_dev player_out player=%d viewer=%d", playerid, forplayerid);
    return 1;
}
