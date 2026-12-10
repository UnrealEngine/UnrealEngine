# Copyright Epic Games, Inc. All Rights Reserved.
# Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
using { /Verse.org/Tests/VerseTestScriptCmd }

accessors_test<public><native> := class:
    block:
        CoroUtils.LogEvent("{X}") #to test calling a native accessor before its created
    var X<public><getter(GetX)><setter(SetX)>:int = external{}
    GetX<private><native>(:accessor)<transacts>:int
    SetX<private><native>(:accessor, N:int)<transacts>:void
    var XData<private><native>:int = 0

accessors_test_runtime_error<public><native> := class:
    var X<public><getter(GetX)><setter(SetX)>:int = external{}
    GetX<private><native>(:accessor)<transacts>:int
    SetX<private><native>(:accessor, N:int)<transacts>:void
    var XData<private><native>:int = 0