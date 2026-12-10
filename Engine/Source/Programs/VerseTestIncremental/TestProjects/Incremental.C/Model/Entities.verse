# Copyright Epic Games, Inc. All Rights Reserved.
# Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using { /incremental.test/C/Foundation }

named<public> := interface:
    GetName<public>()<computes>:string

entity<public> := class<abstract>(named):
    Name<protected>:string = "entity"
    var Health<public>:int = 100

    GetName<override>()<computes>:string = Name

    # A named parameter with a default.
    TakeDamage<public>(Amount:int, ?Critical:logic = false)<transacts>:void =
        Multiplier := if (Critical?) then 2 else 1
        set Health = Max(Health - Amount * Multiplier, 0)

monster<public> := class<final>(entity):
    Level<public>:int = 1

    Power<public>()<computes>:int = Level.Squared()

MakeMonster<constructor><public>(InLevel:int) := monster:
    Level := InLevel
