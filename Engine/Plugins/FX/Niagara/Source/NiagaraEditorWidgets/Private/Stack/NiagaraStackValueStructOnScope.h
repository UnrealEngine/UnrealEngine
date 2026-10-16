// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "StructUtils/InstancedStruct.h"
#include "UObject/GCObject.h"
#include "UObject/StructOnScope.h"

/** Keeps a Details view's snapshot alive even after its stack widget replaces the displayed value.
 * The snapshot's type and allocation must remain fixed for this adapter's lifetime. */
class FNiagaraStackValueStructOnScope final : public FStructOnScope, public FGCObject
{
public:
	explicit FNiagaraStackValueStructOnScope(TSharedRef<FInstancedStruct> InValue)
		: FStructOnScope(InValue->GetScriptStruct(), InValue->GetMutableMemory())
		, Value(MoveTemp(InValue))
	{
	}

	virtual void AddReferencedObjects(FReferenceCollector& Collector) override
	{
		Value->AddStructReferencedObjects(Collector);
	}

	virtual FString GetReferencerName() const override
	{
		return TEXT("FNiagaraStackValueStructOnScope");
	}

private:
	TSharedRef<FInstancedStruct> Value;
};
