// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreTypes.h"
#include "UObject/ObjectMacros.h"
#include "UniversalObjectLocatorFwd.h"
#include "UniversalEntityComponentLocator.generated.h"

USTRUCT()
struct FUniversalEntityComponentLocator
{
	GENERATED_BODY()

	// Should be verse::core_entity_component, but UHT does not support namespaces
	UPROPERTY()
	TObjectPtr<UClass> ComponentType;

	static UE::UniversalObjectLocator::TFragmentTypeHandle<FUniversalEntityComponentLocator> FragmentType;

	friend uint32 GetTypeHash(const FUniversalEntityComponentLocator& A)
	{
		return GetTypeHash(A.ComponentType);
	}

	friend bool operator==(const FUniversalEntityComponentLocator& A, const FUniversalEntityComponentLocator& B)
	{
		return A.ComponentType == B.ComponentType;
	}

	UE::UniversalObjectLocator::FResolveResult Resolve(const UE::UniversalObjectLocator::FResolveParams& Params) const;
	UE::UniversalObjectLocator::FInitializeResult Initialize(const UE::UniversalObjectLocator::FInitializeParams& InitializeParams);

	void ToString(FStringBuilderBase& OutStringBuilder) const;
	UE::UniversalObjectLocator::FParseStringResult TryParseString(FStringView InString, const UE::UniversalObjectLocator::FParseStringParams& Params);

	void PostSerialize(const FArchive& Ar);

	static uint32 ComputePriority(const UObject* Object, const UObject* Context);
};

template<>
struct TStructOpsTypeTraits<FUniversalEntityComponentLocator> : public TStructOpsTypeTraitsBase2<FUniversalEntityComponentLocator>
{
	enum
	{
		WithPostSerialize = true,
		WithIdenticalViaEquality = true,
	};
};
