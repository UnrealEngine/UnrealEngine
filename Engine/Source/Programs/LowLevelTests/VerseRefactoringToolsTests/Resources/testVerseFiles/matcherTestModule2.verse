# Copyright Epic Games, Inc. All Rights Reserved.
# Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

BaseModule2<public> := module:

    base_class := class:

        Value: float

    derived_class_1_2 := class(base_class):
        DerivedValue: float

    derived_class_2_2 := class(base_class):
        Value_2: int
        DerivedValue: float

