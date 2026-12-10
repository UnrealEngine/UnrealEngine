# Copyright Epic Games, Inc. All Rights Reserved.
# Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

MaxScore<public>:int = 100

ClampScore<public>(Score:int):int =
    Clamp(Score, 0, MaxScore)

# Succeeds if Score is high enough to win.
IsWinner<public>(Score:int)<decides><transacts>:void =
    Score >= MaxScore
