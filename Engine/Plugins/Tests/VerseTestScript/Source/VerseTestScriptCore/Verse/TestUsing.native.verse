# Copyright Epic Games, Inc. All Rights Reserved.
# Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
using { /Verse.org/Native }

Using<public> := module:
    A<public> := module:
        class1<public> := class:
            # Ensure attributes result in `using` in a nested scope that
            # supports `using`.
            @available{MinUploadedAtFNVersion := 3700}
            Data<public>:int = 1
    B<public> := module:
        class1<public> := class:
            Data<public>:float = 2.0
    C<public> := module:
        using {A}
        class2<public> := class(class1) {}
    D<public> := module:
        using {B}
        class2<public> := class(class1) {}
