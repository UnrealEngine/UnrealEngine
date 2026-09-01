// Copyright Epic Games, Inc. All Rights Reserved.

#include "test_vni.h"

#include "AutoRTFM.h"
#include "ClassVarAccessor.h"
#include "Verse.h"
#include "VerseTestScriptCmd.NativeNestedTupleParameters.gen.h"
#include "VerseTestScriptCmd.NativeNestedTupleParameters.gen.ipp"
#include "VerseTestScriptCmd.SOL8380_class_direct.gen.ipp"
#include "VerseTestScriptCmd.SOL8380_class_direct_accessors.gen.ipp"
#include "VerseTestScriptCmd.SOL8380_class_indirect_accessors.gen.ipp"
#include "VerseTestScriptCmd.SOL8380_class_only_accessors.gen.ipp"
#include "VerseTestScriptCmd.callable_class.gen.ipp"
#include "VerseTestScriptCmd.class_a.gen.ipp"
#include "VerseTestScriptCmd.class_a_interface_a.gen.ipp"
#include "VerseTestScriptCmd.fruits.gen.ipp"
#include "VerseTestScriptCmd.gen.h"
#include "VerseTestScriptCmd.interface_a.gen.ipp"
#include "VerseTestScriptCmd.native_uobject.gen.ipp"
#include "VerseTestScriptCmd.null_object_test_class.gen.ipp"
#include "VerseTestScriptCmd.struct_a.gen.ipp"
#include "VerseTestScriptCmd.struct_b.gen.ipp"
#include "VerseTestScriptCmd.struct_c.gen.ipp"
#include "VerseTestScriptCmd.struct_d.gen.ipp"
#include "VerseTestScriptCmd.struct_e.gen.ipp"
#include "VerseTestScriptCmd.struct_f.gen.ipp"
#include "VerseTestScriptCmd.struct_subnested.gen.ipp"
#include "VerseTestScriptCmd.test_awaitable.gen.ipp"
#include "VerseTestScriptCmd.test_native_parametric_impl.gen.ipp"
#include "VerseTestScriptCmd.test_native_parametric_type.gen.ipp"
#include "VerseTestScriptCmd.test_native_parametric_type_inheritance1.gen.ipp"
#include "VerseTestScriptCmd.test_native_parametric_type_inheritance2.gen.ipp"
#include "VerseTestScriptCmd.test_target.gen.ipp"
#include "VerseTestScriptCmd.test_vni.gen.ipp"
#include "VerseVM/VVMExecutionContext.h"
#include "VerseVM/VVMValue.h"
#if WITH_VERSE_BPVM
#include "VerseTestScriptCmd.test_native_type_function_sub.gen.ipp"
#include "VerseTestScriptCmd.test_native_type_function_sup.gen.ipp"
#else
#include "VerseTestScriptCmd.test_native_function_as_type.gen.ipp"
#endif
#include "VerseTestScriptCmd.tuple_struct.gen.ipp"
#include "VerseTestScriptCmd.tuple_struct_nested.gen.ipp"

