# Copyright Epic Games, Inc. All Rights Reserved.
# Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using { /Verse.org/Native }

@import_as("/Script/VerseRuntimeTests.FVerseTestNativeImportAsStruct")
native_import_as_struct<native> := struct:

# A 16-byte aligned imported struct
@import_as("/Script/VerseRuntimeTests.FVerseTestNativeImportAsStruct16")
native_import_as_struct_16<native> := struct:

struct_with_native_import_as_struct := struct:
    Property1:native_import_as_struct
    Property2:int

struct_with_native_import_as_struct_16 := struct:
    Property1:native_import_as_struct_16
    Property2:int

native_struct_with_native_import_as_struct<native> := struct:
    Property1<native>:native_import_as_struct

class_with_native_import_as_struct := class:
    Property1:native_import_as_struct
    Property2:int

native_dummy_class<native> := class:

(InSelf:native_dummy_class).TestExtensionMethod1<native>(DummyParameter:native_dummy_class, Struct16:native_import_as_struct_16)<suspends>:int
(InSelf:native_dummy_class).TestExtensionMethod2<native>(DummyParameter1:native_dummy_class, DummyParameter2:native_dummy_class, Struct16:native_import_as_struct_16)<suspends>:int

@import_as("/*.FNativeStructWithProperties")
native_struct_with_properties<native> := struct<concrete><computes><persistable><uht_comparable>:
    R<public><native>:float = 0.0
    G<public><native>:float = 0.0
    B<public><native>:float = 0.0

@import_as("/*.FVParametricWrapperStruct")
parametric_wrapper_struct<native>(t:type) := struct:
    Value<native>:t

parametric_wrapper_struct_vni<native>(t:type) := struct:
    Value<native>:t

NativeImportAsStruct := module:
    Create<native>(:int)<transacts>:native_import_as_struct

    Create16<native>(:int)<transacts>:native_import_as_struct_16

    CreateTuple(Arg:int):tuple(native_import_as_struct, native_import_as_struct) =
        (Create(Arg), Create(Arg))
    
    CreateOption(Arg:int):?native_import_as_struct =
        option{Create(Arg)}
    
    CreateStruct(Arg:int):struct_with_native_import_as_struct =
        struct_with_native_import_as_struct{Property1:=Create(Arg),Property2:=2}

    CreateStruct16(Arg:int):struct_with_native_import_as_struct_16 =
        struct_with_native_import_as_struct_16{Property1:=Create16(Arg),Property2:=2}

    CreateNativeStruct(Arg:int):native_struct_with_native_import_as_struct =
        native_struct_with_native_import_as_struct{Property1:=Create(Arg)}

    CreateClass(Arg:int):class_with_native_import_as_struct =
        class_with_native_import_as_struct{Property1:=Create(Arg),Property2:=2}

    GetProperty<native>(:native_import_as_struct)<transacts>:int

    GetProperty<native>(:native_import_as_struct_16)<transacts>:int

    GetProperty(X:tuple(native_import_as_struct, native_import_as_struct), :int):int =
         if (GetProperty(X(0)) = GetProperty(X(1))):
            GetProperty(X(0))
        else:
            -1
    
    GetProperty(X:?native_import_as_struct):int =
        if (Property := GetProperty(X?)):
            Property
        else:
            -1

    GetProperty(X:struct_with_native_import_as_struct):int =
        GetProperty(X.Property1) * X.Property2

    GetProperty(X:struct_with_native_import_as_struct_16):int =
        GetProperty(X.Property1) * X.Property2

    GetProperty(X:native_struct_with_native_import_as_struct):int =
        GetProperty(X.Property1)

    GetProperty(X:class_with_native_import_as_struct):int =
        GetProperty(X.Property1) * X.Property2

    Test<native_callable>(Arg:int):int =
        X := Create(Arg)
        GetProperty(X)

    TestTuple<native_callable>(Arg:int):int =
        X := CreateTuple(Arg)
        GetProperty(X, 0)

    TestOption<native_callable>(Arg:int):int =
        X := CreateOption(Arg)
        GetProperty(X)

    TestStruct<native_callable>(Arg:int):int =
        X := CreateStruct(Arg)
        GetProperty(X) + X.Property2

    TestStruct16<native_callable>(Arg:int):int =
        X := CreateStruct16(Arg)
        GetProperty(X)

    TestStruct16Ext<native_callable>(Arg:int)<suspends>:int =
        C := native_dummy_class{}
        S := Create16(Arg)
        C.TestExtensionMethod1(C, S) + C.TestExtensionMethod2(C, C, S)

    TestNativeStruct<native_callable>(Arg:int):int =
        X := CreateNativeStruct(Arg)
        GetProperty(X)

    TestClass<native_callable>(Arg:int):int =
        X := CreateClass(Arg)
        GetProperty(X) + X.Property2

    TestWrapNativeImportAsStruct<native_callable>(Arg:int):parametric_wrapper_struct(native_import_as_struct)=
        parametric_wrapper_struct(native_import_as_struct):
            Value := Create(Arg)

    TestEqualsOperator<native_callable>(X:native_struct_with_properties, Y:native_struct_with_properties):int = 
        if (X = Y):
            1
        else:
            0

    # This fails as expected...
    #TestEqualsOperator(X:native_import_as_struct, Y:native_import_as_struct): int = 
    #    if (X = Y):
    #        0
    #    else:
    #        1

