# Copyright Epic Games, Inc. All Rights Reserved.

using { /Verse.org/Native }

@doc("Implemented by classes whose instances have limited lifetimes.")
disposable<native><public> := interface:

    @doc("Cleans up this object.")
    Dispose<public>():void
