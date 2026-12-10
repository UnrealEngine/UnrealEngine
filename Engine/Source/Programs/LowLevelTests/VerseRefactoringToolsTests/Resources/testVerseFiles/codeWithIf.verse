# Copyright Epic Games, Inc. All Rights Reserved.
# Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

MatcherPredicateModule<public> := module:

    

    failable_1()<decides><transacts>:int=
        1

    failable_2()<decides><transacts>:float=
        failable_3[] + 2.0

    failable_3()<decides><transacts>:float=
        3.0



    UseBases():float =
        if (failable_3[]) {}
        if (failable_2[]) {}
        return 3.0
