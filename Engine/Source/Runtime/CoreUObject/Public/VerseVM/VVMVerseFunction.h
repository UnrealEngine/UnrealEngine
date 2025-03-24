// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "UObject/Class.h"
#include "VerseVM/VVMValue.h"
#include "VerseVM/VVMWriteBarrier.h"

#include "VVMVerseFunction.generated.h"

// A UFunction wrapper for a VerseVM callee (VFunction or VNativeFunction)
UCLASS(MinimalAPI)
class UVerseFunction : public UFunction
{
	GENERATED_BODY()

public:
	COREUOBJECT_API explicit UVerseFunction(const FObjectInitializer& ObjectInitializer);
	COREUOBJECT_API explicit UVerseFunction(const FObjectInitializer& ObjectInitializer, UFunction* InSuperFunction, EFunctionFlags InFunctionFlags = FUNC_None, SIZE_T ParamsSize = 0);

	// The alternate name is used between the native function declaration and the expected verse name
	FName AlternateName;

#if WITH_VERSE_VM || defined(__INTELLISENSE__)
	static void AddReferencedObjects(UObject* InThis, FReferenceCollector& Collector);

	Verse::TWriteBarrier<Verse::VValue> Callee;
#endif
};
