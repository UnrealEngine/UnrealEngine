# Copyright Epic Games, Inc. All Rights Reserved.
# Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using { /Verse.org/Native }

# This isn't really transactional, but that lie seems fine for this specific use case
DebugPrint<public><native>(String:string)<converges><predicts>:void

DebugToString<public>(Value:any)<reads>:string=ToDiagnostic(Value).String

# Like Err, but with only the converges effect.
DebugUnreachable<public><native>()<converges>:false

@doc("Test helper C++ form of CanCallerAccessEpicInternal")
TestCanCallerAccessEpicInternalFromNative<public><native>()<computes>:logic

@doc("Returns the current verse call stack as an array of frames, innermost first")
DebugStackTrace<public><native>()<computes>:[]string

@doc("Verifies that PrintScriptCallstack() includes the VerseVM callstack.")
TestPrintScriptCallstack<public><native>()<computes>:logic

@doc("Verifies that the callstack captured for the most recent Verse runtime error is valid.")
TestRuntimeErrorHasValidCallstack<public><native>()<computes><decides>:void

@doc("Verifies that the callstack captured for the most recent computation-limit timeout is valid.")
TestComputationLimitHasValidCallstack<public><native>()<computes><decides>:void

# Converts any value to a comparable value using some implementation-defined comparison behavior.
ToComparable<public><native>(Any:any)<computes>:comparable

MakeNull<public><native>(t:type)<converges>:t
MakeNullFunction<public><native>():any

# Returns an unbound logic variable of type `t`. Code that needs its value waits until a unification binds it, which is
# how a test reaches the VerseVM's lenient execution: the code the compiler accepts otherwise almost never waits. The
# BPVM has no logic variables.
verse_vm_only {
MakePlaceholder<public><native>(t:type)<converges><predicts>:t
}

TestForEachSubobject<public><native>(Value:any, Callback(Subobject:any):void):void

ToUtf8CodeUnit<public><native>(Char:char)<computes>:int
ToUnicodeCodePoint<public><native>(Char:char32)<computes>:int

ToChar<public><native>(Utf8CodeUnit:int)<computes>:char
ToChar32<public><native>(UnicodeCodePoint:int)<computes>:char32

ToInteger<public><native>(Value:string)<computes>:int

IsAutoRTFMEnabled<public><native>()<transacts><decides>:void
IsAutoRTFMRetryEnabled<public><native>()<transacts><decides>:void

RunGCFull<public><native>()<suspends>:void

NextTick<public><native>()<suspends>:void

IsUObject<public><native>(Value:any)<transacts><decides>:void

GetCVarUObjectProbability<public><native>()<transacts>:float

TestConvergesConstructorFunction<public><native>(X:int)<converges><reads>:int