// Copyright Epic Games, Inc. All Rights Reserved.

#include "VerseDigest.h"

#include "HAL/IConsoleManager.h"
#include "Misc/CoreMisc.h"
#include "UObject/AssetRegistryTagsContext.h"
#include "VerseVM/VVMVerse.h"

static bool bSkipDigestPayloadOnClientLoad = true;
static FAutoConsoleVariableRef CVarSkipDigestPayloadOnClientLoad(
	TEXT("Verse.SkipDigestPayloadOnClientLoad"),
	bSkipDigestPayloadOnClientLoad,
	TEXT("When true, client-only processes step over the bulk of UVerseDigest contents on load instead of deserializing them. Set to false to restore full deserialization on clients."));

void UVerseDigest::Serialize(FArchive& Ar)
{
	Super::Serialize(Ar);

	// The payload is wrapped in a size field so that client-only processes can step over it
	// without deserializing. Offsets only exist on archives that support positioning.
	const bool bCanUseOffsets = Ar.IsPersistent() && Ar.Tell() != INDEX_NONE;

	int64 SkippablePayloadSize = 0;
	const int64 PayloadSizePos = Ar.Tell();
	if (bCanUseOffsets)
	{
		Ar << SkippablePayloadSize;

		if (bSkipDigestPayloadOnClientLoad && Ar.IsLoading() && IsRunningClientOnly() && !IsRunningCommandlet())
		{
			Ar.Seek(Ar.Tell() + SkippablePayloadSize);
			return;
		}
	}

	const int64 PayloadStartPos = Ar.Tell();

	Ar << DigestCode;
	Ar << ManifestCode;

	int32 NumDependencyPackages = DependencyPackages.Num();
	Ar << NumDependencyPackages;
	if (Ar.IsLoading())
	{
		DependencyPackages.SetNum(NumDependencyPackages);
	}
	for (FManifestDependency& DependencyPackage : DependencyPackages)
	{
		Ar << DependencyPackage.Dependency;
	}

	Ar << ClassImports;
	Ar << DigestDependencyPackageNames;

	int32 NumPreloadSets = PreloadableAssets.Num();
	Ar << NumPreloadSets;
	if (Ar.IsLoading())
	{
		PreloadableAssets.SetNum(NumPreloadSets);
	}
	for (FPreloadAssetSet& PreloadSet : PreloadableAssets)
	{
		Ar << PreloadSet.VersePath;
		Ar << PreloadSet.PreloadAssets;
	}

	if (bCanUseOffsets && Ar.IsSaving())
	{
		const int64 PayloadEndPos = Ar.Tell();
		SkippablePayloadSize = PayloadEndPos - PayloadStartPos;
		Ar.Seek(PayloadSizePos);
		Ar << SkippablePayloadSize;
		Ar.Seek(PayloadEndPos);
	}
	else if (bCanUseOffsets && Ar.IsLoading())
	{
		// Extra sanity check that will flag any issues with this in editor builds etc
		ensureMsgf(Ar.Tell() - PayloadStartPos == SkippablePayloadSize,
			TEXT("UVerseDigest payload size mismatch for %s: deserialized %lld bytes but the size field recorded %lld. Client-only processes would skip the wrong amount."),
			*GetPathName(), Ar.Tell() - PayloadStartPos, SkippablePayloadSize);
	}
}

void UVerseDigest::GetAssetRegistryTags(FAssetRegistryTagsContext Context) const
{
	Super::GetAssetRegistryTags(Context);

#if WITH_EDITOR
	Context.AddTag(FAssetRegistryTag(Verse::InternalCodegenAssetRegistryTagName, TEXT("True"), FAssetRegistryTag::TT_Hidden));
#endif
}
