# Copyright Epic Games, Inc. All Rights Reserved.

# <versecmd-test>
# [expect]
# stdout_matches = ["^hello\\nhello$"]
# </versecmd-test>

# A definition nested in a statement is a local of the statements, visible to the statements after it.
Identity(S:string):string = S

Print(Identity(Msg := "hello"))
Print(Msg)
