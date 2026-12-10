# Copyright Epic Games, Inc. All Rights Reserved.
# Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

# <versecmd-test>
# [expect]
# exit = 1
# stdout_matches = ["\\A\\Z"]
# stderr_matches = ["DefinitionAfterStatement\\.verse\\(12,1,\\d+,\\d+\\): Verse compiler error V3502: Type definitions are not yet implemented outside of a module scope"]
# </versecmd-test>

Print("not printed")
point := struct:
    X:int = 0
