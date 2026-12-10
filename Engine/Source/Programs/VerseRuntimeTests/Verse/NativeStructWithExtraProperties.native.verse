# Copyright Epic Games, Inc. All Rights Reserved.
# Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using { /Verse.org/Native }

@import_as("/*.FVNativeStructWithExtraProperties")
native_struct_with_extra_properties<native> := struct:
    Property1<native>:int
    Property3:int

native_struct_with_extra_properties_vni<native> := struct:
    Property1<native>:int
    Property3<native>:int

struct_with_native_struct_with_extra_properties := struct:
    Property1:native_struct_with_extra_properties
    Property2:int

struct_with_native_struct_with_extra_properties_vni := struct:
    Property1:native_struct_with_extra_properties_vni
    Property2:int

class_with_native_struct_with_extra_properties := class:
    Property1:native_struct_with_extra_properties
    Property2:int

class_with_native_struct_with_extra_properties_vni := class:
    Property1:native_struct_with_extra_properties_vni
    Property2:int

native_class_with_native_struct_with_extra_properties<native> := class:
    TestIO<native_callable>(Arg:native_struct_with_extra_properties):native_struct_with_extra_properties =
        Arg

native_class_with_native_struct_with_extra_properties_vni<native> := class:
    TestIO<native_callable>(Arg:native_struct_with_extra_properties_vni):native_struct_with_extra_properties_vni =
        Arg

NativeStructWithExtraProperties := module:
    Create<native>(:int, :int, :int, :int):native_struct_with_extra_properties

    CreateArray<native>(:int, :int, :int, :int, :int):[]native_struct_with_extra_properties

    CreateMap<native>(:int, :int, :int, :int, :int):[int]native_struct_with_extra_properties

    CreateTuple(Arg1:int, Arg2:int, Arg3:int, Arg4:int):tuple(native_struct_with_extra_properties, native_struct_with_extra_properties) =
        (Create(Arg1, Arg2, Arg3, Arg4), Create(Arg1, Arg2, Arg3, Arg4))

    CreateOption<native>(Arg1:int, Arg2:int, Arg3:int, Arg4:int):?native_struct_with_extra_properties

    GetProperty1(X:tuple(native_struct_with_extra_properties, native_struct_with_extra_properties), :int):int =
        if (X(0).Property1 = X(1).Property1):
            X(0).Property1
        else:
            -1

    GetProperty1(X:?native_struct_with_extra_properties):int =
        if (Property1 := X?.Property1):
            Property1
        else:
            -1
    
    GetProperty1(X:struct_with_native_struct_with_extra_properties):int =
        X.Property1.Property1 * X.Property2

    GetProperty1(X:class_with_native_struct_with_extra_properties):int =
        X.Property1.Property1 * X.Property2

    GetProperty2<native>(:native_struct_with_extra_properties)<transacts>:int

    GetProperty2(X:tuple(native_struct_with_extra_properties, native_struct_with_extra_properties), :int):int =
        if (GetProperty2(X(0)) = GetProperty2(X(1))):
            GetProperty2(X(0))
        else:
            -1

    GetProperty2(X:?native_struct_with_extra_properties):int =
        if (Property2 := GetProperty2(X?)):
            Property2
        else:
            -1

    GetProperty2(X:struct_with_native_struct_with_extra_properties):int =
        GetProperty2(X.Property1) * X.Property2

    GetProperty2(X:class_with_native_struct_with_extra_properties):int =
        GetProperty2(X.Property1) * X.Property2

    GetProperty3(X:tuple(native_struct_with_extra_properties, native_struct_with_extra_properties), :int):int =
        if (X(0).Property3 = X(1).Property3):
            X(0).Property3
        else:
            -1

    GetProperty3(X:?native_struct_with_extra_properties):int =
        if (Property3 := X?.Property3):
            Property3
        else:
            -1

    GetProperty3(X:struct_with_native_struct_with_extra_properties):int =
        X.Property1.Property3 * X.Property2

    GetProperty3(X:class_with_native_struct_with_extra_properties):int =
        X.Property1.Property3 * X.Property2

    GetProperty4<native>(:native_struct_with_extra_properties)<transacts>:int

    GetProperty4(X:tuple(native_struct_with_extra_properties, native_struct_with_extra_properties), :int):int =
        if (GetProperty4(X(0)) = GetProperty4(X(1))):
            GetProperty4(X(0))
        else:
            -1
    
    GetProperty4(X:?native_struct_with_extra_properties):int =
        if (Property4 := GetProperty4(X?)):
            Property4
        else:
            -1

    GetProperty4(X:struct_with_native_struct_with_extra_properties):int =
        GetProperty4(X.Property1) * X.Property2

    GetProperty4(X:class_with_native_struct_with_extra_properties):int =
        GetProperty4(X.Property1) * X.Property2

    Test<native_callable>(Arg1:int, Arg2:int, Arg3:int, Arg4:int):int =
        X:native_struct_with_extra_properties = Create(Arg1, Arg2, Arg3, Arg4)
        X.Property1 + 2 * GetProperty2(X) + 3 * X.Property3 + 4 * GetProperty4(X)

    TestArray<native_callable>(N:int, Arg1:int, Arg2:int, Arg3:int, Arg4:int)<decides>:void =
        X:[]native_struct_with_extra_properties = CreateArray(N, Arg1, Arg2, Arg3, Arg4)
        for (Index->Element:X):
            Element.Property1 = Arg1
            GetProperty2(Element) = Arg2
            Element.Property3 = Arg3
            GetProperty4(Element) = Arg4

    TestMap<native_callable>(N:int, Arg1:int, Arg2:int, Arg3:int, Arg4:int)<decides>:void =
        X:[int]native_struct_with_extra_properties = CreateMap(N, Arg1, Arg2, Arg3, Arg4)
        for (Index->Element:X):
            Element.Property1 = Arg1
            GetProperty2(Element) = Arg2
            Element.Property3 = Arg3
            GetProperty4(Element) = Arg4  

    TestTuple<native_callable>(Arg1:int, Arg2:int, Arg3:int, Arg4:int):int =
        X := CreateTuple(Arg1, Arg2, Arg3, Arg4)
        GetProperty1(X, 0) + 2 * GetProperty2(X, 0) + 3 * GetProperty3(X, 0) + 4 * GetProperty4(X, 0)

    TestOption<native_callable>(Arg1:int, Arg2:int, Arg3:int, Arg4:int):int =
        X := CreateOption(Arg1, Arg2, Arg3, Arg4)
        GetProperty1(X) + 2 * GetProperty2(X) + 3 * GetProperty3(X) + 4 * GetProperty4(X)

    TestStruct<native_callable>(Arg1:int, Arg2:int, Arg3:int, Arg4:int):int =
        X := struct_with_native_struct_with_extra_properties{Property1:=Create(Arg1, Arg2, Arg3, Arg4), Property2:=2}
        GetProperty1(X) + 2 * GetProperty2(X) + 3 * GetProperty3(X) + 4 * GetProperty4(X) + X.Property2

    TestClass<native_callable>(Arg1:int, Arg2:int, Arg3:int, Arg4:int):int =
        X := class_with_native_struct_with_extra_properties{Property1:=Create(Arg1, Arg2, Arg3, Arg4), Property2:=2}
        GetProperty1(X) + 2 * GetProperty2(X) + 3 * GetProperty3(X) + 4 * GetProperty4(X) + X.Property2
    
    TestIO<native_callable>(Arg:native_struct_with_extra_properties):native_struct_with_extra_properties =
        Arg

