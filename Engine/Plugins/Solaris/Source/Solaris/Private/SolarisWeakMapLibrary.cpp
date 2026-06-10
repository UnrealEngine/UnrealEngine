// Copyright Epic Games, Inc. All Rights Reserved.

#include "SolarisWeakMapLibrary.h"

#include "Containers/Map.h"
#include "PropertyReference.h"
#include "UObject/PropertyOptional.h"

#include "VerseClassVarProxy.h"
#include "VerseVM/VVMRuntimeError.h"
#include "VerseStm.h"
#include "VersePersistentVarWeakMapKey.h"

#include "ISolarisModule.h"
#include "VerseVM/VVMPersistence.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(SolarisWeakMapLibrary)

static FString StepStringConst(FFrame& Stack)
{
	// Retrieve the Verse path
	check(*Stack.Code == EX_StringConst);
	++Stack.Code;

	std::size_t ByteLen = 0;
	const uint8* StringStart = Stack.Code;

	while (*Stack.Code != '\0')
	{
		++ByteLen;
		++Stack.Code;
	}
	++Stack.Code; // Skip null terminator

	return FString::ConstructFromPtrSize(reinterpret_cast<const char*>(StringStart), ByteLen);
}

namespace
{
struct FMapReference
{
	const FMapProperty* Property;
	void* Address;
};
}

static FMapReference StepMap(FFrame& Stack)
{
	Stack.MostRecentProperty = nullptr;
	Stack.StepCompiledIn<FMapProperty>(nullptr);
	void* MapAddress = Stack.MostRecentPropertyAddress;
	FMapProperty* MapProperty = CastField<FMapProperty>(Stack.MostRecentProperty);
	return {MapProperty, MapAddress};
}

static FDefaultConstructedPropertyElement StepKey(FFrame& Stack, const FMapProperty* MapProperty)
{
	FDefaultConstructedPropertyElement KeyElement(MapProperty->KeyProp);
	void* KeyAddress = KeyElement.GetObjAddress();
	Stack.Step(Stack.Object, KeyAddress);
	return KeyElement;
}

static void CallImpl(FFrame& Stack, const FMapProperty* MapProperty, void* Map, void* Key, void* Result)
{
	check(Result);
	FScriptMapHelper MapHelper(MapProperty, Map);
	FOptionalPropertyLayout ResultLayout(MapProperty->ValueProp);

#if WITH_VERSE_BPVM
	if (auto* Proxy = CVerseClassVarProxy::FindProxyOf(Map))
	{
		Proxy->AppendArg(MapProperty->KeyProp, Key);
		Proxy->SetResultTypeOptionOf(MapProperty->ValueProp);
		Stack.MostRecentPropertyAddress = Proxy->GetResultAddress();

		void* ResultValuePointer = ResultLayout.MarkSetAndGetInitializedValuePointerToReplace(Proxy->GetResultAddress());
		MapProperty->ValueProp->InitializeValue(ResultValuePointer);
		Proxy->MapTo(Result);
		void* OutValuePointer = ResultLayout.MarkSetAndGetInitializedValuePointerToReplace(Result);
		MapProperty->ValueProp->CopySingleValue(OutValuePointer, ResultValuePointer);
		return;
	}
#endif

	if (uint8* Value = MapHelper.FindValueFromHash(Key))
	{
		void* ResultValue = ResultLayout.MarkSetAndGetInitializedValuePointerToReplace(Result);
		MapProperty->ValueProp->CopySingleValue(ResultValue, Value);
	}
	else
	{
		ResultLayout.MarkUnset(Result);
	}
}

static void RefCallImpl(FFrame& Stack, const FMapProperty* MapProperty, void* Map, void* Key, void* Result)
{
	check(Result)
	FScriptMapHelper MapHelper(MapProperty, Map);
	FReferencePropertyHelper ResultHelper;

#if WITH_VERSE_BPVM
	if (auto* Proxy = CVerseClassVarProxy::FindProxyOf(Map))
	{
		Proxy->AppendArg(MapProperty->KeyProp, Key);
		Proxy->SetResultTypeReferenceTo(MapProperty->ValueProp);
		Stack.MostRecentPropertyAddress = Proxy->GetResultAddress();

		Proxy->MapTo(Result);
		ResultHelper.Set(Result, MapProperty->ValueProp, Stack.MostRecentPropertyAddress);

		return;
	}
#endif

	uint8* Value = MapHelper.FindValueFromHash(Key);
	Stack.MostRecentPropertyAddress = Value;
	ResultHelper.Set(Result, MapProperty->ValueProp, Value);
}

