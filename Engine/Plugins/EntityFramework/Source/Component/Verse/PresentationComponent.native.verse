# Copyright Epic Games, Inc. All Rights Reserved.
# Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using { /Verse.org/Simulation }
using { /Verse.org/Native }
using { /Verse.org/SceneGraph }
using { /Verse.org/Temporary/EpicGamesRestricted/Network }

presentation_component<native><epic_internal> := class<final_super>(component):

	# Needs to be replicated for splitscreen code to work on clients.
    @replicated("")
    var PresentableTo<private><native>:[]player = array{}


@doc("Assign the players that this entity will be presented to. False = presentable to everyone, array{} = presentable to no one.")
@available{MinUploadedAtFNVersion := 3800}
(Entity:entity).SetPresentableToPlayers<native><public>(Players:?[]player):void

@doc("Get the players that this entity is currently be presented to. False = presentable to everyone, array{} = presentable to no one.")
@available{MinUploadedAtFNVersion := 3800}
(Entity:entity).GetPresentableToPlayers<native><public>()<transacts>:?[]player