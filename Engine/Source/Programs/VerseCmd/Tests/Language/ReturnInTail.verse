# Copyright Epic Games, Inc. All Rights Reserved.
# Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

# <versecmd-test>
# [expect]
# exit = 1
# stdout_matches = ["\\A\\Z"]
# stderr_matches = ["ReturnInTail\\.verse\\(12,5,12,\\d+\\): Verse compiler error V3701"]
# </versecmd-test>

if (Args.Length > 1):
    return
Print("not printed")
