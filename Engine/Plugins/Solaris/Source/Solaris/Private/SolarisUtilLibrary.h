// Copyright Epic Games, Inc. All Rights Reserved.
#pragma once

#include "UObject/Object.h"

#include "SolarisUtilLibrary.generated.h"

// Forward declarations.
class UVerseClass;

#if WITH_VERSE_BPVM

UCLASS()
class USolarisUtilLibrary : public UObject
{
	GENERATED_BODY()

public:

	UFUNCTION(CustomThunk) static bool IsNonNullObject(UObject* Object);
	UFUNCTION(CustomThunk) static bool HasInterface(UObject* Object, UVerseClass* InterfaceClass);
	UFUNCTION(CustomThunk) static void DynamicCastClassOrInterfaceType(UObject* Object, UVerseClass* TargetType);
	UFUNCTION(CustomThunk) static void CallFunction();
	UFUNCTION(CustomThunk) static void CallFinalFunctionWithContext();

	UFUNCTION(CustomThunk) static void MakeClassVarProxy();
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

	UFUNCTION(CustomThunk) static bool ReferenceIsValid(int64 reference);
	UFUNCTION(CustomThunk) static int64 Addressof(int64 value);
	UFUNCTION(CustomThunk) static int64 Dereference(int64 reference);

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
	DECLARE_FUNCTION(execCallFinalFunctionWithContext);
	DECLARE_FUNCTION(execCallVerseFunctionWithContext);

	DECLARE_FUNCTION(execMakeClassVarProxy);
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

	DECLARE_FUNCTION(execReferenceIsValid);
	DECLARE_FUNCTION(execAddressof);
	DECLARE_FUNCTION(execDereference);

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

	UFUNCTION()
	static void CheckAllocateVar(FName PropertyName);

	UFUNCTION(CustomThunk) static void CheckNativeInitializerConflict(UObject* Self, int64 DataMemberProperty);
	DECLARE_FUNCTION(execCheckNativeInitializerConflict);

private:
	static bool ValidateInternal(FProperty* Property, const void* Data);
};

#endif // WITH_VERSE_BPVM
