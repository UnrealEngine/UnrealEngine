// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "UObject/Class.h"
#include "UObject/UObjectGlobals.h"

namespace UECodeGen_Private
{

// Helper methods defined in UObjectGlobals.cpp
void ConstructFProperties(UObject* Outer, const FPropertyParamsBase* const* PropertyArray, int32 NumProperties);
#if WITH_METADATA
void AddMetaData(UObject* Object, const FMetaDataPairParam* MetaDataArray, int32 NumMetaData);
#endif

template<typename UEnumClass>
void ConstructUEnumHelper(UEnum*& OutEnum, const FEnumParams& Params)
{
	UObject* (*OuterFunc)() = Params.OuterFunc;

	UObject* Outer = OuterFunc ? OuterFunc() : nullptr;

	if (OutEnum)
	{
		return;
	}

	UEnumClass* NewEnum = new (EC_InternalUseOnlyConstructor, Outer, UTF8_TO_TCHAR(Params.NameUTF8), Params.ObjectFlags) UEnumClass(FObjectInitializer());
	OutEnum = NewEnum;

	TArray<TPair<FName, int64>> EnumNames;
	EnumNames.Reserve(Params.NumEnumerators);
	for (const FEnumeratorParam* Enumerator = Params.EnumeratorParams, *EnumeratorEnd = Enumerator + Params.NumEnumerators; Enumerator != EnumeratorEnd; ++Enumerator)
	{
		EnumNames.Emplace(UTF8_TO_TCHAR(Enumerator->NameUTF8), Enumerator->Value);
	}

	const bool bAddMaxKeyIfMissing = true;
	NewEnum->SetEnums(EnumNames, (UEnum::ECppForm)Params.CppForm, Params.EnumFlags, bAddMaxKeyIfMissing);
	NewEnum->CppType = UTF8_TO_TCHAR(Params.CppTypeUTF8);

	if (Params.DisplayNameFunc)
	{
		NewEnum->SetEnumDisplayNameFn(Params.DisplayNameFunc);
	}

#if WITH_METADATA
	AddMetaData(NewEnum, Params.MetaDataArray, Params.NumMetaData);
#endif
}

template<typename UScriptStructClass>
void ConstructUScriptStructHelper(UScriptStruct*& OutStruct, const FStructParams& Params)
{
	UObject* (*OuterFunc)() = Params.OuterFunc;
	UScriptStruct* (*SuperFunc)() = Params.SuperFunc;
	UScriptStruct::ICppStructOps* (*StructOpsFunc)() = (UScriptStruct::ICppStructOps * (*)())Params.StructOpsFunc;

	UObject* Outer = OuterFunc ? OuterFunc() : nullptr;
	UScriptStruct* Super = SuperFunc ? SuperFunc() : nullptr;
	UScriptStruct::ICppStructOps* StructOps = StructOpsFunc ? StructOpsFunc() : nullptr;

	if (OutStruct)
	{
		return;
	}

	UScriptStructClass* NewStruct = new(EC_InternalUseOnlyConstructor, Outer, UTF8_TO_TCHAR(Params.NameUTF8), Params.ObjectFlags) UScriptStructClass(FObjectInitializer(), Super, StructOps, (EStructFlags)Params.StructFlags, Params.SizeOf, Params.AlignOf);
	OutStruct = NewStruct;

	ConstructFProperties(NewStruct, Params.PropertyArray, Params.NumProperties);
	NewStruct->StaticLink();
#if WITH_METADATA
	AddMetaData(NewStruct, Params.MetaDataArray, Params.NumMetaData);
#endif
}

} // namespace UECodeGen_Private
