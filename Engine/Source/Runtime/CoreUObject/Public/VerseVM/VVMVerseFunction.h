// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "UObject/Class.h"
#include "VerseVM/VVMValue.h"
#include "VerseVM/VVMWriteBarrier.h"

#include "VVMVerseFunction.generated.h"

// A UFunction wrapper for a VerseVM callee (VFunction or VNativeFunction)
UCLASS()
class COREUOBJECT_API UVerseFunction : public UFunction
{
	GENERATED_BODY()

public:
	UVerseFunction(const FObjectInitializer& ObjectInitializer);

#if WITH_VERSE_VM || defined(__INTELLISENSE__)
	static void AddReferencedObjects(UObject* InThis, FReferenceCollector& Collector);

	Verse::TWriteBarrier<Verse::VValue> Callee;
#endif
};
