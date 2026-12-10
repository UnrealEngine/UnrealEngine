# Copyright Epic Games, Inc. All Rights Reserved.
# Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using { /Verse.org/Native }

@doc("Implemented by classes whose instances can become invalid at runtime.")
@cpp_name("verse::invalidatable")
invalidatable<native><public> := interface(disposable):

    @doc("Succeeds if this object is still valid.")
    IsValid<public>()<transacts><decides>:void
