// Copyright Epic Games, Inc. All Rights Reserved.

#if WITH_TESTS

#include "DynamicDelegateTestObject.h"

#include "Concepts/DynamicDelegate.h"
#include "Concepts/DynamicMulticastDelegate.h"
#include "Containers/AnsiString.h"
#include "Tests/TestHarnessAdapter.h"

// Set by the name of the function to say which one was called.
FAnsiString GCalledFunctionName;

// Holds a static pair of In and Out values of a given type of expected arguments to a test function.
template <typename Type>
struct TInOutArgPair;

template <> struct TInOutArgPair<int16>                                      { inline static int16                                      In = 5;                                   inline static int16                                      Out = 97;                                    };
template <> struct TInOutArgPair<uint8>                                      { inline static uint8                                      In = 42;                                  inline static uint8                                      Out = 255;                                   };
template <> struct TInOutArgPair<int64>                                      { inline static int64                                      In = 123456789012345LL;                   inline static int64                                      Out = 987654321098765LL;                     };
template <> struct TInOutArgPair<bool>                                       { inline static bool                                       In = true;                                inline static bool                                       Out = false;                                 };
template <> struct TInOutArgPair<float>                                      { inline static float                                      In = 3.14f;                               inline static float                                      Out = 9.81f;                                 };
template <> struct TInOutArgPair<double>                                     { inline static double                                     In = 2.718281828;                         inline static double                                     Out = 1.41421356;                            };
template <> struct TInOutArgPair<FString>                                    { inline static FString                                    In = "Hello";                             inline static FString                                    Out = "Goodbye";                             };
template <> struct TInOutArgPair<FName>                                      { inline static FName                                      In = "Package";                           inline static FName                                      Out = "Object";                              };
template <> struct TInOutArgPair<FText>                                      { inline static FText                                      In = FText::FromString(TEXT("TestText")); inline static FText                                      Out = FText::FromString(TEXT("OutputText")); };
template <> struct TInOutArgPair<FVector>                                    { inline static FVector                                    In = FVector(1.0, 2.0, 3.0);              inline static FVector                                    Out = FVector(4.0, 5.0, 6.0);                };
template <> struct TInOutArgPair<FTestPayloadStruct>                         { inline static FTestPayloadStruct                         In = { 1, 2, 3 };                         inline static FTestPayloadStruct                         Out = { 10, 20, 30 };                        };
template <> struct TInOutArgPair<ETestScopedEnum>                            { inline static ETestScopedEnum                            In = ETestScopedEnum::Value2;             inline static ETestScopedEnum                            Out = ETestScopedEnum::Value1;               };
template <> struct TInOutArgPair<ETestUnscopedEnum::Type>                    { inline static ETestUnscopedEnum::Type                    In = ETestUnscopedEnum::E2;               inline static ETestUnscopedEnum::Type                    Out = ETestUnscopedEnum::E1;                 };
template <> struct TInOutArgPair<TArray<int32>>                              { inline static TArray<int32>                              In = { 10, 20, 30 };                      inline static TArray<int32>                              Out = { 40, 50, 60 };                        };
template <> struct TInOutArgPair<TSet<int32>>                                { inline static TSet<int32>                                In = { 1, 2, 3 };                         inline static TSet<int32>                                Out = { 4, 5, 6 };                           };
template <> struct TInOutArgPair<TOptional<int32>>                           { inline static TOptional<int32>                           In = 42;                                  inline static TOptional<int32>                           Out = 99;                                    };
template <> struct TInOutArgPair<UObject*>                                   { inline static UObject*                                   In = nullptr;                             inline static UObject*                                   Out = nullptr;                               };
template <> struct TInOutArgPair<const UDynamicDelegateTestObject*>          { inline static const UDynamicDelegateTestObject*          In = nullptr;                             inline static const UDynamicDelegateTestObject*          Out = nullptr;                               };
template <> struct TInOutArgPair<TWeakObjectPtr<UDynamicDelegateTestObject>> { inline static TWeakObjectPtr<UDynamicDelegateTestObject> In = nullptr;                             inline static TWeakObjectPtr<UDynamicDelegateTestObject> Out = nullptr;                               };
template <> struct TInOutArgPair<TSoftClassPtr<UObject>>                     { inline static TSoftClassPtr<UObject>                     In = {};                                  inline static TSoftClassPtr<UObject>                     Out = {};                                    };

UDynamicDelegateTestObject::UDynamicDelegateTestObject()
{
}