NativeStructWithExtraProperties_vni := module:
    Create<native>(:int, :int, :int, :int):native_struct_with_extra_properties_vni

    CreateArray<native>(:int, :int, :int, :int, :int):[]native_struct_with_extra_properties_vni

    CreateMap<native>(:int, :int, :int, :int, :int):[int]native_struct_with_extra_properties_vni

    CreateTuple(Arg1:int, Arg2:int, Arg3:int, Arg4:int):tuple(native_struct_with_extra_properties_vni, native_struct_with_extra_properties_vni) =
        (Create(Arg1, Arg2, Arg3, Arg4), Create(Arg1, Arg2, Arg3, Arg4))

    CreateOption<native>(Arg1:int, Arg2:int, Arg3:int, Arg4:int):?native_struct_with_extra_properties_vni

    GetProperty1(X:tuple(native_struct_with_extra_properties_vni, native_struct_with_extra_properties_vni), :int):int =
        if (X(0).Property1 = X(1).Property1):
            X(0).Property1
        else:
            -1

    GetProperty1(X:?native_struct_with_extra_properties_vni):int =
        if (Property1 := X?.Property1):
            Property1
        else:
            -1
    
    GetProperty1(X:struct_with_native_struct_with_extra_properties_vni):int =
        X.Property1.Property1 * X.Property2

    GetProperty1(X:class_with_native_struct_with_extra_properties_vni):int =
        X.Property1.Property1 * X.Property2

    GetProperty2<native>(:native_struct_with_extra_properties_vni)<transacts>:int

    GetProperty2(X:tuple(native_struct_with_extra_properties_vni, native_struct_with_extra_properties_vni), :int):int =
        if (GetProperty2(X(0)) = GetProperty2(X(1))):
            GetProperty2(X(0))
        else:
            -1

    GetProperty2(X:?native_struct_with_extra_properties_vni):int =
        if (Property2 := GetProperty2(X?)):
            Property2
        else:
            -1

    GetProperty2(X:struct_with_native_struct_with_extra_properties_vni):int =
        GetProperty2(X.Property1) * X.Property2

    GetProperty2(X:class_with_native_struct_with_extra_properties_vni):int =
        GetProperty2(X.Property1) * X.Property2

    GetProperty3(X:tuple(native_struct_with_extra_properties_vni, native_struct_with_extra_properties_vni), :int):int =
        if (X(0).Property3 = X(1).Property3):
            X(0).Property3
        else:
            -1

    GetProperty3(X:?native_struct_with_extra_properties_vni):int =
        if (Property3 := X?.Property3):
            Property3
        else:
            -1

    GetProperty3(X:struct_with_native_struct_with_extra_properties_vni):int =
        X.Property1.Property3 * X.Property2

    GetProperty3(X:class_with_native_struct_with_extra_properties_vni):int =
        X.Property1.Property3 * X.Property2

    GetProperty4<native>(:native_struct_with_extra_properties_vni)<transacts>:int

    GetProperty4(X:tuple(native_struct_with_extra_properties_vni, native_struct_with_extra_properties_vni), :int):int =
        if (GetProperty4(X(0)) = GetProperty4(X(1))):
            GetProperty4(X(0))
        else:
            -1
    
    GetProperty4(X:?native_struct_with_extra_properties_vni):int =
        if (Property4 := GetProperty4(X?)):
            Property4
        else:
            -1

    GetProperty4(X:struct_with_native_struct_with_extra_properties_vni):int =
        GetProperty4(X.Property1) * X.Property2

    GetProperty4(X:class_with_native_struct_with_extra_properties_vni):int =
        GetProperty4(X.Property1) * X.Property2

    Test<native_callable>(Arg1:int, Arg2:int, Arg3:int, Arg4:int):int =
        X:native_struct_with_extra_properties_vni = Create(Arg1, Arg2, Arg3, Arg4)
        X.Property1 + 2 * GetProperty2(X) + 3 * X.Property3 + 4 * GetProperty4(X)

    TestArray<native_callable>(N:int, Arg1:int, Arg2:int, Arg3:int, Arg4:int)<decides>:void =
        X:[]native_struct_with_extra_properties_vni = CreateArray(N, Arg1, Arg2, Arg3, Arg4)
        for (Index->Element:X):
            Element.Property1 = Arg1
            GetProperty2(Element) = Arg2
            Element.Property3 = Arg3
            GetProperty4(Element) = Arg4

    TestMap<native_callable>(N:int, Arg1:int, Arg2:int, Arg3:int, Arg4:int)<decides>:void =
        X:[int]native_struct_with_extra_properties_vni = CreateMap(N, Arg1, Arg2, Arg3, Arg4)
        for (Index->Element:X):
            Element.Property1 = Arg1
            GetProperty2(Element) = Arg2
            Element.Property3 = Arg3
            GetProperty4(Element) = Arg4  

    TestTuple<native_callable>(Arg1:int, Arg2:int, Arg3:int, Arg4:int):int =
        X := CreateTuple(Arg1, Arg2, Arg3, Arg4)
        GetProperty1(X, 0) + 2 * GetProperty2(X, 0) + 3 * GetProperty3(X, 0) + 4 * GetProperty4(X, 0)

    TestOption<native_callable>(Arg1:int, Arg2:int, Arg3:int, Arg4:int):int =
        X := CreateOption(Arg1, Arg2, Arg3, Arg4)
        GetProperty1(X) + 2 * GetProperty2(X) + 3 * GetProperty3(X) + 4 * GetProperty4(X)

    TestStruct<native_callable>(Arg1:int, Arg2:int, Arg3:int, Arg4:int):int =
        X := struct_with_native_struct_with_extra_properties_vni{Property1:=Create(Arg1, Arg2, Arg3, Arg4), Property2:=2}
        GetProperty1(X) + 2 * GetProperty2(X) + 3 * GetProperty3(X) + 4 * GetProperty4(X) + X.Property2

    TestClass<native_callable>(Arg1:int, Arg2:int, Arg3:int, Arg4:int):int =
        X := class_with_native_struct_with_extra_properties_vni{Property1:=Create(Arg1, Arg2, Arg3, Arg4), Property2:=2}
        GetProperty1(X) + 2 * GetProperty2(X) + 3 * GetProperty3(X) + 4 * GetProperty4(X) + X.Property2
    
    TestIO<native_callable>(Arg:native_struct_with_extra_properties_vni):native_struct_with_extra_properties_vni =
        Arg