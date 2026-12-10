# Copyright Epic Games, Inc. All Rights Reserved.
# Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using { /Verse.org/Native }

@import_as("/*.UVTestInheritanceObject")
test_inheritance_object<native> := class:
    
    var readonly_float_val<native>:float; # This var name is a lie!

    
    var int_var<native>:int;

    
    outer<native>:?test_inheritance_object

test_inheritance_object_vni<native> := class:
    
    var readonly_float_val<native>:float; # This var name is a lie!

    
    var int_var<native>:int;

    
    outer<native>:?test_inheritance_object_vni

#	@todo:  Dependent on SOL-1033
#	UPROPERTY()
#	FVector vec_val;

@import_as("/*.UVModuleTestInheritanceObject")
TestInheritanceObject := module:
    
    get_int_var<native><public>(solActor:test_inheritance_object):int

    
    get_float_val<native><public>(solActor:test_inheritance_object):float


TestInheritanceObject_vni := module:
    
    get_int_var<native><public>(solActor:test_inheritance_object_vni):int

    
    get_float_val<native><public>(solActor:test_inheritance_object_vni):float


@import_as("/*.UVTestInheritanceObjectChild")
test_inheritance_object_child<native> := class(test_inheritance_object):
    
    dummy_var<native>:float

test_inheritance_object_child_vni<native> := class(test_inheritance_object_vni):
    
    dummy_var<native>:float
