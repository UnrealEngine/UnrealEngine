# Copyright Epic Games, Inc. All Rights Reserved.
# Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

# A script without statements runs an empty script function.
# <versecmd-test>
# [expect]
# stdout_matches = ["\\A\\Z"]
# </versecmd-test>

Greeting:string = "unused"
Count:int = 3
Twice(X:int):int = X * 2
point := struct:
    X:int = 0
    Y:int = 0
