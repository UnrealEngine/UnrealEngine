// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Containers/Array.h"
#include "Containers/UnrealString.h"
#include "Misc/Guid.h"
#include "Misc/Optional.h"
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

/** What the IsSaved save query answered: for each of its two cases, once where it answers true and once where it answers false. */
struct FPackageStructuredMetadataTestQueryAnswers
{
	/** Objects of the saved package, answered by the export set: the test asset (an export) and its transient object (not exported). */
	bool bAssetSaved = false;
	bool bTransientSaved = false;
	/** Objects of other packages, answered by the saveable test: the asset's class (native) and a transient object of another package. */
	bool bClassSaved = false;
	bool bOtherPackageTransientSaved = false;
};

/** Native Serialize that registers a custom version (borrows FAutomationObjectVersion): allowed as a member, rejected as a payload. */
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

/** A custom version only this test uses. */
struct FPackageStructuredMetadataTestAssetCustomVersion
{
	static const FGuid GUID;
};

/** Registers FPackageStructuredMetadataTestAssetCustomVersion. */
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

/** Uses a custom version the export does not (bAddUnrecordedVersion). */
USTRUCT()
struct FPackageStructuredMetadataTestAssetUnrecordedVersion
{
	GENERATED_BODY()

	UPROPERTY()
	FPackageStructuredMetadataTestAssetOwnVersion Nested;
};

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

	UPROPERTY()
	TWeakObjectPtr<UObject> WeakRef;

	UPROPERTY()
	TObjectPtr<UObject> HardRef;

	/** A member may have a native Serialize. */
	UPROPERTY()
	FPackageStructuredMetadataTestAssetVersionedDesc Versioned;

	bool operator==(const FPackageStructuredMetadataTestAssetDesc& Other) const
	{
		return Int == Other.Int && Str == Other.Str && Path == Other.Path && Names == Other.Names
			&& WeakRef == Other.WeakRef && HardRef == Other.HardRef && Versioned.Value == Other.Versioned.Value;
	}
};

/** Second payload, so objects have several entries. */
USTRUCT()
struct FPackageStructuredMetadataTestAssetExtra
{
	GENERATED_BODY()

	UPROPERTY()
	int32 Value = 0;
};

/** References of every kind (bAddReferences). */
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

/** Saved by the PackageStructuredMetadata save test: adds Desc and Extra, plus what the switches select. */
UCLASS()
class UPackageStructuredMetadataTestAsset : public UObject
{
	GENERATED_BODY()

public:
	UPROPERTY()
	FPackageStructuredMetadataTestAssetDesc Desc;

	UPROPERTY()
	FPackageStructuredMetadataTestAssetExtra Extra;

	/** Not a property: only the metadata references its targets. */
	FPackageStructuredMetadataTestAssetReferences References;

	UPROPERTY()
	bool bAddNothing = false;

	UPROPERTY()
	bool bAddDescTwice = false;

	UPROPERTY()
	bool bAddReferences = false;

	UPROPERTY()
	bool bAddUnrecordedVersion = false;

	/** Not a property: the save never sees it. */
	const UScriptStruct* UnsupportedStruct = nullptr;

	/** Adds rejected for bAddDescTwice and UnsupportedStruct. */
	mutable int32 NumRejectedAdds = 0;

	/** Records the answers of the save queries in QueryAnswers. */
	UPROPERTY()
	bool bRecordQueries = false;

	/** A transient object of the package, asked about when bRecordQueries. */
	UPROPERTY(Transient)
	TObjectPtr<UObject> QueryTransient;

	/** A transient object of another package, asked about when bRecordQueries. */
	UPROPERTY(Transient)
	TObjectPtr<UObject> QueryOtherPackageTransient;

	/** What the save queries answered (bRecordQueries); unset until a save records them. */
	mutable TOptional<FPackageStructuredMetadataTestQueryAnswers> QueryAnswers;

#if WITH_EDITORONLY_DATA
	static void GetPackageStructuredMetadata(FPackageStructuredMetadataContext& Context);
#endif
};

#endif // WITH_TESTS
