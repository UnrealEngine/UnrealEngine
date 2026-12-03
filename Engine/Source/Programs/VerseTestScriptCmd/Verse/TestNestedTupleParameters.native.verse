# Copyright Epic Games, Inc. All Rights Reserved.

ExternalNestedTupleParameters<public> := module:
    F<public>(A:int, (B:int, C:int), D:int):int =
        A + B + C + D