// Helper function to wrap the syntactic comparison differences of different property types.
template <typename LhsType, typename RhsType>
static bool TestValuesEqual(const LhsType& Lhs, const RhsType& Rhs)
{
	if constexpr (!std::is_same_v<LhsType, RhsType>)
	{
		return Lhs == Rhs;
	}
	else if constexpr (std::is_same_v<LhsType, FText>)
	{
		return Lhs.EqualTo(Rhs);
	}
	else if constexpr (TIsTSet_V<LhsType>)
	{
		if (Lhs.Num() != Rhs.Num())
		{
			return false;
		}
		for (const typename LhsType::ElementType& Val : Lhs)
		{
			if (!Rhs.Contains(Val))
			{
				return false;
			}
		}
		return true;
	}
	else
	{
		return Lhs == Rhs;
	}
}

// Forwards an unscoped enum
template <typename T>
UE_REWRITE decltype(auto) CopyToOutArg(const T& Ref)
{
	if constexpr (UE::CUnscopedEnum<T>)
	{
		return TEnumAsByte<T>(Ref);
	}
	else
	{
		return Ref;
	}
}

template <typename T>
auto TryReturnInArg()
{
	if constexpr (!std::is_void_v<T>)
	{
		return TInOutArgPair<T>::In;
	}
}

template <typename ParamType, typename VarType, typename T>
void TryWriteOutArg(T& OutArg)
{
	// If the param type is a non-const lvalue reference, assume it's an out parameter and write to it.
	if constexpr (std::is_lvalue_reference_v<ParamType> && !std::is_const_v<std::remove_reference_t<ParamType>>)
	{
		OutArg = TInOutArgPair<VarType>::Out;
	}
}

#define UDYNAMICDELEGATETESTOBJECT_FUNCTION_PARAMETER(ParamType, Name, VarType) ParamType Name
#define UDYNAMICDELEGATETESTOBJECT_CHECK_FUNCTION_PARAMETER(ParamType, Name, VarType) CHECK(TestValuesEqual(Name, TInOutArgPair<VarType>::In));
#define UDYNAMICDELEGATETESTOBJECT_WRITE_OUT_FUNCTION_PARAMETER(ParamType, Name, VarType) TryWriteOutArg<ParamType, VarType>(Name);

// Implements a single UDynamicDelegateTestObject member function.
//
// ReturnType: the return type of the function.
//
// Name: the name type of the function.
//
// ParamVarTypes: a tuple of triples: ((ParamType0, Name0, VarType0), (ParamType1, Name1, VarType1), ...)
// - ParamTypeN: The type of the parameter in the member function definition.
// - ParamNameN: The name of the parameter.
// - VarTypeN:   The type that is used to look up values in TInOutArgPair to use for testing that that parameter is being processed correctly.
//               This can differ from the param type which can be an lvalue reference (for out params) or wrapped in TEnumAsByte.
//
// RefQualifier: the ref-qualifier to apply to the function - typically const or nothing..
//
#define IMPLEMENT_UDYNAMICDELEGATETESTOBJECT_FUNCTION(ReturnType, Name, ParamVarTypes, RefQualifier) \
	ReturnType UDynamicDelegateTestObject::Name(UE_FOR_EACH_IN_TUPLE_WITH_SEPARATOR(UDYNAMICDELEGATETESTOBJECT_FUNCTION_PARAMETER, UE_COMMA, ParamVarTypes)) RefQualifier \
	{ \
		/* Set the name of the function that was dispatched to, so it can be checked by the caller. */ \
		CHECK(GCalledFunctionName.IsEmpty()); \
		GCalledFunctionName = __func__; \
		\
		/* Check that the arguments passed were correctly dispatched. */ \
		UE_FOR_EACH_IN_TUPLE(UDYNAMICDELEGATETESTOBJECT_CHECK_FUNCTION_PARAMETER, ParamVarTypes) \
		\
		/* Write to any out parameters so they can be checked by the caller. */ \
		UE_FOR_EACH_IN_TUPLE(UDYNAMICDELEGATETESTOBJECT_WRITE_OUT_FUNCTION_PARAMETER, ParamVarTypes) \
		\
		return TryReturnInArg<ReturnType>(); \
	}