//-------------------------------------------------------------------------------------------------
namespace verse {
// The various "Make" methods are all functionally identical, except for the marked or commented-out line.
TNonNullPtr<null_object_test_class> VerseTestScriptCmd::MakeObjectWithNullField()
{
    null_object_test_class* Object = NewObject<null_object_test_class>();
    // Object->MyField is uninitialized
    Object->MyOptional.Init(NewObject<verse::native_uobject>(), Object);
    Object->MyArray.Init(TArray{NewObject<verse::native_uobject>()}, Object);
    Object->MyTuple.Init(verse::tuple<TNonNullPtr<verse::native_uobject>>{NewObject<verse::native_uobject>()}, Object);
    Object->MyMapK.Init(
        TMap<TNonNullPtr<verse::native_uobject>, int64>{
            {TPairInitializer<const TNonNullPtr<verse::native_uobject>&, const int64&>{
                NewObject<verse::native_uobject>(), 123}}},
        Object);
    Object->MyMapV.Init(
        TMap<int64, TNonNullPtr<verse::native_uobject>>{
            {TPairInitializer<const int64&, const TNonNullPtr<verse::native_uobject>&>{
                123, NewObject<verse::native_uobject>()}}},
        Object);
    return Object;
}

TNonNullPtr<null_object_test_class> VerseTestScriptCmd::MakeObjectWithNullOptional()
{
    null_object_test_class* Object = NewObject<null_object_test_class>();
    Object->MyField.Init(NewObject<verse::native_uobject>(), Object);
    // Object->MyOptional is uninitialized
    Object->MyArray.Init(TArray{NewObject<verse::native_uobject>()}, Object);
    Object->MyTuple.Init(verse::tuple<TNonNullPtr<verse::native_uobject>>{NewObject<verse::native_uobject>()}, Object);
    Object->MyMapK.Init(
        TMap<TNonNullPtr<verse::native_uobject>, int64>{
            {TPairInitializer<const TNonNullPtr<verse::native_uobject>&, const int64&>{
                NewObject<verse::native_uobject>(), 123}}},
        Object);
    Object->MyMapV.Init(
        TMap<int64, TNonNullPtr<verse::native_uobject>>{
            {TPairInitializer<const int64&, const TNonNullPtr<verse::native_uobject>&>{
                123, NewObject<verse::native_uobject>()}}},
        Object);
    return Object;
}

TNonNullPtr<null_object_test_class> VerseTestScriptCmd::MakeObjectWithNullArrayElement()
{
    null_object_test_class* Object = NewObject<null_object_test_class>();
    Object->MyField.Init(NewObject<verse::native_uobject>(), Object);
    Object->MyOptional.Init(NewObject<verse::native_uobject>(), Object);
    // Object->MyArray is initialized with UnsafeDoNotUse
    Object->MyArray.Init(TArray({EDefaultConstructNonNullPtr::UnsafeDoNotUse}), Object);
    Object->MyTuple.Init(verse::tuple<TNonNullPtr<verse::native_uobject>>{NewObject<verse::native_uobject>()}, Object);
    Object->MyMapK.Init(
        TMap<TNonNullPtr<verse::native_uobject>, int64>{
            {TPairInitializer<const TNonNullPtr<verse::native_uobject>&, const int64&>{
                NewObject<verse::native_uobject>(), 123}}},
        Object);
    Object->MyMapV.Init(
        TMap<int64, TNonNullPtr<verse::native_uobject>>{
            {TPairInitializer<const int64&, const TNonNullPtr<verse::native_uobject>&>{
                123, NewObject<verse::native_uobject>()}}},
        Object);
    return Object;
}

TNonNullPtr<null_object_test_class> VerseTestScriptCmd::MakeObjectWithEmptyArray()
{
    null_object_test_class* Object = NewObject<null_object_test_class>();
    Object->MyField.Init(NewObject<verse::native_uobject>(), Object);
    Object->MyOptional.Init(NewObject<verse::native_uobject>(), Object);
    // Object->MyArray is initialized with zero elements
    Object->MyArray.Init(TArray<TNonNullPtr<verse::native_uobject>>(), Object);
    Object->MyTuple.Init(verse::tuple<TNonNullPtr<verse::native_uobject>>{NewObject<verse::native_uobject>()}, Object);
    Object->MyMapK.Init(
        TMap<TNonNullPtr<verse::native_uobject>, int64>{
            {TPairInitializer<const TNonNullPtr<verse::native_uobject>&, const int64&>{
                NewObject<verse::native_uobject>(), 123}}},
        Object);
    Object->MyMapV.Init(
        TMap<int64, TNonNullPtr<verse::native_uobject>>{
            {TPairInitializer<const int64&, const TNonNullPtr<verse::native_uobject>&>{
                123, NewObject<verse::native_uobject>()}}},
        Object);
    return Object;
}

TNonNullPtr<null_object_test_class> VerseTestScriptCmd::MakeObjectWithNullTupleElement()
{
    null_object_test_class* Object = NewObject<null_object_test_class>();
    Object->MyField.Init(NewObject<verse::native_uobject>(), Object);
    Object->MyOptional.Init(NewObject<verse::native_uobject>(), Object);
    Object->MyArray.Init(TArray({EDefaultConstructNonNullPtr::UnsafeDoNotUse}), Object);
    // Object->MyTuple is uninitialized
    Object->MyMapK.Init(
        TMap<TNonNullPtr<verse::native_uobject>, int64>{
            {TPairInitializer<const TNonNullPtr<verse::native_uobject>&, const int64&>{
                NewObject<verse::native_uobject>(), 123}}},
        Object);
    Object->MyMapV.Init(
        TMap<int64, TNonNullPtr<verse::native_uobject>>{
            {TPairInitializer<const int64&, const TNonNullPtr<verse::native_uobject>&>{
                123, NewObject<verse::native_uobject>()}}},
        Object);
    return Object;
}

TNonNullPtr<null_object_test_class> VerseTestScriptCmd::MakeObjectWithNullMapKey()
{
    null_object_test_class* Object = NewObject<null_object_test_class>();
    Object->MyField.Init(NewObject<verse::native_uobject>(), Object);
    Object->MyOptional.Init(NewObject<verse::native_uobject>(), Object);
    Object->MyArray.Init(TArray({EDefaultConstructNonNullPtr::UnsafeDoNotUse}), Object);
    Object->MyTuple.Init(verse::tuple<TNonNullPtr<verse::native_uobject>>{NewObject<verse::native_uobject>()}, Object);
    // Object->MyMapK is initialized with UnsafeDoNotUse as the map key
    Object->MyMapK.Init(
        TMap<TNonNullPtr<verse::native_uobject>, int64>{
            {TPairInitializer<const TNonNullPtr<verse::native_uobject>&, const int64&>{
                EDefaultConstructNonNullPtr::UnsafeDoNotUse, 123}}},
        Object);
    Object->MyMapV.Init(
        TMap<int64, TNonNullPtr<verse::native_uobject>>{
            {TPairInitializer<const int64&, const TNonNullPtr<verse::native_uobject>&>{
                123, NewObject<verse::native_uobject>()}}},
        Object);
    return Object;
}

TNonNullPtr<null_object_test_class> VerseTestScriptCmd::MakeObjectWithNullMapValue()
{
    null_object_test_class* Object = NewObject<null_object_test_class>();
    Object->MyField.Init(NewObject<verse::native_uobject>(), Object);
    Object->MyOptional.Init(NewObject<verse::native_uobject>(), Object);
    Object->MyArray.Init(TArray({EDefaultConstructNonNullPtr::UnsafeDoNotUse}), Object);
    Object->MyTuple.Init(verse::tuple<TNonNullPtr<verse::native_uobject>>{NewObject<verse::native_uobject>()}, Object);
    Object->MyMapK.Init(
        TMap<TNonNullPtr<verse::native_uobject>, int64>{
            {TPairInitializer<const TNonNullPtr<verse::native_uobject>&, const int64&>{
                NewObject<verse::native_uobject>(), 123}}},
        Object);
    // Object->MyMapV is initialized with UnsafeDoNotUse as the map value
    Object->MyMapV.Init(
        TMap<int64, TNonNullPtr<verse::native_uobject>>{
            {TPairInitializer<const int64&, const TNonNullPtr<verse::native_uobject>&>{
                123, EDefaultConstructNonNullPtr::UnsafeDoNotUse}}},
        Object);
    return Object;
}

namespace test_vni { // Module

//-------------------------------------------------------------------------------------------------
void MultiResultStruct(tuple_struct& Output) { Output = {42, 123.0}; }

//-------------------------------------------------------------------------------------------------
void StructThrough(const tuple_struct& Param1, int64 Param2, tuple_struct& Output) { Output = Param1; }

//-------------------------------------------------------------------------------------------------
void MultiResultStructNested(tuple_struct_nested& Output) { Output = {42, {42, 123.0}}; }

//-------------------------------------------------------------------------------------------------
static_assert(sizeof(tuple<int64, double>) == (sizeof(int64) + sizeof(double)));
tuple<int64, double> MultiResultTuple()
{
    // Other little tuple tests

    // If initializer list has a warning about "missing braces around initialization of subobject"
    // then the compiler being used may need an additional pragma to disable the warning
    // - see the top of `VerseTuple.h` which already disables this warning for GCC and clang
    tuple<int64, double> TupID{123, 42.0}; // Create using initializer list
    int64 Elem0 = TupID.Get<0>();          // Copy value
    double& Elem1 = TupID.Get<1>();        // Reference value

    TupID.Get<0>() = 4321; // In-place element assignment
    Elem1 = 5678.0;        // Alter referenced element

    struct_subnested SubNested; // Just testing that generated struct with many compound types compiles...
    int64 SubElem0 = SubNested.ElemTuple.Get<0>().Elem0;

    return {42, 123.0}; // return using initializer list
}

//-------------------------------------------------------------------------------------------------
static_assert(sizeof(tuple<int64, double>) == (sizeof(int64) + sizeof(double)));
tuple<int64, double> TupleThrough(const tuple<int64, double>& Param1, int64 Param2) { return Param1; }

//-------------------------------------------------------------------------------------------------
static_assert(sizeof(tuple<int64, tuple<double, double>>) == (sizeof(int64) + sizeof(double) + sizeof(double)));
tuple<int64, tuple<double, double>> MultiResultTupleNested() { return {42, {42.0, 123.0}}; }

//-------------------------------------------------------------------------------------------------
static_assert(sizeof(tuple<int64, tuple_struct>) == (sizeof(int64) + sizeof(tuple_struct)));
void MultiResultTupleNestedStruct(tuple<int64, tuple_struct>& Output) { Output = {42, {42, 123.0}}; }

//-------------------------------------------------------------------------------------------------
FVerseResult Immediate(TVerseCall<void> Call)
{
    // Complete immediately
    return Call.Return(FExecutionContext::GetActiveContext());
}

//-------------------------------------------------------------------------------------------------
FVerseResult CallNativeImmediate(TVerseCall<verse::string> Call)
{
    // Complete immediately
    return Call.Return(FExecutionContext::GetActiveContext(), verse::string("Result"));
}

//-------------------------------------------------------------------------------------------------
void CallImmediateFromNative()
{
    FVerseTask Task = CallImmediate(FExecutionContext::GetActiveContext());
    ensureAlways(Task.Completed());
}

//-------------------------------------------------------------------------------------------------
verse::string CallNativeImmediateFromNative()
{
    FVerseTask Task = CallNativeImmediate(FExecutionContext::GetActiveContext());
    ensureAlways(Task.Completed());
    return Task.GetResult<verse::string>();
}

//-------------------------------------------------------------------------------------------------
void CallRaceFromNative()
{
    FVerseTask Task = CallRace(FExecutionContext::GetActiveContext());
    ensureAlways(!Task.Completed());
}

//-------------------------------------------------------------------------------------------------
void CallRaceArgsFromNative() { CallRaceArgs(FExecutionContext::GetActiveContext(), 3, 4); }

//-------------------------------------------------------------------------------------------------
FVerseResult ParamAlignment(TVerseCall<bool> Call, double X, bool Y)
{
    return Call.Return(FExecutionContext::GetActiveContext(), Y);
}

//-------------------------------------------------------------------------------------------------
verse::string CallClassMethodFromNative(TNonNullPtr<verse::callable_class> Callable, verse::string const& Arg1)
{
    return Callable->Method(FExecutionContext::GetActiveContext(), Arg1).Get("NoStr");
}

//-------------------------------------------------------------------------------------------------
bool CallClassNativeMethodFromNative(TNonNullPtr<verse::callable_class> Callable, verse::string const& Arg1)
{
    return Callable->NativeMethod(FExecutionContext::GetActiveContext(), Arg1).Get(false);
}

//-------------------------------------------------------------------------------------------------
verse::string CallClassImmediateFromNative(TNonNullPtr<verse::callable_class> Callable, verse::string const& Arg1)
{
    FVerseTask Task = Callable->Immediate(FExecutionContext::GetActiveContext(), Arg1);
    ensureAlways(Task.Completed());
    return Task.GetResult<verse::string>();
}

//-------------------------------------------------------------------------------------------------
verse::string CallClassNativeImmediateFromNative(TNonNullPtr<verse::callable_class> Callable, verse::string const& Arg1)
{
    FVerseTask Task = Callable->NativeImmediate(FExecutionContext::GetActiveContext(), Arg1);
    ensureAlways(Task.Completed());
    return Task.GetResult<verse::string>();
}

//-------------------------------------------------------------------------------------------------
void CallClassCoroutineFromNative(TNonNullPtr<verse::callable_class> Callable, verse::string const& Arg1)
{
    FVerseTask Task = Callable->Coroutine(FExecutionContext::GetActiveContext(), Arg1);
    ensureAlways(!Task.Completed());
}

//-------------------------------------------------------------------------------------------------
void CallClassCoroOverrideFromNative(TNonNullPtr<verse::callable_class> Callable, verse::string const& Arg1)
{
    FVerseTask Task = Callable->CoroOverride(FExecutionContext::GetActiveContext(), Arg1);
    ensureAlways(!Task.Completed());
}

} // test_vni

//-------------------------------------------------------------------------------------------------
FVerseValue VerseTestScriptCmd::GetFromTestNativeParametricType(TNonNullPtr<test_native_parametric_type> T)
{
    TIfNoRuntimeError<FVerseValue> MaybeResult = T->Get(FExecutionContext::GetActiveContext());
    return MaybeResult.IsSet() ? MaybeResult.GetValue() : FVerseValue{FVerseValue::EConstruct::UninitializedValue};
}

int64 VerseTestScriptCmd::GetFromTestNativeParametricTypeInt(TNonNullPtr<test_native_parametric_type> T)
{
    TIfNoRuntimeError<FVerseValue> MaybeResult = T->Get(FExecutionContext::GetActiveContext());
    return MaybeResult.IsSet() ? MaybeResult.GetValue().AsChecked<int64>() : 0;
}

#if WITH_VERSE_BPVM
TNonNullPtr<test_native_type_function_sup>
VerseTestScriptCmd::TestNativeTypeFunction(verse::subtype<test_native_type_function_sup> t)
{
    test_native_type_function_sup* Ret =
        NewObject<test_native_type_function_sup>(GetTransientPackage(), t.AsUEClassChecked());
    return Ret;
}
#endif

FVerseValue test_native_parametric_impl::Method() { return FVerseValue(int64(13)); }

#if WITH_VERSE_BPVM
FVerseValue test_native_parametric_impl::Map(TVerseFunction<FVerseValue(FVerseValue const&)> Callback)
{
    return Callback(FExecutionContext::GetActiveContext(), FVerseValue(int64(42))).GetValue();
}
#endif

FVerseResult test_awaitable::Await(TVerseCall<FVerseValue> Call)
{
    return Call.Return(FExecutionContext::GetActiveContext(), FVerseValue(int64(13)));
}

namespace NativeNestedTupleParameters {
int64 F(int64 A, int64 B, int64 C, int64 D) { return A + B + C + D; }
}

FVerseResult VerseTestScriptCmd::UseTarget(TVerseCall<void> Call, TNonNullPtr<test_target> Target)
{
    ensureAlways(Target.IsInitialized());
    return Call.Return(FExecutionContext::GetActiveContext());
}

#if WITH_VERSE_VM
string VerseTestScriptCmd::TestNativeFunctionAsType(int64 X) { return Verse::ToString(X); }
#endif

void VerseTestScriptCmd::NativeTwoParams(int64 X, int64 Y) {}
} // verse
