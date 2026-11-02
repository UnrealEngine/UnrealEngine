# Copyright Epic Games, Inc. All Rights Reserved.

mutable_struct<public><native> := struct<computes>:
    X<public><native>:int = 0

mutable_wrapper_struct<public><native> := struct<computes>:
    Struct<public><native>:mutable_struct = mutable_struct{}

native_deeply_mutable<public><native> := class:
    var Array<public><native><predicts>:[]int = array{}
    var String<public><native>:string = ""
    var Map<public><native><predicts>:[int]int = map{}
    var Struct<public><native>:mutable_struct = mutable_struct{}

    var ArrayArray<public><native><predicts>:[][]int = array{}
    var MapArray<public><native><predicts>:[int][]int = map{}
    var MapMap<public><native><predicts>:[int][int]int = map{}
    var MapMapMap<public><native><predicts>:[int][int][int]int = map{}
    var StructStruct<public><native>:mutable_wrapper_struct = mutable_wrapper_struct{}
