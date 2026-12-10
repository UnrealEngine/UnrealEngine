# Copyright Epic Games, Inc. All Rights Reserved.
# Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

# <versecmd-test>
# [expect]
# stdout_matches = ["^hello\\nhello$"]
# </versecmd-test>

# A definition nested in a statement is a local of the statements, visible to the statements after it.
Identity(S:string):string = S

Print(Identity(Msg := "hello"))
Print(Msg)
