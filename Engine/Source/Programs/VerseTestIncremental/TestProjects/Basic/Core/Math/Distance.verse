# Copyright Epic Games, Inc. All Rights Reserved.
# Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

# This file is in the folder Math, so its definitions are in the submodule /incremental.test/Core/Math.

Length<public>(P:point)<reads>:float =
    Sqrt(P.X * P.X + P.Y * P.Y)

Distance<public>(A:point, B:point)<reads>:float =
    Length(point{X := B.X - A.X, Y := B.Y - A.Y})
