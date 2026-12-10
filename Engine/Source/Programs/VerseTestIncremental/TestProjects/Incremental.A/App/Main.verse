# Copyright Epic Games, Inc. All Rights Reserved.
# Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using { /incremental.test/A/Lib }

counter<public> := class:
    var Count<public>:int = 0

    Add<public>(X:int):void =
        set Count += Twice(X)

Total<public>(X:int):int = Adjusted(Twice(X)) + Base

Label<public>(X:int):string = Describe(Total(X))
