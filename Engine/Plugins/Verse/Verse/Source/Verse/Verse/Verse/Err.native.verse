# Copyright Epic Games, Inc. All Rights Reserved.

using { /Verse.org/Native }

@doc("Halts the Verse runtime with error `Message`.")
Err<public><native>(Message:string)<computes><predicts>:false

@doc("Prints the Verse runtime callstack with warning `Message`.")
Warn<epic_internal><native>(Message:string)<computes><predicts>:void