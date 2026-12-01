# Copyright Epic Games, Inc. All Rights Reserved.

color<public> := enum:
    Red
    Green
    Blue

ColorName<public>(C:color)<computes>:string =
    case (C):
        color.Red => "red"
        color.Green => "green"
        color.Blue => "blue"