// Per-type function bodies. Each type T has a fixed set of methods:
//   - T    FuncRetSuffix()                                                      [+ Const]
//   - void FuncInSuffix(T Val)                                                  [+ Const]
//   - void FuncInSandwichSuffix(uint8 First, T Val, FString Str)                [+ Const]
//
// The ellisis is an optional OutType.  If provided, these signatures are also provided
//
//   - void FuncOutSuffix(T& Val)                                                [+ Const]
//   - void FuncOutSandwichSuffix(uint8 First, T& Val, FString Str)              [+ Const]
//
// All bodies follow the same pattern via these helper macros to keep the
// per-type repetition compact.
#define IMPLEMENT_UDYNAMICDELEGATETESTOBJECT_FUNCTION_VARIANTS_FOR_TYPE(Suffix, InType, ...) \
	IMPLEMENT_UDYNAMICDELEGATETESTOBJECT_FUNCTION(InType, FuncRet##Suffix,             (),                                                                      UE_EMPTY) \
	IMPLEMENT_UDYNAMICDELEGATETESTOBJECT_FUNCTION(InType, ConstFuncRet##Suffix,        (),                                                                      const) \
	IMPLEMENT_UDYNAMICDELEGATETESTOBJECT_FUNCTION(void,   FuncIn##Suffix,              ((InType, Val, InType)),                                                 UE_EMPTY) \
	IMPLEMENT_UDYNAMICDELEGATETESTOBJECT_FUNCTION(void,   ConstFuncIn##Suffix,         ((InType, Val, InType)),                                                 const) \
	IMPLEMENT_UDYNAMICDELEGATETESTOBJECT_FUNCTION(void,   FuncInSandwich##Suffix,      ((uint8, First, uint8), (InType, Val, InType), (FString, Str, FString)), UE_EMPTY) \
	IMPLEMENT_UDYNAMICDELEGATETESTOBJECT_FUNCTION(void,   ConstFuncInSandwich##Suffix, ((uint8, First, uint8), (InType, Val, InType), (FString, Str, FString)), const) \
	__VA_OPT__( \
		IMPLEMENT_UDYNAMICDELEGATETESTOBJECT_FUNCTION(void, FuncOut##Suffix,              ((__VA_ARGS__&, Val, InType)),                                                 UE_EMPTY) \
		IMPLEMENT_UDYNAMICDELEGATETESTOBJECT_FUNCTION(void, ConstFuncOut##Suffix,         ((__VA_ARGS__&, Val, InType)),                                                 const) \
		IMPLEMENT_UDYNAMICDELEGATETESTOBJECT_FUNCTION(void, FuncOutSandwich##Suffix,      ((uint8, First, uint8), (__VA_ARGS__&, Val, InType), (FString, Str, FString)), UE_EMPTY) \
		IMPLEMENT_UDYNAMICDELEGATETESTOBJECT_FUNCTION(void, ConstFuncOutSandwich##Suffix, ((uint8, First, uint8), (__VA_ARGS__&, Val, InType), (FString, Str, FString)), const) \
	)

IMPLEMENT_UDYNAMICDELEGATETESTOBJECT_FUNCTION_VARIANTS_FOR_TYPE(Int16,        int16,                                      int16)
IMPLEMENT_UDYNAMICDELEGATETESTOBJECT_FUNCTION_VARIANTS_FOR_TYPE(Byte,         uint8,                                      uint8)
IMPLEMENT_UDYNAMICDELEGATETESTOBJECT_FUNCTION_VARIANTS_FOR_TYPE(Int64,        int64,                                      int64)
IMPLEMENT_UDYNAMICDELEGATETESTOBJECT_FUNCTION_VARIANTS_FOR_TYPE(Bool,         bool,                                       bool)
IMPLEMENT_UDYNAMICDELEGATETESTOBJECT_FUNCTION_VARIANTS_FOR_TYPE(Float,        float,                                      float)
IMPLEMENT_UDYNAMICDELEGATETESTOBJECT_FUNCTION_VARIANTS_FOR_TYPE(Double,       double,                                     double)
IMPLEMENT_UDYNAMICDELEGATETESTOBJECT_FUNCTION_VARIANTS_FOR_TYPE(Str,          FString,                                    FString)
IMPLEMENT_UDYNAMICDELEGATETESTOBJECT_FUNCTION_VARIANTS_FOR_TYPE(Name,         FName,                                      FName)
IMPLEMENT_UDYNAMICDELEGATETESTOBJECT_FUNCTION_VARIANTS_FOR_TYPE(Text,         FText,                                      FText)
IMPLEMENT_UDYNAMICDELEGATETESTOBJECT_FUNCTION_VARIANTS_FOR_TYPE(Vector,       FVector,                                    FVector)
IMPLEMENT_UDYNAMICDELEGATETESTOBJECT_FUNCTION_VARIANTS_FOR_TYPE(Struct,       FTestPayloadStruct,                         FTestPayloadStruct)
IMPLEMENT_UDYNAMICDELEGATETESTOBJECT_FUNCTION_VARIANTS_FOR_TYPE(ScopedEnum,   ETestScopedEnum,                            ETestScopedEnum)
IMPLEMENT_UDYNAMICDELEGATETESTOBJECT_FUNCTION_VARIANTS_FOR_TYPE(UnscopedEnum, ETestUnscopedEnum::Type,                    TEnumAsByte<ETestUnscopedEnum::Type>)
IMPLEMENT_UDYNAMICDELEGATETESTOBJECT_FUNCTION_VARIANTS_FOR_TYPE(IntArray,     TArray<int32>,                              TArray<int32>)
IMPLEMENT_UDYNAMICDELEGATETESTOBJECT_FUNCTION_VARIANTS_FOR_TYPE(IntSet,       TSet<int32>,                                TSet<int32>)
IMPLEMENT_UDYNAMICDELEGATETESTOBJECT_FUNCTION_VARIANTS_FOR_TYPE(OptionalInt,  TOptional<int32>,                           TOptional<int32>)
IMPLEMENT_UDYNAMICDELEGATETESTOBJECT_FUNCTION_VARIANTS_FOR_TYPE(WeakObjPtr,   TWeakObjectPtr<UDynamicDelegateTestObject>, TWeakObjectPtr<UDynamicDelegateTestObject>)
IMPLEMENT_UDYNAMICDELEGATETESTOBJECT_FUNCTION_VARIANTS_FOR_TYPE(SoftClassPtr, TSoftClassPtr<UObject>,                     TSoftClassPtr<UObject>)

// These types aren't supported as out parameters
IMPLEMENT_UDYNAMICDELEGATETESTOBJECT_FUNCTION_VARIANTS_FOR_TYPE(RawObjPtr,    UObject*)
IMPLEMENT_UDYNAMICDELEGATETESTOBJECT_FUNCTION_VARIANTS_FOR_TYPE(TestObjPtr,   const UDynamicDelegateTestObject*)

#define IN_VARIABLE_FOR_TYPE(Type) TInOutArgPair<Type>::In

// bCompareAgainstOut selects which side of TInOutArgPair to compare against
// after the delegate has been invoked: 1 means the variable should equal
// TInOutArgPair<Type>::Out (i.e. the delegate target wrote it as an out-param),
// 0 means it should still equal TInOutArgPair<Type>::In (i.e. it's an in-param
// the function shouldn't have modified through the test's local).
#define DEFINE_ARG_VARIABLE(Name, Type, bCompareAgainstOut) auto Name = CopyToOutArg(TInOutArgPair<Type>::In);
#define ARG_VARIABLE_NAME(  Name, Type, bCompareAgainstOut) Name
#define CHECK_ARG_VARIABLE( Name, Type, bCompareAgainstOut) CHECK(TestValuesEqual(Name, UE_IF(bCompareAgainstOut, TInOutArgPair<Type>::Out, TInOutArgPair<Type>::In)));

// Types is a tuple of types used as in-arguments to invoke the delegate.
#define RUN_SINGLE_IN_TEST(DelegateType, bMulticast, FuncName, Types) \
	{ \
		/* Reset the called function name so we can check the correct function was called afterwards */ \
		GCalledFunctionName.Reset(); \
		\
		/* Create and bind delegate to the specified function */ \
		DelegateType Delegate; \
		Delegate.UE_IF(bMulticast, AddDynamic, BindDynamic)(this, &UDynamicDelegateTestObject::FuncName); \
		\
		/* Create arguments and use them to invoke the delegate */ \
		Delegate.UE_IF(bMulticast, Broadcast, Execute)(UE_FOR_EACH_IN_TUPLE_WITH_SEPARATOR(IN_VARIABLE_FOR_TYPE, UE_COMMA, Types)); \
		\
		/* Check the out variables are correct */ \
		CHECK(GCalledFunctionName == UE_STRINGIZE(FuncName)); \
	}

// Types is a tuple of types used as in-arguments to invoke the delegate.
#define RUN_SINGLE_RETVAL_TEST(Type, DelegateType, FuncName, Types) \
	{ \
		/* Reset the called function name so we can check the correct function was called afterwards */ \
		GCalledFunctionName.Reset(); \
		\
		/* Create and bind delegate to the specified function */ \
		DelegateType Delegate; \
		Delegate.BindDynamic(this, &UDynamicDelegateTestObject::FuncName); \
		\
		/* Create arguments and use them to invoke the delegate */ \
		auto RetVal = Delegate.Execute(UE_FOR_EACH_IN_TUPLE_WITH_SEPARATOR(IN_VARIABLE_FOR_TYPE, UE_COMMA, Types)); \
		CHECK(TestValuesEqual(RetVal, TInOutArgPair<Type>::In)); \
		\
		/* Check the out variables are correct */ \
		CHECK(GCalledFunctionName == UE_STRINGIZE(FuncName)); \
	}

// Args is a tuple of (Name, Type, bCompareAgainstOut) tuples used as arguments to invoke the delegate.
#define RUN_SINGLE_OUT_TEST(DelegateType, bMulticast, FuncName, Args) \
	{ \
		/* Reset the called function name so we can check the correct function was called afterwards */ \
		GCalledFunctionName.Reset(); \
		\
		/* Create and bind delegate to the specified function */ \
		DelegateType Delegate; \
		Delegate.UE_IF(bMulticast, AddDynamic, BindDynamic)(this, &UDynamicDelegateTestObject::FuncName); \
		\
		/* Create arguments and use them to invoke the delegate */ \
		UE_FOR_EACH_IN_TUPLE(DEFINE_ARG_VARIABLE, Args) \
		Delegate.UE_IF(bMulticast, Broadcast, Execute)(UE_FOR_EACH_IN_TUPLE_WITH_SEPARATOR(ARG_VARIABLE_NAME, UE_COMMA, Args) ); \
		\
		/* Check the right function was called */ \
		CHECK(GCalledFunctionName == UE_STRINGIZE(FuncName)); \
		\
		/* Check the out variables are correct */ \
		UE_FOR_EACH_IN_TUPLE(CHECK_ARG_VARIABLE, Args) \
	}

// SigTypes is a tuple of types passed at the delegate signature (may be empty).
// PayloadTypes is a tuple of types bound to the delegate as payload args at
// bind time. Concatenated, SigTypes + PayloadTypes must match the bound
// function's signature. Both lists draw from TInOutArgPair<T>::In for values.
#define RUN_SINGLE_PAYLOAD_TEST(DelegateType, bMulticast, FuncName, SigTypes, PayloadTypes) \
	{ \
		/* Reset the called function name so we can check the correct function was called afterwards */ \
		GCalledFunctionName.Reset(); \
		\
		/* Create and bind delegate to the specified function with payload args */ \
		DelegateType Delegate; \
		Delegate.UE_IF(bMulticast, AddDynamic, BindDynamic)(this, &UDynamicDelegateTestObject::FuncName, UE_FOR_EACH_IN_TUPLE_WITH_SEPARATOR(IN_VARIABLE_FOR_TYPE, UE_COMMA, PayloadTypes)); \
		\
		/* Invoke the delegate with the signature args; the payload tail is supplied by the binding */ \
		Delegate.UE_IF(bMulticast, Broadcast, Execute)(UE_FOR_EACH_IN_TUPLE_WITH_SEPARATOR(IN_VARIABLE_FOR_TYPE, UE_COMMA, SigTypes)); \
		\
		/* Check the right function was called */ \
		CHECK(GCalledFunctionName == UE_STRINGIZE(FuncName)); \
	}

// Macro which groups together the return value tests
#define RUN_RETVAL_TESTS(Suffix, Type) \
	RUN_SINGLE_RETVAL_TEST(Type, FTestDDRet##Suffix, FuncRet##Suffix,      ()); \
	RUN_SINGLE_RETVAL_TEST(Type, FTestDDRet##Suffix, ConstFuncRet##Suffix, ());

// Macro which groups together the in-parameter tests
#define RUN_IN_TESTS(Suffix, Type) \
	RUN_SINGLE_IN_TEST(FTestDMDIn##Suffix::FDelegate,         0, FuncIn##Suffix,      (Type)); \
	RUN_SINGLE_IN_TEST(FTestDDIn##Suffix,                     0, FuncIn##Suffix,      (Type)); \
	RUN_SINGLE_IN_TEST(FTestDMDIn##Suffix,                    1, FuncIn##Suffix,      (Type)); \
	RUN_SINGLE_IN_TEST(FTestDMDIn##Suffix::FDelegate,         0, ConstFuncIn##Suffix, (Type)); \
	RUN_SINGLE_IN_TEST(FTestDDIn##Suffix,                     0, ConstFuncIn##Suffix, (Type)); \
	RUN_SINGLE_IN_TEST(FTestDMDIn##Suffix,                    1, ConstFuncIn##Suffix, (Type)); \
	\
	RUN_SINGLE_IN_TEST(FTestDMDInSandwich##Suffix::FDelegate, 0, FuncInSandwich##Suffix,      (uint8, Type, FString)); \
	RUN_SINGLE_IN_TEST(FTestDDInSandwich##Suffix,             0, FuncInSandwich##Suffix,      (uint8, Type, FString)); \
	RUN_SINGLE_IN_TEST(FTestDMDInSandwich##Suffix,            1, FuncInSandwich##Suffix,      (uint8, Type, FString)); \
	RUN_SINGLE_IN_TEST(FTestDMDInSandwich##Suffix::FDelegate, 0, ConstFuncInSandwich##Suffix, (uint8, Type, FString)); \
	RUN_SINGLE_IN_TEST(FTestDDInSandwich##Suffix,             0, ConstFuncInSandwich##Suffix, (uint8, Type, FString)); \
	RUN_SINGLE_IN_TEST(FTestDMDInSandwich##Suffix,            1, ConstFuncInSandwich##Suffix, (uint8, Type, FString));

// Macro which groups together the out-parameter tests
#define RUN_OUT_TESTS(Suffix, Type) \
	RUN_SINGLE_OUT_TEST(FTestDMDOut##Suffix::FDelegate,         0, FuncOut##Suffix,              ((Val, Type, 1))); \
	RUN_SINGLE_OUT_TEST(FTestDDOut##Suffix,                     0, FuncOut##Suffix,              ((Val, Type, 1))); \
	RUN_SINGLE_OUT_TEST(FTestDMDOut##Suffix,                    1, FuncOut##Suffix,              ((Val, Type, 1))); \
	RUN_SINGLE_OUT_TEST(FTestDMDOut##Suffix::FDelegate,         0, ConstFuncOut##Suffix,         ((Val, Type, 1))); \
	RUN_SINGLE_OUT_TEST(FTestDDOut##Suffix,                     0, ConstFuncOut##Suffix,         ((Val, Type, 1))); \
	RUN_SINGLE_OUT_TEST(FTestDMDOut##Suffix,                    1, ConstFuncOut##Suffix,         ((Val, Type, 1))); \
	\
	RUN_SINGLE_OUT_TEST(FTestDMDOutSandwich##Suffix::FDelegate, 0, FuncOutSandwich##Suffix,      ((First, uint8, 0), (Val, Type, 1), (Str, FString, 0))); \
	RUN_SINGLE_OUT_TEST(FTestDDOutSandwich##Suffix,             0, FuncOutSandwich##Suffix,      ((First, uint8, 0), (Val, Type, 1), (Str, FString, 0))); \
	RUN_SINGLE_OUT_TEST(FTestDMDOutSandwich##Suffix,            1, FuncOutSandwich##Suffix,      ((First, uint8, 0), (Val, Type, 1), (Str, FString, 0))); \
	RUN_SINGLE_OUT_TEST(FTestDMDOutSandwich##Suffix::FDelegate, 0, ConstFuncOutSandwich##Suffix, ((First, uint8, 0), (Val, Type, 1), (Str, FString, 0))); \
	RUN_SINGLE_OUT_TEST(FTestDDOutSandwich##Suffix,             0, ConstFuncOutSandwich##Suffix, ((First, uint8, 0), (Val, Type, 1), (Str, FString, 0))); \
	RUN_SINGLE_OUT_TEST(FTestDMDOutSandwich##Suffix,            1, ConstFuncOutSandwich##Suffix, ((First, uint8, 0), (Val, Type, 1), (Str, FString, 0)));

// Macro which groups together the payload tests. Each cell exercises a
// different binding split of the FuncInSandwich<T>(uint8, T, FString) function
// (or FuncIn<T>(T) for the single-arg case) so that combined with the in-tests
// every split point of the sandwich shape is covered per type:
//   #1: () sig + (T) payload, FuncIn<T>
//   #2: () sig + (uint8, T, FString) payload, FuncInSandwich<T>
//   #3: (uint8) sig + (T, FString) payload, FuncInSandwich<T>
//   #4: (uint8, T) sig + (FString) payload, FuncInSandwich<T>
// Gated on UE_USE_DYNAMIC_DELEGATE_PAYLOADS — the underlying BindDynamic
// machinery static_asserts when payloads are passed but the feature is off,
// so the cells must not exist in that build.
#if UE_USE_DYNAMIC_DELEGATE_PAYLOADS
#define RUN_PAYLOAD_TESTS(Suffix, Type) \
	/* Cell #1 */ \
	RUN_SINGLE_PAYLOAD_TEST(FTestDMDPayload0::FDelegate,         0, FuncIn##Suffix,              (), (Type)); \
	RUN_SINGLE_PAYLOAD_TEST(FTestDDPayload0,                     0, FuncIn##Suffix,              (), (Type)); \
	RUN_SINGLE_PAYLOAD_TEST(FTestDMDPayload0,                    1, FuncIn##Suffix,              (), (Type)); \
	RUN_SINGLE_PAYLOAD_TEST(FTestDMDPayload0::FDelegate,         0, ConstFuncIn##Suffix,         (), (Type)); \
	RUN_SINGLE_PAYLOAD_TEST(FTestDDPayload0,                     0, ConstFuncIn##Suffix,         (), (Type)); \
	RUN_SINGLE_PAYLOAD_TEST(FTestDMDPayload0,                    1, ConstFuncIn##Suffix,         (), (Type)); \
	\
	/* Cell #2 */ \
	RUN_SINGLE_PAYLOAD_TEST(FTestDMDPayload0::FDelegate,         0, FuncInSandwich##Suffix,      (), (uint8, Type, FString)); \
	RUN_SINGLE_PAYLOAD_TEST(FTestDDPayload0,                     0, FuncInSandwich##Suffix,      (), (uint8, Type, FString)); \
	RUN_SINGLE_PAYLOAD_TEST(FTestDMDPayload0,                    1, FuncInSandwich##Suffix,      (), (uint8, Type, FString)); \
	RUN_SINGLE_PAYLOAD_TEST(FTestDMDPayload0::FDelegate,         0, ConstFuncInSandwich##Suffix, (), (uint8, Type, FString)); \
	RUN_SINGLE_PAYLOAD_TEST(FTestDDPayload0,                     0, ConstFuncInSandwich##Suffix, (), (uint8, Type, FString)); \
	RUN_SINGLE_PAYLOAD_TEST(FTestDMDPayload0,                    1, ConstFuncInSandwich##Suffix, (), (uint8, Type, FString)); \
	\
	/* Cell #3 */ \
	RUN_SINGLE_PAYLOAD_TEST(FTestDMDPayload1::FDelegate,         0, FuncInSandwich##Suffix,      (uint8), (Type, FString)); \
	RUN_SINGLE_PAYLOAD_TEST(FTestDDPayload1,                     0, FuncInSandwich##Suffix,      (uint8), (Type, FString)); \
	RUN_SINGLE_PAYLOAD_TEST(FTestDMDPayload1,                    1, FuncInSandwich##Suffix,      (uint8), (Type, FString)); \
	RUN_SINGLE_PAYLOAD_TEST(FTestDMDPayload1::FDelegate,         0, ConstFuncInSandwich##Suffix, (uint8), (Type, FString)); \
	RUN_SINGLE_PAYLOAD_TEST(FTestDDPayload1,                     0, ConstFuncInSandwich##Suffix, (uint8), (Type, FString)); \
	RUN_SINGLE_PAYLOAD_TEST(FTestDMDPayload1,                    1, ConstFuncInSandwich##Suffix, (uint8), (Type, FString)); \
	\
	/* Cell #4 */ \
	RUN_SINGLE_PAYLOAD_TEST(FTestDMDPayload2##Suffix::FDelegate, 0, FuncInSandwich##Suffix,      (uint8, Type), (FString)); \
	RUN_SINGLE_PAYLOAD_TEST(FTestDDPayload2##Suffix,             0, FuncInSandwich##Suffix,      (uint8, Type), (FString)); \
	RUN_SINGLE_PAYLOAD_TEST(FTestDMDPayload2##Suffix,            1, FuncInSandwich##Suffix,      (uint8, Type), (FString)); \
	RUN_SINGLE_PAYLOAD_TEST(FTestDMDPayload2##Suffix::FDelegate, 0, ConstFuncInSandwich##Suffix, (uint8, Type), (FString)); \
	RUN_SINGLE_PAYLOAD_TEST(FTestDDPayload2##Suffix,             0, ConstFuncInSandwich##Suffix, (uint8, Type), (FString)); \
	RUN_SINGLE_PAYLOAD_TEST(FTestDMDPayload2##Suffix,            1, ConstFuncInSandwich##Suffix, (uint8, Type), (FString));
#else
#define RUN_PAYLOAD_TESTS(Suffix, Type)
#endif

// Macro which groups together the in, out, return value and payload tests
#define RUN_INOUT_RETVAL_TESTS(Suffix, Type) \
	RUN_IN_TESTS     (Suffix, Type); \
	RUN_OUT_TESTS    (Suffix, Type); \
	RUN_RETVAL_TESTS (Suffix, Type); \
	RUN_PAYLOAD_TESTS(Suffix, Type);

// Macro which groups together the in, return value and payload tests — for types which don't support out parameters
#define RUN_IN_RETVAL_TESTS(Suffix, Type) \
	RUN_IN_TESTS     (Suffix, Type); \
	RUN_RETVAL_TESTS (Suffix, Type); \
	RUN_PAYLOAD_TESTS(Suffix, Type);

// RunTests inlines several hundred test cells via macro expansion. MSVC
// non-Debug builds emit C4883 ("function size suppresses optimizations")
// because the function exceeds the optimizer's size threshold. Optimization
// is irrelevant here — the test runs once at startup — so disable it for
// this function only.
UE_DISABLE_OPTIMIZATION_SHIP
void UDynamicDelegateTestObject::RunTests()
{
	UDynamicDelegateTestObject* TestOut = NewObject<UDynamicDelegateTestObject>();

	// Update ptr args, because they can't be given a reasonable default as a global
	TGuardValue<const UDynamicDelegateTestObject*>          PtrArgGuard         (TInOutArgPair<const UDynamicDelegateTestObject*>::In, this);
	TGuardValue<const UDynamicDelegateTestObject*>          OutPtrArgGuard      (TInOutArgPair<const UDynamicDelegateTestObject*>::Out, TestOut);
	TGuardValue<TWeakObjectPtr<UDynamicDelegateTestObject>> WeakPtrArgGuard     (TInOutArgPair<TWeakObjectPtr<UDynamicDelegateTestObject>>::In, this);
	TGuardValue<TWeakObjectPtr<UDynamicDelegateTestObject>> WeakPtrOutGuard     (TInOutArgPair<TWeakObjectPtr<UDynamicDelegateTestObject>>::Out, TestOut);
	TGuardValue<TSoftClassPtr<UObject>>                     SoftClassPtrArgGuard(TInOutArgPair<TSoftClassPtr<UObject>>::In, UDynamicDelegateTestObject::StaticClass());
	TGuardValue<TSoftClassPtr<UObject>>                     SoftClassPtrOutGuard(TInOutArgPair<TSoftClassPtr<UObject>>::Out, UObject::StaticClass());
	TGuardValue<UObject*>                                   RawObjPtrArgGuard   (TInOutArgPair<UObject*>::In, this);
	TGuardValue<UObject*>                                   RawObjPtrOrgGuard   (TInOutArgPair<UObject*>::Out, TestOut);

	RUN_INOUT_RETVAL_TESTS(Int16,        int16)
	RUN_INOUT_RETVAL_TESTS(Byte,         uint8)
	RUN_INOUT_RETVAL_TESTS(Int64,        int64)
	RUN_INOUT_RETVAL_TESTS(Bool,         bool)
	RUN_INOUT_RETVAL_TESTS(Float,        float)
	RUN_INOUT_RETVAL_TESTS(Double,       double)
	RUN_INOUT_RETVAL_TESTS(Str,          FString)
	RUN_INOUT_RETVAL_TESTS(Name,         FName)
	RUN_INOUT_RETVAL_TESTS(Text,         FText)
	RUN_INOUT_RETVAL_TESTS(Vector,       FVector)
	RUN_INOUT_RETVAL_TESTS(Struct,       FTestPayloadStruct)
	RUN_INOUT_RETVAL_TESTS(ScopedEnum,   ETestScopedEnum)
	RUN_INOUT_RETVAL_TESTS(UnscopedEnum, ETestUnscopedEnum::Type)
	RUN_INOUT_RETVAL_TESTS(IntArray,     TArray<int32>)
	RUN_INOUT_RETVAL_TESTS(IntSet,       TSet<int32>)
	RUN_INOUT_RETVAL_TESTS(OptionalInt,  TOptional<int32>)
	RUN_INOUT_RETVAL_TESTS(WeakObjPtr,   TWeakObjectPtr<UDynamicDelegateTestObject>)
	RUN_INOUT_RETVAL_TESTS(SoftClassPtr, TSoftClassPtr<UObject>)
	RUN_IN_RETVAL_TESTS   (RawObjPtr,    UObject*)
	RUN_IN_RETVAL_TESTS   (TestObjPtr,   const UDynamicDelegateTestObject*)
}
UE_ENABLE_OPTIMIZATION_SHIP

#undef RUN_IN_RETVAL_TESTS
#undef RUN_INOUT_RETVAL_TESTS
#undef RUN_PAYLOAD_TESTS
#undef RUN_OUT_TESTS
#undef RUN_IN_TESTS
#undef RUN_RETVAL_TESTS

#undef RUN_SINGLE_PAYLOAD_TEST
#undef RUN_SINGLE_OUT_TEST
#undef RUN_SINGLE_RETVAL_TEST
#undef RUN_SINGLE_IN_TEST

#undef CHECK_ARG_VARIABLE
#undef ARG_VARIABLE_NAME
#undef DEFINE_ARG_VARIABLE
#undef IN_VARIABLE_FOR_TYPE

#undef IMPLEMENT_UDYNAMICDELEGATETESTOBJECT_FUNCTION_VARIANTS_FOR_TYPE
#undef IMPLEMENT_UDYNAMICDELEGATETESTOBJECT_FUNCTION

#undef UDYNAMICDELEGATETESTOBJECT_WRITE_OUT_FUNCTION_PARAMETER
#undef UDYNAMICDELEGATETESTOBJECT_CHECK_FUNCTION_PARAMETER
#undef UDYNAMICDELEGATETESTOBJECT_FUNCTION_PARAMETER

TEST_CASE_NAMED(DynamicDelegateTest, "UE::CoreUObject::DynamicDelegateTest", "[ApplicationContextMask][SmokeFilter]")
{
	UDynamicDelegateTestObject* TestObj = NewObject<UDynamicDelegateTestObject>();
	TestObj->RunTests();
}

#endif // WITH_TESTS
