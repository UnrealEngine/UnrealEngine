# Copyright Epic Games, Inc. All Rights Reserved.

# Shared value types for the Basic test project.

point<public> := struct<computes>:
    X<public>:float = 0.0
    Y<public>:float = 0.0

Add<public>(A:point, B:point):point =
    point{X := A.X + B.X, Y := A.Y + B.Y}

Scale<public>(A:point, Factor:float):point =
    point{X := A.X * Factor, Y := A.Y * Factor}

# Succeeds if A and B are no further apart than Range.
IsNear<public>(A:point, B:point, Range:float)<decides><transacts>:void =
    Math.Distance(A, B) <= Range
