# Copyright Epic Games, Inc. All Rights Reserved.
# Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

SuspendsLoop := module:
    class1 := class:
        var Property1:int = 0
    F<native_callable>(Arg:int)<suspends>:int =
        var I:class1 = class1{}
        loop:
            if (I.Property1 >= Arg):
                break
            # Suspend, allowing the calling C++ to invoke the garbage collector.
            CoroUtils.WaitTicks(1)
            # Allocate a bunch of objects to make sure `I`'s memory isn't
            # incorrectly used.
            for (J := 1..10) do class1{}
            set I = class1:
                Property1 := I.Property1 + 1
        I.Property1

    G<native_callable>()<suspends>:void =
        defer:
            spawn{CoroUtils.WaitTicks(1)}
        CoroUtils.WaitTicks(1)

