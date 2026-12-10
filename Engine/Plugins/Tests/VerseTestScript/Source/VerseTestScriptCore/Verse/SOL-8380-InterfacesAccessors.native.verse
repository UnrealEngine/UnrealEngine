# Copyright Epic Games, Inc. All Rights Reserved.
# Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

SOL8380_class_only_accessors<public><native> := class():
    var Value<public><getter(GetValue)><setter(SetValue)>:int = external{}
    GetValue<private>(:accessor)<transacts>:int = { GetValueNative() }
    SetValue<private>(:accessor, NewValue:int)<transacts>:void = { SetValueNative(NewValue) }
    GetValueNative<private><native>()<transacts>:int
    SetValueNative<private><native>(NewValue:int)<transacts>:void

SOL8380_interface<public> := interface<unique>:
    var Value<public> : int = 423

SOL8380_class_direct_accessors<public><native> := class(SOL8380_interface):
    var Value<override><getter(GetValue)><setter(SetValue)>:int = external{}
    GetValue<private>(:accessor)<transacts>:int = { GetValueNative() }
    SetValue<private>(:accessor, NewValue:int)<transacts>:void = { SetValueNative(NewValue) }
    GetValueNative<private><native>()<transacts>:int
    SetValueNative<private><native>(NewValue:int)<transacts>:void

SOL8380_class_direct<public><native> := class(SOL8380_interface):

SOL8380_class_indirect_accessors<public><native> := class(SOL8380_class_direct):
    var Value<override><getter(GetValue)><setter(SetValue)>:int = external{}
    GetValue<private>(:accessor)<transacts>:int = { GetValueNative() }
    SetValue<private>(:accessor, NewValue:int)<transacts>:void = { SetValueNative(NewValue) }
    GetValueNative<private><native>()<transacts>:int
    SetValueNative<private><native>(NewValue:int)<transacts>:void


