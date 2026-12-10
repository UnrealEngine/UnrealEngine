# Copyright Epic Games, Inc. All Rights Reserved.
# Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using { /Verse.org/Native }

@doc("Implemented by classes whose instances can be enabled and disabled.")
@cpp_name("verse::enableable")
enableable<native><public> := interface<public>:

    @doc("Enable this object.")
    Enable<public>():void

    @doc("Disable this object.")
    Disable<public>():void

    @doc("Succeeds if the object is enabled, fails if it’s disabled.")
    IsEnabled<public>()<decides><transacts>:void
