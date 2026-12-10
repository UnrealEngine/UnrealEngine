# Copyright Epic Games, Inc. All Rights Reserved.
# Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using { /incremental.test/B/Core }

# An interface and a class that implements it.
valued<public> := interface:
    Value<public>()<computes>:int

item<public> := class(valued):
    Name<public>:string = "item"
    Price<public>:int = 0
    Tint<public>:color = color.Red

    Value<override>()<computes>:int = Price
