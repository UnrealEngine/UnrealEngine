# Copyright Epic Games, Inc. All Rights Reserved.

# <versecmd-test>
# [expect]
# stdout_matches = ["^Hello, World!\\nHello, Verse!\\nHello, block!$"]
# </versecmd-test>

Greet(Name:string)<suspends>:void =
    Print("Hello, {Name}!")

# After the first statement, a definition is a local of the statements; a block scopes its locals to the block.
Greet("World")
Target := "Verse"
Greet(Target)
block:
    Other := "block"
    Greet(Other)
