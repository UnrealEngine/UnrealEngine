# Copyright Epic Games, Inc. All Rights Reserved.

using { /incremental.test/Core }

player<public> := class:
    Name<public>:string = "Player"
    var Position<public>:point = point{}


MovePlayer<public>(Player:player, Delta:point):void =
    set Player.Position = Add(Player.Position, Delta)
