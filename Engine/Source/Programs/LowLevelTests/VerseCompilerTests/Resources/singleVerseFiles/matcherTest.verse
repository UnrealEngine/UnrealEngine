# Copyright Epic Games, Inc. All Rights Reserved.

BaseModule<public> := module:

    base_class := class:

        Value: float

    derived_class_1 := class(base_class):
        DerivedValue: float

    derived_class_2 := class(base_class):
        Value_2: int
        DerivedValue: float

