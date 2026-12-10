# Copyright Epic Games, Inc. All Rights Reserved.
# Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using { /Verse.org/Native }

# Basic VNI tests
BasicVNI<public> := module:

    # A native function that negates its logic argument
    Negate<public><native>(X:logic):logic

    # A native function that computes the NAND of two logic arguments
    Nand<public><native>(X:logic, Y:logic):logic

    # A native function that adds 42 to its integer argument
    Add42<public><native>(X:int):int

    # A native function that adds two integer arguments
    Sum<public><native>(X:int, Y:int):int

    # A native function that adds 42 to its floating point argument
    Add42<public><native>(X:float):float

    # A native function that adds two floating point arguments
    Sum<public><native>(X:float, Y:float):float

    # A native function that prefixes a string with "Hello "
    SayHello<public><native>(S:string):string

    # A native function that concatenates two strings
    Concat<public><native>(S:string, T:string):string

    # A native function that returns the sum of all elements in an array
    ArraySum<public><native>(A:[]int):int

    # A native function that returns the sum of all elements in an array of arrays
    NestedArraySum<public><native>(A:[][]int):int

    # A native function that concatenates two arrays of ints
    ArrayConcat<public><native>(A:[]int, B:[]int):[]int

    # A native function that returns an array made up of the keys and values of a map
    FlattenMapToArray<public><native>(M:[int]int):[]int

    # A native function that returns a map made from two arrays of keys and values
    MakeMapFromArrays<public><native>(Keys:[]int, Values:[]int):[int]int

    # A native coroutine that returns a result without suspending
    SyncSum<public><native>(X:int, Y:int)<suspends>:int

    # A native coroutine that returns a result after suspending
    AsyncSum<public><native>(X:int, Y:int)<suspends>:int

    # A native function to resume AsyncSum
    ResumeSum<public><native>():void

    SuspendWithDeferTransact<public><native>()<suspends>:void

    # A native class
    my_native_class<public><native> := class<internal>:
        MyNativeVal<native>:int
        var MyNativeVar<native>:int
        IncrementMyNativeVar():void = { set MyNativeVar = MyNativeVar + 1 }

    # A native function that takes and returns my_native_class
    ModifyNativeClass<public><native>(C:my_native_class):my_native_class

    # An interface and a class implementing it
    my_native_interface<public><native> := interface<internal>:
        GimmeANumber():int
    my_native_implementation<public><native> := class<internal>(my_native_interface):
        GimmeANumber<native><override>():int

    # Pass back an object that was passed in via an interface parameter
    GimmeBackMyInterface<public><native>(MyInterface:my_native_interface):my_native_interface

    # A native struct
    my_native_struct<public><native> := struct<internal>:
        MyNativeVal<native>:int

    # A native function that returns a my_native_struct with X+4711 as its integer member
    MakeNativeStruct<public><native>(X:int):my_native_struct

    # A native function that returns a my_native_struct with X+4711 as its integer member, but only if X is not 0
    MaybeMakeNativeStruct<public><native>(X:int)<decides>:my_native_struct

    # A native function that unboxes an int from a my_native_struct
    GetIntFromNativeStruct<public><native>(S:my_native_struct):int

    # A native class that boxes a VValue
    my_native_box_class<public><native> := class<internal>:
        MyVValue<native>:any

    # A native struct with an object reference
    my_native_aro_struct<public><native> := struct<internal>:
        MyBox<native>:my_native_box_class

    # An imported struct
    @import_as("/Script/verseRuntimeTests.FMyImportedStruct")
    my_imported_struct<native><public> := struct<concrete>{} # Internal structure is opaque

    # A native function that returns a my_imported_struct with X+4711 as its integer member, but only if X is not 0
    MaybeMakeImportedStruct<public><native>(X:int)<decides>:my_imported_struct

    # A native function that unboxes an int from a my_imported_struct
    GetIntFromImportedStruct<public><native>(S:my_imported_struct):int

    # Multiply a tuple's values by 42 and swap them
    TupleTimes42<public><native>(T:tuple(int,float)):tuple(float,int)

    # Invoke an integer valued script function passed into a native function
    InvokeInt<public><native>(Compute(Arg:int)<computes>:int, Arg:int):int

    # Invoke a <decides> script function passed into a native function and return true if it succeeds
    InvokeDecides<public><native>(Decide(Arg:int)<computes><decides>:void, Arg:int):logic
    InvokeDecidesSimple<public><native>(Decide(Arg:int)<computes><decides>:void, Arg:int):logic

    # Pass back a script function that was passed in
    GimmeBackMyFunction<public><native>(MyFunction(Arg:int)<computes>:int):type{_(:int):int}
