# Copyright Epic Games, Inc. All Rights Reserved.
# Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

# <versecmd-test>
# [expect]
# stdout_matches = ["^52$"]
# </versecmd-test>

Offset:int = 42
GetOffset():int = Offset
my_class := class:
    Value:int
    Shifted():int = Value + GetOffset()

Print("{my_class{Value := 10}.Shifted()}")
