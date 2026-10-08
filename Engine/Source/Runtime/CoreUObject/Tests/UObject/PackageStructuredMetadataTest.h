// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Containers/Array.h"
#include "Containers/UnrealString.h"
#include "CoreTypes.h"
#include "Math/Transform.h"
#include "Misc/Guid.h"
#include "UObject/Class.h"
#include "UObject/NameTypes.h"
#include "UObject/Object.h"
#include "UObject/ObjectMacros.h"
#include "UObject/SoftObjectPath.h"
#include "UObject/SoftObjectPtr.h"
#include "UObject/TopLevelAssetPath.h"
#include "UObject/WeakObjectPtrTemplates.h"

#include "PackageStructuredMetadataTest.generated.h"

#if WITH_TESTS

class FPackageStructuredMetadataContext;

USTRUCT()
struct FPackageStructuredMetadataTestStructA
{
	GENERATED_BODY()

	UPROPERTY()
	int32 Int = 0;

	UPROPERTY()
	FString Str;

	UPROPERTY()
	FName Name;

	UPROPERTY()
	FSoftObjectPath Path;

	UPROPERTY()
	TArray<float> Floats;

	UPROPERTY()
	TObjectPtr<UObject> ObjectRef;

	UPROPERTY()
	TWeakObjectPtr<UObject> WeakRef;

	bool operator==(const FPackageStructuredMetadataTestStructA& Other) const
	{
		return Int == Other.Int && Str == Other.Str && Name == Other.Name && Path == Other.Path && Floats == Other.Floats
			&& ObjectRef == Other.ObjectRef && WeakRef == Other.WeakRef;
	}
};

USTRUCT()
struct FPackageStructuredMetadataTestStructB
{
	GENERATED_BODY()

	UPROPERTY()
	FTransform Transform;
};

/** Native serializer that registers a custom version, nested in FPackageStructuredMetadataTestStructC to verify payload custom versions reach the writer. It borrows FAutomationObjectVersion, a stream version nothing else here uses, without branching on it. */
USTRUCT()
struct FPackageStructuredMetadataTestVersionedStruct
{
	GENERATED_BODY()

	UPROPERTY()
	int32 Value = 0;

	bool Serialize(FArchive& Ar);
};

template<>
struct TStructOpsTypeTraits<FPackageStructuredMetadataTestVersionedStruct> : public TStructOpsTypeTraitsBase2<FPackageStructuredMetadataTestVersionedStruct>
{
	enum
	{
		WithSerializer = true,
	};
};

/** The kinds of reference a payload can hold, including references inside a container (TLazyObjectPtr is deprecated). */
USTRUCT()
struct FPackageStructuredMetadataTestReferences
{
	GENERATED_BODY()

	UPROPERTY()
	FSoftObjectPath SoftPath;

	UPROPERTY()
	TSoftObjectPtr<UObject> SoftPtr;

	UPROPERTY()
	TSoftClassPtr<UObject> SoftClass;

	UPROPERTY()
	TArray<FSoftObjectPath> SoftPaths;

	UPROPERTY()
	TWeakObjectPtr<UObject> WeakRef;

	UPROPERTY()
	TArray<TObjectPtr<UObject>> HardRefs;

	/** Names, one with an instance number, and an asset path made of names: all go through the name map. */
	UPROPERTY()
	TArray<FName> Names;

	UPROPERTY()
	FTopLevelAssetPath AssetPath;
};

/** A payload struct may not have a native Serialize, but its members may. */
USTRUCT()
struct FPackageStructuredMetadataTestStructC
{
	GENERATED_BODY()

	UPROPERTY()
	FPackageStructuredMetadataTestVersionedStruct Versioned;
};

UCLASS()
class UPackageStructuredMetadataTestObject : public UObject
{
	GENERATED_BODY()

public:
	UPROPERTY()
	FPackageStructuredMetadataTestStructA A;

	UPROPERTY()
	FPackageStructuredMetadataTestStructB B;

	UPROPERTY()
	FPackageStructuredMetadataTestStructC C;

	UPROPERTY()
	bool bAddNothing = false;

#if WITH_EDITORONLY_DATA
	static void GetPackageStructuredMetadata(FPackageStructuredMetadataContext& Context);
#endif
};

#endif // WITH_TESTS
