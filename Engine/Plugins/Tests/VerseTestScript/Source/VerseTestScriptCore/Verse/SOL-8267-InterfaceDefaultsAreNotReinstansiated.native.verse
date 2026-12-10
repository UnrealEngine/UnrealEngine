# Copyright Epic Games, Inc. All Rights Reserved.
# Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.


test_value<public> := class:
        var X<public>:int = 42

interface_with_default_value<public> := interface:
    var Value<public>:test_value = test_value{}


# No _defun_XXXXX function will be created for this Value since it has accessors
interface_with_accessors<public> := interface:
    var Value<getter(GetValue)><setter(SetValue)><public>:int = external{}

    GetValue<private>(:accessor)<transacts>:int = 42
    SetValue<private>(:accessor, Time:int)<transacts>:void = {}

# Easy as in here we have all information about the interface_with_accessors
no_defun_easy<public> := class(interface_with_accessors):






