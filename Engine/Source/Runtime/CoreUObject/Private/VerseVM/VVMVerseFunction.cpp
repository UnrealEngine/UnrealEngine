// Copyright Epic Games, Inc. All Rights Reserved.

#include "VerseVM/VVMVerseFunction.h"

UVerseFunction::UVerseFunction(const FObjectInitializer& ObjectInitializer)
	: Super(ObjectInitializer)
{
}

#if WITH_VERSE_VM || defined(__INTELLISENSE__)
void UVerseFunction::AddReferencedObjects(UObject* InThis, FReferenceCollector& Collector)
{
	Super::AddReferencedObjects(InThis, Collector);
	UVerseFunction* This = static_cast<UVerseFunction*>(InThis);
	Collector.AddReferencedVerseValue(This->Callee);
}
#endif