static void CompletelyAssignedRefCallImpl(FFrame& Stack, const FMapProperty* MapProperty, void* Map, void* Key, void* Result)
{
	FScriptMapHelper MapHelper(MapProperty, Map);
	FReferencePropertyHelper ResultHelper;

#if WITH_VERSE_BPVM
	if (auto* Proxy = CVerseClassVarProxy::FindProxyOf(Map))
	{
		Proxy->AppendArg(MapProperty->KeyProp, Key);
		Proxy->SetResultTypeReferenceTo(MapProperty->ValueProp);
		Stack.MostRecentPropertyAddress = Proxy->GetResultAddress();

		Proxy->MapTo(Result);
		ResultHelper.Set(Result, MapProperty->ValueProp, Stack.MostRecentPropertyAddress);

		return;
	}
#endif

	void* Value = MapHelper.FindValueFromHash(Key);
	if (!Value)
	{
		Value = MapHelper.FindOrAdd(Key);
		Verse::Stm::MapPropertyAdd(MapProperty, Map, Key, Stack.Node == MapProperty->Owner.ToUObject());
	}
	Stack.MostRecentPropertyAddress = reinterpret_cast<uint8*>(Value);
	ResultHelper.Set(Result, MapProperty->ValueProp, Value);
}

DEFINE_FUNCTION(USolarisWeakMapLibrary::execType)
{
	UClass* KeyType;
	Stack.StepCompiledIn(&KeyType, FProperty::StaticClass());
	UClass* ValueType;
	Stack.StepCompiledIn(&ValueType, FProperty::StaticClass());
	P_FINISH;

	P_NATIVE_BEGIN;
	*static_cast<UClass**>(RESULT_PARAM) = nullptr;
	P_NATIVE_END;
}

DEFINE_FUNCTION(USolarisWeakMapLibrary::execCall)
{
	FMapReference Map = StepMap(Stack);
	if (!Map.Property)
	{
		check(Stack.bAbortingExecution);
		Stack.bArrayContextFailed = true;
		return;
	}
	FDefaultConstructedPropertyElement KeyElement = StepKey(Stack, Map.Property);
	P_FINISH;

	P_NATIVE_BEGIN;
	CallImpl(Stack, Map.Property, Map.Address, KeyElement.GetObjAddress(), RESULT_PARAM);
	P_NATIVE_END;
}

DEFINE_FUNCTION(USolarisWeakMapLibrary::execRefCall)
{
	FMapReference Map = StepMap(Stack);
	if (!Map.Property)
	{
		check(Stack.bAbortingExecution);
		Stack.bArrayContextFailed = true;
		return;
	}
	FDefaultConstructedPropertyElement KeyElement = StepKey(Stack, Map.Property);
	P_FINISH;

	P_NATIVE_BEGIN;
	RefCallImpl(Stack, Map.Property, Map.Address, KeyElement.GetObjAddress(), RESULT_PARAM);
	P_NATIVE_END;
}

DEFINE_FUNCTION(USolarisWeakMapLibrary::execCompletelyAssignedRefCall)
{
	FMapReference Map = StepMap(Stack);
	if (!Map.Property)
	{
		check(Stack.bAbortingExecution);
		Stack.bArrayContextFailed = true;
		return;
	}
	FDefaultConstructedPropertyElement KeyElement = StepKey(Stack, Map.Property);
	P_FINISH;

	P_NATIVE_BEGIN;
	CompletelyAssignedRefCallImpl(Stack, Map.Property, Map.Address, KeyElement.GetObjAddress(), RESULT_PARAM);
	P_NATIVE_END;
}

DEFINE_FUNCTION(USolarisWeakMapLibrary::execPersistentVarCall)
{
	FMapReference Map = StepMap(Stack);
	if (!Map.Property)
	{
		check(Stack.bAbortingExecution);
		Stack.bArrayContextFailed = true;
		return;
	}
	UObject* KeyObj = nullptr;
	Stack.StepCompiledIn<FObjectProperty>(&KeyObj);
	P_FINISH;

	P_NATIVE_BEGIN;
	IVersePersistentVarWeakMapKey* Key = Cast<IVersePersistentVarWeakMapKey>(KeyObj);
	if (Key && Key->IsValidWeakMapKey())
	{
		CallImpl(Stack, Map.Property, Map.Address, &KeyObj, RESULT_PARAM);
	}
	else
	{
		RAISE_VERSE_RUNTIME_ERROR_CODE(Verse::ERuntimeDiagnostic::ErrRuntime_WeakMapInvalidKey);
	}
	P_NATIVE_END;
}

