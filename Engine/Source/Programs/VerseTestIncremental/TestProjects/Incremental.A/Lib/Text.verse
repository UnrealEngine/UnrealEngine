# Copyright Epic Games, Inc. All Rights Reserved.

# Reads definitions of the other file in the same module, and of the submodule Util.

Describe<public>(X:int):string =
    if (X > Base):
        "big"
    else:
        "small"

Adjusted<public>(X:int):int = Util.Shift(X)
