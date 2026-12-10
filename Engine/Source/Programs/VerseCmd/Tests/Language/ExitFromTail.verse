# Copyright Epic Games, Inc. All Rights Reserved.
# Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

# <versecmd-test>
# [expect]
# exit = 7
# stdout_matches = ["^before exit$"]
# </versecmd-test>

Print("before exit")
Exit(7)
