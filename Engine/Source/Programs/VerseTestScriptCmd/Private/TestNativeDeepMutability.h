// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "VerseTestScriptCmd.mutable_struct.gen.h"
#include "VerseTestScriptCmd.mutable_wrapper_struct.gen.h"
#include "VerseTestScriptCmd.native_deeply_mutable.gen.h"

namespace verse {
struct mutable_struct
{
    MUTABLE_STRUCT_BODY()
    int64 X = 0;
};

struct mutable_wrapper_struct
{
    MUTABLE_WRAPPER_STRUCT_BODY()
    mutable_struct Struct;
};

class native_deeply_mutable : public UObject
{
    NATIVE_DEEPLY_MUTABLE_BODY()
public:
    TPtr<TArray<int64>> Array;
    TPtr<verse::string> String;
    TPtr<TMap<int64, int64>> Map;
    TPtr<mutable_struct> Struct;

    TPtr<TArray<TArray<int64>>> ArrayArray;
    TPtr<TMap<int64, TArray<int64>>> MapArray;
    TPtr<TMap<int64, TMap<int64, int64>>> MapMap;
    TPtr<TMap<int64, TMap<int64, TMap<int64, int64>>>> MapMapMap;
    TPtr<mutable_wrapper_struct> StructStruct;
};
}