// Copyright Epic Games, Inc. All Rights Reserved.
#pragma once

#include "BPVerseInteropConversions.h"
#include "UObject/Object.h"
#include "VerseString.h"

#include "SolarisUtilLibrary.generated.h"

// Forward declarations.
class UVerseClass;
class FFieldClass;
class FProperty;
class UFunction;

#if WITH_VERSE_BPVM

UCLASS()
class USolarisUtilLibrary : public UObject
{
	GENERATED_BODY()

public:

	UFUNCTION(CustomThunk) static bool IsNonNullObject(UObject* Object);

	// Conversions at the boundary of reflected UFunction calls, one per scalar row of the conversion table
	// (Verse::BPVerseInterop, BPVerseInteropConversions.h) and way: the bytecode calls the UFunction, which applies the
	// table's conversion. A container row has none; ConvertReflectedContainer copies its elements by the table.
	UFUNCTION() static FString ConvertVerseStringToFString(const verse::string& VerseString) { return Verse::BPVerseInterop::Conversions::VerseStringToFString(VerseString); }
	UFUNCTION() static verse::string ConvertFStringToVerseString(const FString& String) { return Verse::BPVerseInterop::Conversions::FStringToVerseString(String); }
	UFUNCTION() static int64 ConvertI32ToI64(int32 Value) { return Verse::BPVerseInterop::Conversions::I32ToI64(Value); }
	UFUNCTION() static int64 ConvertByteToI64(uint8 Value) { return Verse::BPVerseInterop::Conversions::ByteToI64(Value); }
	UFUNCTION() static int64 ConvertI8ToI64(int8 Value) { return Verse::BPVerseInterop::Conversions::I8ToI64(Value); }
	UFUNCTION() static int32 ConvertByteToI32(uint8 Value) { return Verse::BPVerseInterop::Conversions::ByteToI32(Value); }
	UFUNCTION() static double ConvertF32ToF64(float Value) { return Verse::BPVerseInterop::Conversions::F32ToF64(Value); }
	UFUNCTION() static uint8 ConvertI64ToByte(int64 Value) { return Verse::BPVerseInterop::Conversions::I64ToByte(Value); }
	UFUNCTION() static int8 ConvertI64ToI8(int64 Value) { return Verse::BPVerseInterop::Conversions::I64ToI8(Value); }
	UFUNCTION() static int32 ConvertI64ToI32(int64 Value) { return Verse::BPVerseInterop::Conversions::I64ToI32(Value); }
	UFUNCTION() static uint8 ConvertI32ToByte(int32 Value) { return Verse::BPVerseInterop::Conversions::I32ToByte(Value); }
	UFUNCTION() static float ConvertF64ToF32(double Value) { return Verse::BPVerseInterop::Conversions::F64ToF32(Value); }

	/**
	 * The Convert* UFunction above that the code generator wraps one way of a conversion table row in: UE to Verse when
	 * bToVerse, else Verse to UE. Null for a container or an interface row, which have none: a container is copied by
	 * ConvertReflectedContainer, an interface converted with the VM's own casts (FCodeGenerator::EmitConvertUEToVerse).
	 */
	static UFunction* FindConversionFunction(const Verse::BPVerseInterop::FTypeConversion& Conversion, bool bToVerse);
	UFUNCTION(CustomThunk) static bool HasInterface(UObject* Object, UVerseClass* InterfaceClass);
	UFUNCTION(CustomThunk) static void DynamicCastClassOrInterfaceType(UObject* Object, UVerseClass* TargetType);
	UFUNCTION(CustomThunk) static void CallFunction();
	UFUNCTION(CustomThunk) static void CallFunctionByName(UObject* Object, FName FunctionName);
	UFUNCTION(CustomThunk) static void CallFinalFunctionWithContext();

	UFUNCTION(CustomThunk) static void MakeClassVarProxy();
	UFUNCTION(CustomThunk) static void ReadClassVar();
	UFUNCTION(CustomThunk) static void SetClassVar();
	UFUNCTION(CustomThunk) static void WriteClassVar();
	UFUNCTION(CustomThunk) static void AccessStructMemberViaClassVarProxy();
	UFUNCTION(CustomThunk) static void CallClassVarProxyGetter();
	UFUNCTION(CustomThunk) static void CallClassVarProxySetter();
	UFUNCTION(CustomThunk) static void UnsafeCast();
	UFUNCTION(CustomThunk) static void DidClassVarProxyCallSucceed();
	UFUNCTION(CustomThunk) static void DestroyClassVarProxy();

	UFUNCTION(CustomThunk) static void PredictsGetVarRef();
	UFUNCTION(CustomThunk) static void PredictsGetVarValue();

	UFUNCTION(CustomThunk) static void InstanceFunction(UObject* Object, FName MethodName);

