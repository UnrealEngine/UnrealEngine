// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Containers/Array.h"
#include "Containers/UnrealString.h"
#include "Misc/Guid.h"
#include "UObject/Class.h"
#include "UObject/NameTypes.h"
#include "UObject/Object.h"
#include "UObject/ObjectMacros.h"
#include "UObject/SoftObjectPath.h"
#include "UObject/SoftObjectPtr.h"
#include "UObject/WeakObjectPtrTemplates.h"

#include "PackageStructuredMetadataTestAsset.generated.h"

#if WITH_TESTS

class FPackageStructuredMetadataContext;

/** Native serializer that registers a custom version. Nested in Desc to verify the version ends up in the package summary, and used as UnsupportedStruct to verify Add rejects it. It borrows FAutomationObjectVersion, a stream version nothing else here uses, without branching on it. */
USTRUCT()
struct FPackageStructuredMetadataTestAssetVersionedDesc
{
	GENERATED_BODY()

	UPROPERTY()
	int32 Value = 0;

	bool Serialize(FArchive& Ar);
};

template<>
struct TStructOpsTypeTraits<FPackageStructuredMetadataTestAssetVersionedDesc> : public TStructOpsTypeTraitsBase2<FPackageStructuredMetadataTestAssetVersionedDesc>
{
	enum
	{
		WithSerializer = true,
	};
};

/** A custom version nothing but this test uses, so no export records it unless the test makes one serialize it. */
struct FPackageStructuredMetadataTestAssetCustomVersion
{
	static const FGuid GUID;
};

/** Native serializer that registers FPackageStructuredMetadataTestAssetCustomVersion. */
USTRUCT()
struct FPackageStructuredMetadataTestAssetOwnVersion
{
	GENERATED_BODY()

	UPROPERTY()
	int32 Value = 0;

	bool Serialize(FArchive& Ar);
};

template<>
struct TStructOpsTypeTraits<FPackageStructuredMetadataTestAssetOwnVersion> : public TStructOpsTypeTraitsBase2<FPackageStructuredMetadataTestAssetOwnVersion>
{
	enum
	{
		WithSerializer = true,
	};
};

/** Payload whose member uses a custom version the asset's export does not, contributed when bAddUnrecordedVersion is set. */
USTRUCT()
struct FPackageStructuredMetadataTestAssetUnrecordedVersion
{
	GENERATED_BODY()

	UPROPERTY()
	FPackageStructuredMetadataTestAssetOwnVersion Nested;
};

/** Plain data the test asset stores as package structured metadata. */
USTRUCT()
struct FPackageStructuredMetadataTestAssetDesc
{
	GENERATED_BODY()

	UPROPERTY()
	int32 Int = 0;

	UPROPERTY()
	FString Str;

	UPROPERTY()
	FSoftObjectPath Path;

	UPROPERTY()
	TArray<FName> Names;

	/** Weak references take a different harvester path than hard ones; both must round-trip through the tables. */
	UPROPERTY()
	TWeakObjectPtr<UObject> WeakRef;

	UPROPERTY()
	TObjectPtr<UObject> HardRef;

	/** A member may have a native serializer; only the payload struct itself may not. */
	UPROPERTY()
	FPackageStructuredMetadataTestAssetVersionedDesc Versioned;

	bool operator==(const FPackageStructuredMetadataTestAssetDesc& Other) const
	{
		return Int == Other.Int && Str == Other.Str && Path == Other.Path && Names == Other.Names
			&& WeakRef == Other.WeakRef && HardRef == Other.HardRef && Versioned.Value == Other.Versioned.Value;
	}
};

/** Second payload struct, so each object contributes more than one entry. */
USTRUCT()
struct FPackageStructuredMetadataTestAssetExtra
{
	GENERATED_BODY()

	UPROPERTY()
	int32 Value = 0;
};

/** Soft, weak and hard references, including inside containers, contributed when bAddReferences is set. */
USTRUCT()
struct FPackageStructuredMetadataTestAssetReferences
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
};

/**
 * The asset the PackageStructuredMetadata save test saves. Contributes Desc and Extra to the package structured metadata unless bAddNothing is set.
 * Add must reject what the other switches add: Desc a second time, or a default instance of UnsupportedStruct; SavePackage must leave
 * out what bAddUnrecordedVersion adds.
 */
UCLASS()
class UPackageStructuredMetadataTestAsset : public UObject
{
	GENERATED_BODY()

public:
	UPROPERTY()
	FPackageStructuredMetadataTestAssetDesc Desc;

	UPROPERTY()
	FPackageStructuredMetadataTestAssetExtra Extra;

	/** Not a property, so only the metadata references its targets: the export itself must not serialize the weak reference. */
	FPackageStructuredMetadataTestAssetReferences References;

	UPROPERTY()
	bool bAddNothing = false;

	UPROPERTY()
	bool bAddDescTwice = false;

	UPROPERTY()
	bool bAddReferences = false;

	UPROPERTY()
	bool bAddUnrecordedVersion = false;

	/** Not a property, so the save never sees the struct as a reference of the asset. */
	const UScriptStruct* UnsupportedStruct = nullptr;

	/** How many of the Adds bAddDescTwice and UnsupportedStruct make Add has rejected. */
	mutable int32 NumRejectedAdds = 0;

#if WITH_EDITORONLY_DATA
	static void GetPackageStructuredMetadata(FPackageStructuredMetadataContext& Context);
#endif
};

#endif // WITH_TESTS
