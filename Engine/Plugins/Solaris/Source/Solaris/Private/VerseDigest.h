// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreTypes.h"
#include "UObject/PrimaryAssetId.h"
#include "UObject/SoftObjectPath.h"
#include "VerseDigest.generated.h"

class UVerseDigestEditorOptionalData;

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

	/// The actual part of the digest considered as the payload.
	TArray<uint8> DigestCode;
	TArray<uint8> ManifestCode;
	TArray<FManifestDependency> DependencyPackages;
	TSet<FSoftObjectPath> ClassImports;
	TArray<FName> DigestDependencyPackageNames;
	TArray<FPreloadAssetSet> PreloadableAssets;

	/// Object paths behind PreloadableAssets when the digest was compiled in this process; not serialized.
	/// The compile can run before the AssetRegistry has finished gathering, so cooking re-resolves from these.
	TMap<FString, TSet<FSoftObjectPath>> PreloadableAssetObjectPaths;

	virtual void Serialize(FArchive& Ar) override;
	virtual void PreSave(FObjectPreSaveContext ObjectSaveContext) override;
	virtual void PostLoad() override;

private:
	void RefreshPreloadableAssets();

	SOLARIS_API virtual void GetAssetRegistryTags(FAssetRegistryTagsContext Context) const override;

#if WITH_EDITORONLY_DATA
	UPROPERTY()
	TObjectPtr<UVerseDigestEditorOptionalData> EditorOnlyPayload;
#endif
};

/*
 * Carries a UVerseDigest's payload in the editor-optional segment for the purposes of reducing memory usage.
 * This is not loaded on clients, and servers do not get this created for their respective cooked `UVerseDigest` objects.
 */
UCLASS(Optional, Within=VerseDigest, MinimalAPI, notplaceable, hidedropdown, noteditinlinenew)
class UVerseDigestEditorOptionalData : public UObject
{
	GENERATED_BODY()
public:
	virtual void Serialize(FArchive& Ar) override;
};
