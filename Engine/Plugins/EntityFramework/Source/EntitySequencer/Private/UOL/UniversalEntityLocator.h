// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreTypes.h"
#include "UObject/ObjectMacros.h"
#include "UniversalObjectLocator.h"
#include "UniversalEntityLocator.generated.h"

USTRUCT()
struct FUniversalEntityLocator
{
	GENERATED_BODY()

#if WITH_EDITORONLY_DATA
	UPROPERTY()
	FSoftObjectPath FullPath;
#endif

	UPROPERTY()
	FString RelativePath;

	static UE::UniversalObjectLocator::TFragmentTypeHandle<FUniversalEntityLocator> FragmentType;

	friend uint32 GetTypeHash(const FUniversalEntityLocator& A)
	{
		return GetTypeHash(A.RelativePath);
	}

	friend bool operator==(const FUniversalEntityLocator& A, const FUniversalEntityLocator& B)
	{
		return A.RelativePath == B.RelativePath;
	}

	UE::UniversalObjectLocator::FResolveResult Resolve(const UE::UniversalObjectLocator::FResolveParams& Params) const;
	UE::UniversalObjectLocator::FInitializeResult Initialize(const UE::UniversalObjectLocator::FInitializeParams& InitializeParams);

	void ToString(FStringBuilderBase& OutStringBuilder) const;
	UE::UniversalObjectLocator::FParseStringResult TryParseString(FStringView InString, const UE::UniversalObjectLocator::FParseStringParams& Params);

	void PostSerialize(const FArchive& Ar);

	static uint32 ComputePriority(const UObject* Object, const UObject* Context);
};

template<>
struct TStructOpsTypeTraits<FUniversalEntityLocator> : public TStructOpsTypeTraitsBase2<FUniversalEntityLocator>
{
	enum
	{
		WithPostSerialize        = true,
		WithIdenticalViaEquality = true,
	};
};