# Copyright Epic Games, Inc. All Rights Reserved.

# Module-level data definitions. Every fact `semacompare Main` lists of this file is expected to be `same`.

# The access level: stated, and the module's default
PublicInt<public>:int = 10
InternalInt<internal>:int = 11
DefaultInt:int = 12

# The built-in type aliases as a value domain
AFloat<public>:float = 1.5
ALogic<public>:logic = false
AChar<public>:char = 'a'
AChar32<public>:char32 = 0u1F600
ARational<public>:rational = 3
AnAny<public>:any = 1
AComparable<public>:comparable = 1
AVoid<public>:void = 1

# Arrays as a value domain
IntArray<public>:[]int = array{}
IntArrayArray:[][]int = array{}
Char32Array:[]char32 = array{}
VoidArray:[]void = array{}
AnyArray:[]any = array{}
ComparableArray:[]comparable = array{}

# Maps as a value domain
IntToInt<public>:[int]int = map{}
FloatToInt:[float]int = map{}
LogicToInt:[logic]int = map{}
CharToInt:[char]int = map{}
Char32ToInt:[char32]int = map{}
RationalToInt:[rational]int = map{}
ComparableToInt:[comparable]int = map{}
TrueToInt:[true]int = map{}
FalseToInt:[false]int = map{}
IntToIntArray:[int][]int = map{}
IntToIntToInt:[int][int]int = map{}
IntToAny:[int]any = map{}
IntToVoid:[int]void = map{}
IntToComparable:[int]comparable = map{}
IntToFloat:[int]float = map{}
IntToIntMapArray:[][int]int = array{}
