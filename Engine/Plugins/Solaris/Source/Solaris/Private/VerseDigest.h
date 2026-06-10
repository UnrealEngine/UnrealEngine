// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreTypes.h"
#include "VerseDigest.generated.h"

UENUM()
enum class EVerseDigestVariant : uint8
{
	PublicAndEpicInternal = 0,
	PublicOnly = 1,
};

USTRUCT()
struct FManifestDependency
{
	GENERATED_BODY()

	UPROPERTY()
	TArray<uint8> Dependency;
};

USTRUCT()
struct FPreloadAssetSet
{
	GENERATED_BODY()

	UPROPERTY()
	FString VersePath;

	UPROPERTY()
	TSet<FPrimaryAssetId> PreloadAssets;
};

/*
 * Container object for a Verse digest source snippet
 */
UCLASS(MinimalAPI, notplaceable, hidedropdown, noteditinlinenew)
class UVerseDigest : public UObject
{
	GENERATED_BODY()

public:

	UPROPERTY()
	TArray<uint8> DigestCode;

	UPROPERTY()
	TArray<uint8> ManifestCode;

	UPROPERTY()
	TArray<FManifestDependency> DependencyPackages;

	UPROPERTY()
	TSet<FSoftObjectPath> ClassImports;

	// The project this digest belongs to
	// (for determining the local file path of the digest)
	UPROPERTY()
	FString ProjectName;

	UPROPERTY()
	EVerseDigestVariant Variant;

	UPROPERTY()
	uint32 VerseVersion;

	UPROPERTY()
	TArray<FName> DigestDependencyPackageNames;

	UPROPERTY()
	TArray<FPreloadAssetSet> PreloadableAssets;
private:
	SOLARIS_API virtual void GetAssetRegistryTags(FAssetRegistryTagsContext Context) const override;
};
