# Copyright Epic Games, Inc. All Rights Reserved.
# Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

# Reads definitions of the other file in the same module, and of the submodule Util.

Describe<public>(X:int):string =
    if (X > Base):
        "big"
    else:
        "small"

Adjusted<public>(X:int):int = Util.Shift(X)
