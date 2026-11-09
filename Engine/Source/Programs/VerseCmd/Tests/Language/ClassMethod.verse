# Copyright Epic Games, Inc. All Rights Reserved.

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
