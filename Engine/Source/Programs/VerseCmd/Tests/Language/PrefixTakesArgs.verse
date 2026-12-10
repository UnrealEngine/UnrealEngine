# Copyright Epic Games, Inc. All Rights Reserved.
# Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

# <versecmd-test>
# args = ["hello", "world"]
# [expect]
# stdout_matches = ["^argcount=3$"]
# </versecmd-test>

# Args is a parameter of the script's statements, so a prefix function that needs it takes it as an argument.
ArgCount(A:[]string):int = A.Length

Print("argcount={ArgCount(Args)}")
