# Copyright Epic Games, Inc. All Rights Reserved.

# <versecmd-test>
# args = ["hello", "world"]
# [expect]
# stdout_matches = ["^argcount=3$"]
# </versecmd-test>

# Args is a parameter of the script's statements, so a prefix function that needs it takes it as an argument.
ArgCount(A:[]string):int = A.Length

Print("argcount={ArgCount(Args)}")
