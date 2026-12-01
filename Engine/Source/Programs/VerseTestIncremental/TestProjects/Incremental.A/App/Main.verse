# Copyright Epic Games, Inc. All Rights Reserved.

using { /incremental.test/A/Lib }

counter<public> := class:
    var Count<public>:int = 0

    Add<public>(X:int):void =
        set Count += Twice(X)

Total<public>(X:int):int = Adjusted(Twice(X)) + Base

Label<public>(X:int):string = Describe(Total(X))
