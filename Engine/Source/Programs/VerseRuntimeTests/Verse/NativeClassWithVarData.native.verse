# Copyright Epic Games, Inc. All Rights Reserved.
# Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

native_class_with_var_data<public><native> := class:
    var Property<public><native>:int

NativeClassWithVarData := module:
    Test<native_callable>(Arg1:native_class_with_var_data, Arg2:int):int =
        Result := Arg1.Property
        set Arg1.Property = Arg2
        Result

native_class_with_initialized_var_data<public><native> := class:
    var BaseProperty<public><native>:int = 42

native_derived_class_with_initialized_var_data<public><native> := class(native_class_with_initialized_var_data):
    var DerivedProperty<public><native>:int = 4711

# An interface with a data member used by a native class

interface_with_var_data := interface:
    var InterfaceValue: int = 11

native_class_with_interface_with_var_data<native> := class(interface_with_var_data):
    var ClassValue: int = 20

    GetInterfaceValue<native>():int
    SetInterfaceValue<native>(X:int):void

native_class_with_interface_with_var_data_subclass<native> := class(native_class_with_interface_with_var_data):
    var InterfaceValue<override>:int = 3

native_class_with_interface_with_var_data_override<native> := class(interface_with_var_data):
    var InterfaceValue<override> : int = 10
    var ClassValue: int = 20

    GetInterfaceValue<native>():int
    SetInterfaceValue<native>(X:int):void

native_class_with_interface_with_var_data_native_override<native> := class(interface_with_var_data):
    var InterfaceValue<override><native> : int = 9
    var ClassValue<native>: int = 20

    GetInterfaceValue<native>():int
    SetInterfaceValue<native>(X:int):void

interface_with_array := interface:
    InterfaceValue: []int

# TODO(SOL-9825): restore under VerseVM when fixed.
verse_vm_todo{
native_class_with_interface_with_array_native_override_with_tuple<native> := class(interface_with_array):
    InterfaceValue<override><native> : tuple(int, int) = (1,2)

    GetInterfaceValue<native>(Index:int):int
} #verse_vm_todo

native_base_class<native> := class:
    BaseValue<native>:int

native_sub_class<native> := class(native_base_class):
    SubValue<native>:int

interface_with_base := interface:
    Class : native_base_class

class_with_interface_overriding_with_sub<native> := class(interface_with_base):
    Class<override><native>:native_sub_class = native_sub_class{BaseValue := 1, SubValue := 2}


NativeClassWithInterfaceWithVarData := module:
    TestClass<native_callable>(Arg1:native_class_with_interface_with_var_data, Arg2:int):int =
        Result := Arg1.InterfaceValue
        set Arg1.InterfaceValue = Arg2
        Result

    TestClass<native_callable>(Arg1:native_class_with_interface_with_var_data_override, Arg2:int):int =
        Result := Arg1.InterfaceValue
        set Arg1.InterfaceValue = Arg2
        Result

    TestClass<native_callable>(Arg1:native_class_with_interface_with_var_data_native_override, Arg2:int):int =
        Result := Arg1.InterfaceValue
        set Arg1.InterfaceValue = Arg2
        Result

    # TODO(SOL-9825): restore under VerseVM when fixed.
    verse_vm_todo{
    TestClass<native_callable>(Arg1:native_class_with_interface_with_array_native_override_with_tuple, Arg2:int):int =
        if (Arg2 = 0):
          Arg1.InterfaceValue(0)
        else if (Arg2 = 1):
          Arg1.InterfaceValue(1)
        else:
          -1
    } #verse_vm_todo

    GetClassBaseValue<native_callable>(Arg1:class_with_interface_overriding_with_sub):int =
        Arg1.Class.BaseValue

    GetClassSubValue<native_callable>(Arg1:class_with_interface_overriding_with_sub):int =
        Arg1.Class.SubValue

    GetInterfaceBaseValue<native_callable>(Arg1:class_with_interface_overriding_with_sub):int =
        HackGetInterfaceBaseValue(Arg1)

    HackGetInterfaceBaseValue(Arg1:interface_with_base):int =
        Arg1.Class.BaseValue

    # Don't know how to type cast this to an interface in the C++ code.
    TestInterface<native_callable>(Arg1:native_class_with_interface_with_var_data, Arg2:int):int =
        TestHack(Arg1, Arg2)

    TestInterface<native_callable>(Arg1:native_class_with_interface_with_var_data_override, Arg2:int):int =
        TestHack(Arg1, Arg2)

    TestInterface<native_callable>(Arg1:native_class_with_interface_with_var_data_native_override, Arg2:int):int =
        TestHack(Arg1, Arg2)

    TestHack(Arg1:interface_with_var_data, Arg2:int):int =
        Result := Arg1.InterfaceValue
        set Arg1.InterfaceValue = Arg2
        Result

    # TODO(SOL-9825): restore under VerseVM when fixed.
    verse_vm_todo{
    TestInterface<native_callable>(Arg1:native_class_with_interface_with_array_native_override_with_tuple, Arg2:int):int =
        TestIndex(Arg1, Arg2)
    } #verse_vm_todo

    TestIndex(Arg1:interface_with_array, Arg2:int):int =
        if (V := Arg1.InterfaceValue[Arg2]):
          V
        else:
          -2
