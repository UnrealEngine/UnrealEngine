# Copyright Epic Games, Inc. All Rights Reserved.
# Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

test_external_parametric_type<public>(t:type, u:type) := class:
    Method<public>(X:t):u=U
    U<public>:u

test_external_parametric_type2<public>(t:type) := class:
    T<public>:test_external_parametric_type(t,int)

test_external_parametric_type3<public>(t:type) := []?t

test_external_parametric_type4<public>(t:type) := interface:
    Method<public>(:comparable)<transacts><decides>:t

test_external_parametric_type5<public>(t:subtype(comparable)) := class(test_external_parametric_type4(t)):
    Property<public>:t
    Method<override>(Arg:comparable)<computes><decides>:t = Property = Arg

test_external_parametric_type6<public>(t:type) := class:
    var Data<private>:?t = false
    Get<public>()<reads><decides>:t = Data?
    Set<public>(Arg:t)<transacts>:void = set Data = option{Arg}
