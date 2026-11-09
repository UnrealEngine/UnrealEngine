# Copyright Epic Games, Inc. All Rights Reserved.

# <versecmd-test>
# [expect]
# exit = 1
# stdout_matches = ["\\A\\Z"]
# stderr_matches = ["DefinitionAfterStatement\\.verse\\(11,1,\\d+,\\d+\\): Verse compiler error V3502: Type definitions are not yet implemented outside of a module scope"]
# </versecmd-test>

Print("not printed")
point := struct:
    X:int = 0
