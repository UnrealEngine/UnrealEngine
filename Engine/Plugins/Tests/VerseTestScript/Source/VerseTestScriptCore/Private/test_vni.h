// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
#pragma once

#include "VerseTestScriptCmd.SOL8380_class_direct.gen.h"
#include "VerseTestScriptCmd.SOL8380_class_direct_accessors.gen.h"
#include "VerseTestScriptCmd.SOL8380_class_indirect_accessors.gen.h"
#include "VerseTestScriptCmd.SOL8380_class_only_accessors.gen.h"
#include "VerseTestScriptCmd.callable_class.gen.h"
#include "VerseTestScriptCmd.class_a.gen.h"
#include "VerseTestScriptCmd.class_a_interface_a.gen.h"
#include "VerseTestScriptCmd.fruits.gen.h"
#include "VerseTestScriptCmd.interface_a.gen.h"
#include "VerseTestScriptCmd.native_uobject.gen.h"
#include "VerseTestScriptCmd.null_object_test_class.gen.h"
#include "VerseTestScriptCmd.struct_a.gen.h"
#include "VerseTestScriptCmd.struct_b.gen.h"
#include "VerseTestScriptCmd.struct_c.gen.h"
#include "VerseTestScriptCmd.struct_d.gen.h"
#include "VerseTestScriptCmd.struct_e.gen.h"
#include "VerseTestScriptCmd.struct_f.gen.h"
#include "VerseTestScriptCmd.struct_subnested.gen.h"
#include "VerseTestScriptCmd.test_awaitable.gen.h"
#include "VerseTestScriptCmd.test_native_parametric_impl.gen.h"
#include "VerseTestScriptCmd.test_native_parametric_type.gen.h"
#include "VerseTestScriptCmd.test_native_parametric_type_inheritance1.gen.h"
#include "VerseTestScriptCmd.test_native_parametric_type_inheritance2.gen.h"
#include "VerseTestScriptCmd.test_target.gen.h"
#include "VerseTestScriptCore.test_vni.gen.h"
#include "VerseTestScriptCmd.test_native_type_function_sub.gen.h"
#include "VerseTestScriptCmd.test_native_type_function_sup.gen.h"
#if WITH_VERSE_VM
#include "VerseTestScriptCmd.test_native_function_as_type.gen.h"
#endif
#include "VerseTestScriptCmd.tuple_struct.gen.h"
#include "VerseTestScriptCmd.tuple_struct_nested.gen.h"

#include "test_vni.generated.h"

USTRUCT()
struct FSolarisBlah
{
    GENERATED_USTRUCT_BODY()
};

namespace verse {
struct tuple_struct
{
    TUPLE_STRUCT_BODY()
    int64 Elem0;
    double Elem1;
};

struct tuple_struct_nested
{
    TUPLE_STRUCT_NESTED_BODY()
    int64 Elem0;
    verse::tuple_struct Elem1;
};

struct struct_a
{
    STRUCT_A_BODY()
    int64 Elem0;
};

struct struct_b
{
    STRUCT_B_BODY()
    int64 Elem0;
};

struct struct_c
{
    STRUCT_C_BODY()
    int64 Elem0;
};

struct struct_d
{
    STRUCT_D_BODY()
    int64 Elem0;
};

struct struct_e
{
    STRUCT_E_BODY()
    int64 Elem0;
};

struct struct_f
{
    STRUCT_F_BODY()
    int64 Elem0;
};

struct struct_subnested
{
    STRUCT_SUBNESTED_BODY()
    TArray<verse::struct_a> ElemArray;
    TArray<TArray<verse::struct_b>> ElemArrayArray;
    verse::tuple<verse::struct_c, verse::struct_c> ElemTuple;
    TOptional<verse::struct_d> ElemOpt;
    TMap<int64, verse::struct_e> ElemMap;
    TNonNullSubclassOf<verse::class_a> ElemSub{EDefaultConstructNonNullSubclassOf::UnsafeDoNotUse};
    Efruits ElemEnum;
};

class test_native_parametric_type : public UObject
{
    TEST_NATIVE_PARAMETRIC_TYPE_BODY()

    TVal<FVerseValue> DataMember{FVerseValue::EConstruct::UninitializedValue};

    FVerseValue GetNative() { return DataMember; }
};

class test_native_parametric_type_inheritance1 : public UObject
{
    TEST_NATIVE_PARAMETRIC_TYPE_INHERITANCE1_BODY();