	UFUNCTION(CustomThunk) static bool MakeOptionFromValue(UObject* property, int64 value); // FProperty hidden in UObject pointer
	UFUNCTION(CustomThunk) static int64 MakeUnsetOption();
	UFUNCTION(CustomThunk) static bool IsOptionSet(int64 option); // int64 is a placeholder type for the actual value type
	UFUNCTION(CustomThunk) static int64 GetOptionValue(int64 option); // int64 is a placeholder type for the actual value type
	UFUNCTION(CustomThunk) static int64 ReplaceOptionValue(int64 ResultProperty, int64 Option, int64 Value);
	// A container copied element by element between the UE layout and the Verse one (SolarisReflectedConversion). The
	// source property arrives as EX_PropertyConst and its value is evaluated inline. The destination is a local of the
	// result's type: the result goes to the enclosing EX_Let or parameter when there is one, otherwise into that local,
	// so that a container thunk reading its operand by address finds it either way.
	UFUNCTION(CustomThunk) static int64 ConvertReflectedContainer(UObject* SourceProperty, int64 Destination, int64 Source); // FProperty hidden in UObject pointer; the int64s stand for the two layouts

	UFUNCTION(CustomThunk) static bool ReferenceIsValid(int64 reference);
	UFUNCTION(CustomThunk) static int64 Addressof(int64 value);
	UFUNCTION(CustomThunk) static int64 Dereference(int64 reference);
	UFUNCTION(CustomThunk) static void ResetStruct(int64 value); // Destroys and reinitializes a struct local in place; int64 stands in for the struct type

	UFUNCTION(CustomThunk) static int64 Validate(int64 Property, int64 Value); // Passes through the value, and checks for validity based on the associated property
	
	// Call all the $Block functions in sequence for dynamic archetypes
	UFUNCTION(CustomThunk) static void CallBlockFunctions(UObject* Object, UVerseClass* AncestorType);

	UFUNCTION(CustomThunk) static void DebugReportFunction(const FString FunctionName, const FString Qualifier);
	DECLARE_FUNCTION(execDebugReportFunction);

	UFUNCTION(CustomThunk) static bool CheckFunctionReportCVar();
	DECLARE_FUNCTION(execCheckFunctionReportCVar);

	DECLARE_FUNCTION(execIsNonNullObject);
	DECLARE_FUNCTION(execHasInterface);
	DECLARE_FUNCTION(execDynamicCastClassOrInterfaceType);
	DECLARE_FUNCTION(execCallFunction);
	DECLARE_FUNCTION(execCallFunctionByName);
	DECLARE_FUNCTION(execCallFinalFunctionWithContext);
	DECLARE_FUNCTION(execCallVerseFunctionWithContext);

	DECLARE_FUNCTION(execMakeClassVarProxy);
	DECLARE_FUNCTION(execReadClassVar);
	DECLARE_FUNCTION(execSetClassVar);
	DECLARE_FUNCTION(execAccessStructMemberViaClassVarProxy);
	DECLARE_FUNCTION(execWriteClassVar);
	DECLARE_FUNCTION(execCallClassVarProxyGetter);
	DECLARE_FUNCTION(execCallClassVarProxySetter);
	DECLARE_FUNCTION(execUnsafeCast);
	DECLARE_FUNCTION(execDidClassVarProxyCallSucceed);
	DECLARE_FUNCTION(execDestroyClassVarProxy);

	DECLARE_FUNCTION(execPredictsGetVarRef);
	DECLARE_FUNCTION(execPredictsGetVarValue);

	DECLARE_FUNCTION(execInstanceFunction);

	DECLARE_FUNCTION(execMakeOptionFromValue);
	DECLARE_FUNCTION(execMakeUnsetOption);
	DECLARE_FUNCTION(execIsOptionSet);
	DECLARE_FUNCTION(execGetOptionValue);
	DECLARE_FUNCTION(execReplaceOptionValue);
	DECLARE_FUNCTION(execConvertReflectedContainer);

	DECLARE_FUNCTION(execReferenceIsValid);
	DECLARE_FUNCTION(execAddressof);
	DECLARE_FUNCTION(execDereference);
	DECLARE_FUNCTION(execResetStruct);

	DECLARE_FUNCTION(execValidate);

	DECLARE_FUNCTION(execCallBlockFunctions);

	DECLARE_FUNCTION(execUnboundFunction);

	UFUNCTION(CustomThunk) static void InstantiateObject(UClass* Class, int64 InstancingGraph);
	DECLARE_FUNCTION(execInstantiateObject);

	UFUNCTION(CustomThunk) static void AddPropertyToSubobjectExclusionList(int64 InstancingGraph, int64 Property);
	DECLARE_FUNCTION(execAddPropertyToSubobjectExclusionList);

	UFUNCTION(CustomThunk) static bool ObjectHasNoFlags(UObject* Object, int Flags);
	DECLARE_FUNCTION(execObjectHasNoFlags);

	UFUNCTION()
	static UObject* GetCurrentlyInstantiatedObject();

	/** What a reflected call passes for a hidden WorldContext parameter: the active content scope's world context, null without a scope. */
	UFUNCTION()
	static UObject* GetWorldContext();

	UFUNCTION()
	static void CheckAllocateVar(FName PropertyName);

	UFUNCTION(CustomThunk) static void CheckNativeInitializerConflict(UObject* Self, int64 DataMemberProperty);
	DECLARE_FUNCTION(execCheckNativeInitializerConflict);

	static void FlushCallSiteCaches();

private:
	static bool ValidateInternal(FProperty* Property, const void* Data);
};

#endif // WITH_VERSE_BPVM
