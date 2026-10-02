// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Concepts/DerivedFrom.h"
#include "CoreMinimal.h"
#include "UObject/GCObject.h"

template <UE::CDerivedFrom<UObject> ObjectType = UObject>
class FGLTFObjectArrayScopeGuard : public FGCObject, public TArray<TObjectPtr<ObjectType>>
{
public:

	FGLTFObjectArrayScopeGuard()
	{
	}

	using TArray<TObjectPtr<ObjectType>>::TArray;

	/** Non-copyable */
	FGLTFObjectArrayScopeGuard(const FGLTFObjectArrayScopeGuard&) = delete;
	FGLTFObjectArrayScopeGuard& operator=(const FGLTFObjectArrayScopeGuard&) = delete;

	virtual void AddReferencedObjects(FReferenceCollector& Collector) override
	{
		Collector.AddReferencedObjects<ObjectType>(*this);
	}

	virtual FString GetReferencerName() const override
	{
		return TEXT("FGLTFObjectArrayScopeGuard");
	}
};