NativeImportAsStruct_vni := module:
    Create<native>(:int)<transacts>:native_import_as_struct

    Create16<native>(:int)<transacts>:native_import_as_struct_16

    CreateTuple(Arg:int):tuple(native_import_as_struct, native_import_as_struct) =
        (Create(Arg), Create(Arg))
    
    CreateOption(Arg:int):?native_import_as_struct =
        option{Create(Arg)}
    
    CreateStruct(Arg:int):struct_with_native_import_as_struct =
        struct_with_native_import_as_struct{Property1:=Create(Arg),Property2:=2}

    CreateStruct16(Arg:int):struct_with_native_import_as_struct_16 =
        struct_with_native_import_as_struct_16{Property1:=Create16(Arg),Property2:=2}

    CreateNativeStruct(Arg:int):native_struct_with_native_import_as_struct =
        native_struct_with_native_import_as_struct{Property1:=Create(Arg)}

    CreateClass(Arg:int):class_with_native_import_as_struct =
        class_with_native_import_as_struct{Property1:=Create(Arg),Property2:=2}

    GetProperty<native>(:native_import_as_struct)<transacts>:int

    GetProperty<native>(:native_import_as_struct_16)<transacts>:int

    GetProperty(X:tuple(native_import_as_struct, native_import_as_struct), :int):int =
         if (GetProperty(X(0)) = GetProperty(X(1))):
            GetProperty(X(0))
        else:
            -1
    
    GetProperty(X:?native_import_as_struct):int =
        if (Property := GetProperty(X?)):
            Property
        else:
            -1

    GetProperty(X:struct_with_native_import_as_struct):int =
        GetProperty(X.Property1) * X.Property2

    GetProperty(X:struct_with_native_import_as_struct_16):int =
        GetProperty(X.Property1) * X.Property2

    GetProperty(X:native_struct_with_native_import_as_struct):int =
        GetProperty(X.Property1)

    GetProperty(X:class_with_native_import_as_struct):int =
        GetProperty(X.Property1) * X.Property2

    Test<native_callable>(Arg:int):int =
        X := Create(Arg)
        GetProperty(X)

    TestTuple<native_callable>(Arg:int):int =
        X := CreateTuple(Arg)
        GetProperty(X, 0)

    TestOption<native_callable>(Arg:int):int =
        X := CreateOption(Arg)
        GetProperty(X)

    TestStruct<native_callable>(Arg:int):int =
        X := CreateStruct(Arg)
        GetProperty(X) + X.Property2

    TestStruct16<native_callable>(Arg:int):int =
        X := CreateStruct16(Arg)
        GetProperty(X)

    TestStruct16Ext<native_callable>(Arg:int)<suspends>:int =
        C := native_dummy_class{}
        S := Create16(Arg)
        C.TestExtensionMethod1(C, S) + C.TestExtensionMethod2(C, C, S)

    TestNativeStruct<native_callable>(Arg:int):int =
        X := CreateNativeStruct(Arg)
        GetProperty(X)

    TestClass<native_callable>(Arg:int):int =
        X := CreateClass(Arg)
        GetProperty(X) + X.Property2

    TestWrapNativeImportAsStruct<native_callable>(Arg:int):parametric_wrapper_struct_vni(native_import_as_struct)=
        parametric_wrapper_struct_vni(native_import_as_struct):
            Value := Create(Arg)

