# Copyright Epic Games, Inc. All Rights Reserved.
# Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using { /Verse.org/Native }

sqrt<native>(x:float):float

@import_as("/*.ESolarisTestEnum")
SolarisTestEnum<native> := enum:
    Stanislaw
    Lem
    Kris
    Kelvin
    #Snaut := 61
    Gibarian

SolarisTestEnum_vni<native> := enum:
    Stanislaw
    Lem
    Kris
    Kelvin
    #Snaut := 61
    Gibarian

# Not used in any member types
solaris_unused_enum<native> := enum:
    Foo
    Bar
    Baz

ModuleTestFunc<native>(test:SolarisTestEnum):int

ModuleTestFunc_vni<native>(test:SolarisTestEnum_vni):int

native_unit_test_lib := module:
    
    swap_out_test_value<native><public>(new_value:int):int
    
    
    is_the_answer<native><public>(value:int):logic
    
    
    test_function_no_return<native><public>() : void
    
    
    always_true<native><public>() : logic
    
    
    always_false<native><public>() : logic

   
    enum_test<native><public>(value:SolarisTestEnum) : SolarisTestEnum
    
    
    class_instance_test<native><public>(o:test_inheritance_object) : test_inheritance_object
   
    
    get_test_inst<native><public>() : test_inheritance_object
    
    
    set_actor_float<native><public>(inst:test_inheritance_object, float_val:float) : void

    
    get_int_array<native><public>()<transacts> : []int

    
    set_int_array<native><public>(Array:[]int) : void

    
    pass_and_return_option<native><public>(maybeInt:?int) : ?int

    
    pass_and_return_classof<native><public>(c:subtype(script_unit_test_lib)) : subtype(script_unit_test_lib)
    pass_and_return_castable_classof<native><public>(c:castable_subtype(script_unit_test_lib)) : castable_subtype(script_unit_test_lib)
    pass_and_return_castable_concrete_classof<native><public>(c:castable_concrete_subtype(script_unit_test_lib)) : castable_concrete_subtype(script_unit_test_lib)

    
    divide<native><public>(lhs:int, rhs:int)<transacts><decides> : int

    
    fail_if_negative<native><public>(i:int)<transacts><decides> : void

    
    get_outer_or_fail<native><public>(Object:?test_inheritance_object)<transacts><decides> : test_inheritance_object
    
    
    call_interface_func1<native><public>(interfaceObject:test_interface, x:int)<transacts> : int
    
    
    call_interface_func2<native><public>(interfaceObject:test_sub_interface, x:float) : float
    
    
    upcast_interface<native><public>(interfaceObject:test_sub_interface)<transacts><decides>:test_interface
    
    
    test_struct<native><public>(s:my_compound_struct):my_struct

    
    TestMapNative<native><public>(M:[string]string):[string]string

    # Coroutine that "sleeps" while GC runs (for GC testing)
    SleepDuringGC<native><public>()<suspends>:void

native_unit_test_lib_vni := module:
    
    swap_out_test_value<native><public>(new_value:int):int
    
    
    is_the_answer<native><public>(value:int):logic
    
    
    test_function_no_return<native><public>() : void
    
    
    always_true<native><public>() : logic
    
    
    always_false<native><public>() : logic

   
    enum_test<native><public>(value:SolarisTestEnum_vni) : SolarisTestEnum_vni
    
    
    class_instance_test<native><public>(o:test_inheritance_object_vni) : test_inheritance_object_vni
   
    
    get_test_inst<native><public>() : test_inheritance_object_vni
    
    
    set_actor_float<native><public>(inst:test_inheritance_object_vni, float_val:float) : void

    
    get_int_array<native><public>()<transacts> : []int

    
    set_int_array<native><public>(Array:[]int) : void

    
    pass_and_return_option<native><public>(maybeInt:?int) : ?int

    
    pass_and_return_classof<native><public>(c:subtype(script_unit_test_lib_vni)) : subtype(script_unit_test_lib_vni)
    pass_and_return_castable_classof<native><public>(c:castable_subtype(script_unit_test_lib_vni)) : castable_subtype(script_unit_test_lib_vni)
    pass_and_return_castable_concrete_classof<native><public>(c:castable_concrete_subtype(script_unit_test_lib_vni)) : castable_concrete_subtype(script_unit_test_lib_vni)

    
    divide<native><public>(lhs:int, rhs:int)<transacts><decides> : int

    
    fail_if_negative<native><public>(i:int)<transacts><decides> : void

    
    get_outer_or_fail<native><public>(Object:?test_inheritance_object_vni)<transacts><decides> : test_inheritance_object_vni
    
    
    call_interface_func1<native><public>(interfaceObject:test_interface_vni, x:int)<transacts> : int
    
    
    call_interface_func2<native><public>(interfaceObject:test_sub_interface_vni, x:float) : float
    
    
    upcast_interface<native><public>(interfaceObject:test_sub_interface_vni)<transacts><decides>:test_interface_vni
    
    
    test_struct<native><public>(s:my_compound_struct):my_struct

    
    TestMapNative<native><public>(M:[string]string):[string]string

    # Coroutine that "sleeps" while GC runs (for GC testing)
    SleepDuringGC<native><public>()<suspends>:void
