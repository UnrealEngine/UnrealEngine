# Copyright Epic Games, Inc. All Rights Reserved.
# Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

# <versecmd-test>
# [expect]
# stdout_matches = ["^2 3 0 0\\n12 18 1 1\\n14 21 1 1\\nawaited$"]
# </versecmd-test>

# A script may use reactive programming: live variables, `when`, `upon`, `batch` and `await`.
Run()<suspends>:void =
    var X:int = 1
    var Doubled:int = 0
    set live Doubled = X * 2
    var live Tripled:int = X * 3
    var Fired:int = 0
    when(X > 5):
        set Fired += 1
    var Once:int = 0
    upon(X > 5):
        set Once += 1
    Print("{Doubled} {Tripled} {Fired} {Once}")

    set X = 6
    Print("{Doubled} {Tripled} {Fired} {Once}")

    # Only the batch's final state is observed, and there the guards still hold, so nothing fires again.
    batch:
        set X = 0
        set X = 7
    Print("{Doubled} {Tripled} {Fired} {Once}")

    await{X > 6}
    Print("awaited")

Run()
