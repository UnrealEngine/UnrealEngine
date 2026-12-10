// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "VerseTestScriptCmd.c_test.gen.h"
#include "VerseTestScriptCmd.e_test.gen.h"
#include "VerseTestScriptCmd.f_field.gen.h"
#include "VerseTestScriptCmd.f_struct.gen.h"
#include "VerseTestScriptCmd.f_test.gen.h"
#include "VerseTestScriptCmd.g_struct.gen.h"
#include "VerseTestScriptCmd.g_test.gen.h"

namespace verse {
class c_test : public UObject
{
    C_TEST_BODY()
public:
    TVal<int64> A;
    verse::TPtr<int64> ValueOfADuringBlock;
};

class e_test : public UObject
{
    E_TEST_BODY()
public:
    verse::TPtr<int64> A;
    verse::TPtr<verse::string> B;
};

class f_field : public UObject
{
    F_FIELD_BODY()
public:
    verse::TPtr<int64> A;
    verse::TPtr<int64> B;
};

struct f_struct
{
    F_STRUCT_BODY()
public:
    TArray<TNonNullPtr<verse::f_field>> A;
    TArray<TNonNullPtr<verse::f_field>> B;
};

class f_test : public UObject
{
    F_TEST_BODY()
public:
    TVal<verse::f_struct> F;
};

struct g_struct
{
    G_STRUCT_BODY()
public:
    int64 A;
};

class g_test : public UObject
{
    G_TEST_BODY()
public:
    verse::TPtr<verse::g_struct> G;
};
}
