# Copyright Epic Games, Inc. All Rights Reserved.

BaseModule<public> := module:

    base_class_1 := class:
        Value: float

    base_class_2 := class:
        Value: float

    base_class_3 := class:
        Value: float

    derived_class_1 := class(base_class_1):
        DerivedValue: float

    derived_class_2 := class(base_class_2):
        Value_2: int
        DerivedValue: float


    derived_class_3 := class(base_class_3):
        Value_2: int
        DerivedValue: float
