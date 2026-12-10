# Copyright Epic Games, Inc. All Rights Reserved.
# Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

class_with_any<native> := class<unique>:
    var Anything<public><native>:any=false

    SetToInstance<public><native_callable>(Value:class_with_any):void=
        set Anything = Value

    SetToOptionInstance<public><native_callable>(Value:class_with_any):void=
        set Anything = option{(Self,Value)}

    SetToArrayOfInstance<public><native_callable>(Value:class_with_any):void=
        set Anything = array{Self, Value}

    SetToMapFromInstance<public><native_callable>(Value:class_with_any):void=
        set Anything = map{Self=>0, Value=>1}

    SetToMapToInstance<public><native_callable>(Value:class_with_any):void=
        set Anything = map{0=>Self, 1=>Value}

    SetToTupleOfInstance<public><native_callable>(Value:class_with_any):void=
        set Anything = (Self,Value)
    
    SetToAnyNative<public><native>(Value:any):any

    SetToAnyNativeCallable<public><native_callable>(Value:any):any=SetToAnyNative(Value)

    F<public>():class_with_any = return Self

class_with_closure<native> := class:
    Closure:tuple()->class_with_any

GetClassWithClosureHoldingF<native_callable>(C:class_with_any):class_with_closure = class_with_closure{ Closure := C.F }