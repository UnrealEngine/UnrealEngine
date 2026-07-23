// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreTypes.h"
#include "UObject/PrimaryAssetId.h"
#include "UObject/SoftObjectPath.h"
#include "VerseDigest.generated.h"

UENUM()
enum class EVerseDigestVariant : uint8
{
	PublicAndEpicInternal = 0,
	PublicOnly = 1,
};

struct FManifestDependency
{
	TArray<uint8> Dependency;
};

struct FPreloadAssetSet
{
	FString VersePath;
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

	// The project this digest belongs to
	// (for determining the local file path of the digest)
	UPROPERTY()
	FString ProjectName;

	UPROPERTY()
	EVerseDigestVariant Variant;

	UPROPERTY()
	uint32 VerseVersion;

	// Deliberately NOT UPROPERTYs - serialized by hand in Serialize, and skipped
	// entirely when loading in a client-only process. Digests feed Verse compilation and
	// cook/staging, which only run in editor, commandlet, or server processes.
	TArray<uint8> DigestCode;
	TArray<uint8> ManifestCode;
	TArray<FManifestDependency> DependencyPackages;
	TSet<FSoftObjectPath> ClassImports;
	TArray<FName> DigestDependencyPackageNames;
	TArray<FPreloadAssetSet> PreloadableAssets;

	virtual void Serialize(FArchive& Ar) override;

private:
	SOLARIS_API virtual void GetAssetRegistryTags(FAssetRegistryTagsContext Context) const override;
};
