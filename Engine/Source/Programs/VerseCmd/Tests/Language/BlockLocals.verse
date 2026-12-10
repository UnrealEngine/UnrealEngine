# Copyright Epic Games, Inc. All Rights Reserved.
# Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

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
