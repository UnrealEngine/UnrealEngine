# Copyright Epic Games, Inc. All Rights Reserved.

using { /Verse.org/Native }

@doc("Implemented by classes whose instances can become invalid at runtime.")
@cpp_name("verse::invalidatable")
invalidatable<native><public> := interface(disposable):

    @doc("Succeeds if this object is still valid.")
    IsValid<public>()<transacts><decides>:void