DEFINE_FUNCTION(USolarisWeakMapLibrary::execPersistentVarRefCall)
{
	FString VersePath = StepStringConst(Stack);
	FString RelativeVersePath = StepStringConst(Stack);
	FMapReference Map = StepMap(Stack);
	if (!Map.Property)
	{
		check(Stack.bAbortingExecution);
		Stack.bArrayContextFailed = true;
		return;
	}
	UObject* KeyObj = nullptr;
	Stack.StepCompiledIn<FObjectProperty>(&KeyObj);
	P_FINISH;

	P_NATIVE_BEGIN;
	IVersePersistentVarWeakMapKey* Key = Cast<IVersePersistentVarWeakMapKey>(KeyObj);
	if (Key && Key->IsValidWeakMapKey())
	{
		RefCallImpl(Stack, Map.Property, Map.Address, &KeyObj, RESULT_PARAM);
		Verse::Stm::PersistentVarUpdated(VersePath, RelativeVersePath, Map.Property, Map.Address, KeyObj);
	}
	else
	{
		RAISE_VERSE_RUNTIME_ERROR_CODE(Verse::ERuntimeDiagnostic::ErrRuntime_WeakMapInvalidKey);
	}
	P_NATIVE_END;
}

DEFINE_FUNCTION(USolarisWeakMapLibrary::execCompletelyAssignedPersistentVarRefCall)
{
	FString VersePath = StepStringConst(Stack);
	FString RelativeVersePath = StepStringConst(Stack);
	FMapReference Map = StepMap(Stack);
	if (!Map.Property)
	{
		check(Stack.bAbortingExecution);
		Stack.bArrayContextFailed = true;
		return;
	}
	UObject* KeyObj = nullptr;
	Stack.StepCompiledIn<FObjectProperty>(&KeyObj);
	P_FINISH;

	P_NATIVE_BEGIN;
	IVersePersistentVarWeakMapKey* Key = Cast<IVersePersistentVarWeakMapKey>(KeyObj);
	if (Key && Key->IsValidWeakMapKey())
	{
		CompletelyAssignedRefCallImpl(Stack, Map.Property, Map.Address, &KeyObj, RESULT_PARAM);
		Verse::Stm::PersistentVarUpdated(VersePath, RelativeVersePath, Map.Property, Map.Address, KeyObj);
	}
	else
	{
		RAISE_VERSE_RUNTIME_ERROR_CODE(Verse::ERuntimeDiagnostic::ErrRuntime_WeakMapInvalidKey);
	}
	P_NATIVE_END;
}

DEFINE_FUNCTION(USolarisWeakMapLibrary::execFitsInPlayerMap)
{
#if WITH_VERSE_BPVM
	Stack.MostRecentProperty = nullptr;
	Stack.StepCompiledIn<FProperty>(nullptr);
	void* Address = Stack.MostRecentPropertyAddress;
	FProperty* Property = Stack.MostRecentProperty;
	P_FINISH;

	P_NATIVE_BEGIN;
	const Verse::IVersePersistence::TPersistablePredicateVM& PersistablePredicate = ISolarisModule::Get().GetPersistence()->GetPersistablePredicate();
	if (!PersistablePredicate)
	{
		RAISE_VERSE_RUNTIME_ERROR(Verse::ERuntimeDiagnostic::ErrRuntime_NativeInternal, "`FitsInPlayerMap` is unavailable.");
	}
	else
	{
		FOptionalPropertyLayout ResultLayout(Property);
		if (PersistablePredicate(Property, Address))
		{
			void* ResultValue = ResultLayout.MarkSetAndGetInitializedValuePointerToReplace(RESULT_PARAM);
			Property->CopySingleValue(ResultValue, Address);
		}
		else
		{
			ResultLayout.MarkUnset(RESULT_PARAM);
		}
	}
	P_NATIVE_END;
#else
	RAISE_VERSE_RUNTIME_ERROR(Verse::ERuntimeDiagnostic::ErrRuntime_NativeInternal, "`FitsInPlayerMap` is unavailable.");
#endif
}
