# Copyright Epic Games, Inc. All Rights Reserved.
# Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

# <versecmd-test>
# [expect]
# stdout_matches = ["^6$"]
# </versecmd-test>

X:int = 2
Double(N:int):int = N * 2

Print("{Double(X) + X}")
