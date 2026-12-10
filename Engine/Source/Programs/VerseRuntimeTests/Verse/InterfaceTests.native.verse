# Copyright Epic Games, Inc. All Rights Reserved.
# Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using { /Verse.org/Native }

@import_as("/*.VTestInterface")
test_interface<native> := interface:
    
    interfaceFunc1<native_callable>(x:int)<transacts>:int


test_interface_vni<native> := interface:
    
    interfaceFunc1<native_callable>(x:int)<transacts>:int


@import_as("/*.VTestSubInterface")
test_sub_interface<native> := interface(test_interface):
    
    interfaceFunc2<native_callable>(x:float):float


test_sub_interface_vni<native> := interface(test_interface_vni):
    
    interfaceFunc2<native_callable>(x:float):float


test_sub_interface_partial_impl<native> := class<abstract>(test_sub_interface):
    
    a<native>:float=2.0

    interfaceFunc2<override>(x:float):float=
        return x+a


test_sub_interface_partial_impl_vni<native> := class<abstract>(test_sub_interface_vni):
    
    a<native>:float=2.0

    interfaceFunc2<override>(x:float):float=
        return x+a


test_sub_interface_impl<native> := class(test_sub_interface_partial_impl):
    
    b<native>:int=1

    interfaceFunc1<override>(x:int)<transacts>:int=
        return x+b


test_sub_interface_impl_vni<native> := class(test_sub_interface_partial_impl_vni):
    
    b<native>:int=1

    interfaceFunc1<override>(x:int)<transacts>:int=
        return x+b

test_transitive_impl_forward_reference<native> := class(test_forward_reference_interface):
    interfaceFunc1<override>(X:int)<transacts>:int = X

test_forward_reference_interface<native> := interface(test_interface_vni):