    TVal<FVerseValue> Property1{FVerseValue::EConstruct::UninitializedValue};
};

class test_native_parametric_type_inheritance2 : public test_native_parametric_type_inheritance1
{
    TEST_NATIVE_PARAMETRIC_TYPE_INHERITANCE2_BODY();

    TVal<FVerseValue> Property2{FVerseValue::EConstruct::UninitializedValue};
};

class test_native_type_function_sup : public UObject
{
    TEST_NATIVE_TYPE_FUNCTION_SUP_BODY();
};

class test_native_type_function_sub : public test_native_type_function_sup
{
    TEST_NATIVE_TYPE_FUNCTION_SUB_BODY();
};

class test_native_parametric_impl : public UObject
{
    TEST_NATIVE_PARAMETRIC_IMPL_BODY();
    FVerseValue Method();
    FVerseValue Map(TVerseFunction<FVerseValue(FVerseValue const&)> Callback);
};

class test_awaitable : public UObject
{
    TEST_AWAITABLE_BODY();
    FVerseResult Await(TVerseCall<FVerseValue> Call);
};

class SOL8380_class_only_accessors : public UObject
{
    SOL8380_CLASS_ONLY_ACCESSORS_BODY();

    int64 V{421};

    int64 GetValueNative() { return 1000 + V; }
    void SetValueNative(int64 NewValue) { V = 10000 + NewValue; }
};

class SOL8380_class_direct_accessors : public UObject
{
    SOL8380_CLASS_DIRECT_ACCESSORS_BODY();

    int64 V{422};

    int64 GetValueNative() { return 1000 + V; }

    void SetValueNative(int64 NewValue) { V = 10000 + NewValue; }
};

class SOL8380_class_direct : public UObject
{
    SOL8380_CLASS_DIRECT_BODY();
};

class SOL8380_class_indirect_accessors : public SOL8380_class_direct
{
    SOL8380_CLASS_INDIRECT_ACCESSORS_BODY();

    int64 V{424};

    int64 GetValueNative() { return 1000 + V; }

    void SetValueNative(int64 NewValue) { V = 10000 + NewValue; }
};

class class_a : public UObject
{
    CLASS_A_BODY();

    TVal<verse::struct_f> Elem0;
    TVal<verse::tuple<int64, double>> Elem1;
    int64 GetInt(bool UseSuper) { return -1; }
};

class class_a_interface_a : public class_a
{
    CLASS_A_INTERFACE_A_BODY();

    TVal<TArray<int64>> ConstArray;
    TPtr<TArray<int64>> VarArray;
};

//-------------------------------------------------------------------------------------------------
class callable_class : public UObject
{
    CALLABLE_CLASS_BODY();

    // Verse API

    TVal<verse::string> Data1;

    bool NativeMethod(verse::string const& Arg1) { return !Arg1.IsEmpty(); }

    FVerseResult NativeImmediate(TVerseCall<verse::string> Call, verse::string const& Arg1)
    {
        return Call.Return(FExecutionContext::GetActiveContext(), string("NativeImmediate") + Arg1 + *Data1);
    }
};

//-------------------------------------------------------------------------------------------------
class native_uobject : public UObject
{
    NATIVE_UOBJECT_BODY();
};

//-------------------------------------------------------------------------------------------------
class null_object_test_class : public UObject
{
    NULL_OBJECT_TEST_CLASS_BODY();

public:
    TVal<TNonNullPtr<verse::native_uobject>> MyField{EDefaultConstructNonNullPtr::UnsafeDoNotUse};
    // We check-fail inside of TOptional if we assign `{ EDefaultConstructNonNullPtr::UnsafeDoNotUse }` here.
    // The bit representation of an empty TOptional is the same as a TOptional populated with a null pointer,
    // so we can leave it unset and the test is equally valid.
    TVal<TOptional<TNonNullPtr<verse::native_uobject>>> MyOptional;
    TVal<TArray<TNonNullPtr<verse::native_uobject>>> MyArray;
    TVal<verse::tuple<TNonNullPtr<verse::native_uobject>>> MyTuple{EDefaultConstructNonNullPtr::UnsafeDoNotUse};
    TVal<TMap<TNonNullPtr<verse::native_uobject>, int64>> MyMapK;
    TVal<TMap<int64, TNonNullPtr<verse::native_uobject>>> MyMapV;
};

class test_target : public UObject
{
    TEST_TARGET_BODY()

public:
    TVal<int64> Data;
};

#if WITH_VERSE_VM
class test_native_function_as_type : public UObject
{
    TEST_NATIVE_FUNCTION_AS_TYPE_BODY()
};
#endif
}
