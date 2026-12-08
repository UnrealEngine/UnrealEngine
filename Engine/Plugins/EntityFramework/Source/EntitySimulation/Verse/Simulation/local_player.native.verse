# Copyright Epic Games, Inc. All Rights Reserved.

using { /Verse.org/Native }

@doc("Succeeds on the machine `Player` plays on: the machine that has this player's view and reads this player's inputs.\n{
     }  * On a client it succeeds for the players of that client and fails for every other player.\n{
     }  * On a dedicated server it fails for every player.\n{
     }  * In a game with no network, and for the host of a listen server, it succeeds on that one machine.\n{
     }\n{
     }Use it in code that runs on every machine (the `Internal` lifetime methods of a `component`) to do on one {
     }machine what only the player's own machine can do: read the view each frame, show something to that player alone.")
(Player:player).IsLocal<native><epic_internal>()<reads><decides>:void
