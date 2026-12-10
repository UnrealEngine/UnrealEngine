# Copyright Epic Games, Inc. All Rights Reserved.
# Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using { /incremental.test/B/Core }
using { /incremental.test/B/Items }

# A tuple, overloads called from another package, and failable calls.
Summary<public>(Inv:inventory)<transacts>:tuple(int, string) =
    (Inv.TotalValue(), ColorName(color.Green))

Room<public>()<transacts>:float =
    Shapes := array{circle{Radius := 2.0}, rectangle{Width := 3.0, Height := 4.0}}
    var Total:float = 0.0
    for (S : Shapes):
        set Total += S.Area()
    Total

HasSword<public>(Inv:inventory)<decides><transacts>:void =
    Inv.Find["sword"]
