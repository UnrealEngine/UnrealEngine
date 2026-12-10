# Copyright Epic Games, Inc. All Rights Reserved.
# Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using { /Verse.org/Native }

# Tests for serializing in BPVM format and deserializing in VerseVM format
ConvertOnLoad<public> := module:

    some_class<native><public> := class:
        SomeInt<native><public>:int = 0

    some_enum<public> := enum{Huey, Dewey, Louie}

    # Module scoped, so the function fields below are stored the way BPVM stored a function: the
    # module's object plus the function's mangled name. Each signature comes in a pair, so that every
    # field can name a different function than its own default - otherwise a passing check below could
    # come from the default rather than from anything that was converted.
    Double<public>(X:int):int = X * 2
    Negate<public>(X:int):int = -X

    Sum<public>(X:int, Y:?int):int = X + (Y? or 0)
    Difference<public>(X:int, Y:?int):int = X - (Y? or 0)

    Zero<public>():int = 0
    One<public>():int = 1

    # We are serializing and deserializing this object
    # Note that this is a native class but none of the fields are native
    # This means their representation will be different for BPVM and VerseVM
    serialize_me<native><public> := class:
        MyFalseLogic<public>:logic = false
        MyTrueLogic<public>:logic = false
        MyInt<public>:int = 0
        MyFloat<public>:float = 0.0
        MyRational<public>:rational = 0
        MyChar8<public>:char = 0o00
        MyChar32<public>:char32 = 0u00000
        MyType<public>:type = int
        MyObject<public>:some_class = some_class{}
        MyTuple<public>:tuple(int,float,rational) = (0, 0.0, 0)
        MyEnum<public>:some_enum = some_enum.Huey
        MyArray<public>:[][]int = array{} # Arrays of arrays always make a good canary
        MyString<public>:string = ""
        MyMap<public>:[int]int = map{}
        var MyVar<public>:int = 0
        MySetOption<public>:?int = false
        MyUnsetOption<public>:?int = false
        MyScaleFunction<public>:type{_(:int):int} = Double
        MyCombineFunction<public>:type{_(:int,:?int):int} = Sum
        MyConstantFunction<public>:type{_():int} = Zero

        MyDynamicFalseLogic<public>:comparable = false
        MyDynamicTrueLogic<public>:comparable = false
        MyDynamicInt<public>:comparable = 0
        MyDynamicFloat<public>:comparable = 0.0
        MyDynamicRational<public>:comparable = 0
        MyDynamicChar8<public>:comparable = 0o00
        MyDynamicChar32<public>:comparable = 0u00000
        #MyDynamicType<public>:any = int
        #MyDynamicObject<public>:any = some_class{}
        MyDynamicTuple<public>:comparable = (0, 0.0, 0)
        MyDynamicEnum<public>:comparable = some_enum.Huey
        MyDynamicArray<public>:comparable = array{} # Arrays of arrays always make a good canary
        MyDynamicString<public>:comparable = ""
        MyDynamicMap<public>:comparable = map{}
        var MyDynamicVar<public>:comparable = 0
        MyDynamicSetOption<public>:comparable = false
        MyDynamicUnsetOption<public>:comparable = false

    # Check that all fields have the expected values
    IsValid<public><native_callable>(S:serialize_me)<decides>:void =
        S.MyFalseLogic = false
        S.MyTrueLogic = true
        S.MyInt = 42
        S.MyFloat = 4711.0
        S.MyRational = 66/99
        S.MyChar8 = 'V'
        S.MyChar32 = '😀'
        AreClassesEqual[S.MyType, serialize_me]
        S.MyObject.SomeInt = 1234567890
        S.MyTuple = (42, 0.25, 1/7)
        S.MyEnum = some_enum.Dewey
        S.MyArray = array{array{1, 2, 3}, array{4, 5, 6}, array{7, 8, 9}}
        S.MyString = "supercalifragilisticexpialidocious"
        S.MyMap = map{1=>1, 2=>4, 3=>9, 4=>16}
        S.MyVar = 19
        S.MySetOption = option{6502}
        S.MyUnsetOption = false
        S.MyScaleFunction(5) = -5
        S.MyCombineFunction(7, option{2}) = 5
        S.MyConstantFunction() = 1

        S.MyDynamicFalseLogic = false
        S.MyDynamicTrueLogic = true
        S.MyDynamicInt = 42
        S.MyDynamicFloat = 4711.0
        S.MyDynamicRational = 66/99
        S.MyDynamicChar8 = 'V'
        S.MyDynamicChar32 = '😀'
        #AreClassesEqual[S.MyDynamicType, serialize_me]
        #S.MyDynamicObject.SomeInt = 1234567890
        S.MyDynamicTuple = (42, 0.25, 1/7)
        S.MyDynamicEnum = some_enum.Dewey
        S.MyDynamicArray = array{array{1, 2, 3}, array{4, 5, 6}, array{7, 8, 9}}
        S.MyDynamicString = "supercalifragilisticexpialidocious"
        S.MyDynamicMap = map{1=>1, 2=>4, 3=>9, 4=>16}
        S.MyDynamicVar = 19
        S.MyDynamicSetOption = option{6502}
        S.MyDynamicUnsetOption = false

    # Utility function to test if two classes are equal
    AreClassesEqual<native><public>(lhs:type, rhs:type)<transacts><decides>:type
