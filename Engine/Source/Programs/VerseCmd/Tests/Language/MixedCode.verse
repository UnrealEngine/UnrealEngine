# Copyright Epic Games, Inc. All Rights Reserved.

# <versecmd-test>
# [expect]
# stdout_matches = ["^6$"]
# </versecmd-test>

X:int = 2
Double(N:int):int = N * 2

Print("{Double(X) + X}")
