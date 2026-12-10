# Copyright Epic Games, Inc. All Rights Reserved.
# Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using { /Verse.org/Native }

@doc("Implemented by classes whose instances have limited lifetimes.")
@cpp_name("verse::disposable")
disposable<native><public> := interface:

    @doc("Cleans up this object.")
    Dispose<public>():void
