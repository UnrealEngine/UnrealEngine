# Copyright Epic Games, Inc. All Rights Reserved.
# Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

function_type := type{f(x:int, y:?int):int}

function_type_no_args := type{f():int}

function_type_no_args_no_return := type{f():void}

function_wrapper<native> := class:
    
    the_function<native>:function_type

    
    call<native_callable>(x:int, y:?int):int=
        return the_function(x, y)

FunctionTestLib := module:

    native_call<native>(f:function_type, x:int, y:?int):int

    native_call_no_args<native>(f:function_type_no_args, x:int, y:?int):int

    native_call_no_args_no_return<native>(f:function_type_no_args_no_return, x:int, y:?int):int

    (ab:tuple(int, int)).native_extension<native>(x:int):int

    interface_type_as_arg<native>(interface_type:type):int
    interface1(t:type) := interface:
        method1(X:t):t
    interface2 := interface:
        method2(X:int):int
    call_with_interface_type_as_arg<native_callable>(X:int):int =
        if (X = 1):
            interface_type_as_arg(interface1(float))
        else if (X = 2):
            interface_type_as_arg(interface1(int))
        else:
            interface_type_as_arg(interface2)

    class_type_as_arg<native>(class_type:type):int
    class1(t:type) := class(interface1(t)):
        method1<override>(X:t):t = X
    class2 := class(interface2):
        method2<override>(X:int):int = 2+X        
    call_with_class_type_as_arg<native_callable>(X:int):int =
        if (X = 1):
            class_type_as_arg(class1(float))
        else if (X = 2):
            class_type_as_arg(class1(int))
        else:
            class_type_as_arg(class2) 

    call<native_callable>(f:function_type, x:int, y:?int):int=
        return f(x, y)


    script_to_native_call<native_callable>(f:function_type, x:int, y:?int):int=
        return native_call(f, x, y)


    wrap<native_callable>(f:function_type):function_wrapper=
        return function_wrapper{the_function:=f}

    
    # Implemented in C++ with flat positional parameters and no named ones, so it needs no
    # bytecode wrapper and runs directly on a VNativeProcedure.
    the_native_function<native>(x:int):int

    the_function<native_callable>(x:int, y:?int):int=
        return x + (y? or 0)

    # Nested, so that loading a function saved by BPVM covers a module whose generated class name is
    # flattened from more than one path segment.
    NestedLib := module:
        the_nested_function<native_callable>(x:int, y:?int):int=
            return x + (y? or 0) + 100
