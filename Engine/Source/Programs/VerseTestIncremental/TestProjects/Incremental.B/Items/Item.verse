# Copyright Epic Games, Inc. All Rights Reserved.

using { /incremental.test/B/Core }

# An interface and a class that implements it.
valued<public> := interface:
    Value<public>()<computes>:int

item<public> := class(valued):
    Name<public>:string = "item"
    Price<public>:int = 0
    Tint<public>:color = color.Red

    Value<override>()<computes>:int = Price
