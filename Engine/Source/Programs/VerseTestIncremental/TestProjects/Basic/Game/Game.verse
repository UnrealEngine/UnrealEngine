# Copyright Epic Games, Inc. All Rights Reserved.
# Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using { /incremental.test/Core }

player<public> := class:
    Name<public>:string = "Player"
    var Position<public>:point = point{}


MovePlayer<public>(Player:player, Delta:point):void =
    set Player.Position = Add(Player.Position, Delta)
