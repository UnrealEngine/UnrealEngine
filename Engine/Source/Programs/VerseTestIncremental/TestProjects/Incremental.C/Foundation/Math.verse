# Copyright Epic Games, Inc. All Rights Reserved.
# Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

# A module declared inline in a file.

Geometry<public> := module:
    Unit<public>:float = 1.0

    Hypotenuse<public>(A:float, B:float)<reads>:float = Sqrt(A * A + B * B)

# Qualified names.
Identity<public>(X:(/Verse.org/Verse:)int)<computes>:(/Verse.org/Verse:)int = X
