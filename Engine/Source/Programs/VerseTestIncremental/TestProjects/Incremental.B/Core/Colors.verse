# Copyright Epic Games, Inc. All Rights Reserved.
# Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

color<public> := enum:
    Red
    Green
    Blue

ColorName<public>(C:color)<computes>:string =
    case (C):
        color.Red => "red"
        color.Green => "green"
        color.Blue => "blue"
