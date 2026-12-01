# Copyright Epic Games, Inc. All Rights Reserved.

# A struct, an abstract class with subclasses and overrides.

vec2<public> := struct<computes>:
    X<public>:float = 0.0
    Y<public>:float = 0.0

shape<public> := class<abstract>:
    Origin<public>:vec2 = vec2{}

    Area<public>()<computes>:float

    Describe<public>()<computes>:string = "shape"

circle<public> := class(shape):
    Radius<public>:float = 1.0

    Area<override>()<computes>:float = 3.14159 * Radius * Radius

    Describe<override>()<computes>:string = "circle"

rectangle<public> := class(shape):
    Width<public>:float = 1.0
    Height<public>:float = 1.0

    Area<override>()<computes>:float = Geometry.RectangleArea(Width, Height)
