// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Provenance/Read/ReadManifestsC2PA.h"

#include "Templates/UnrealTemplate.h"

#if WITH_C2PA

#include "C2pa/KeyConstantsC2PA.h"
#include "C2pa/Store/WorkingStoreJsonUtils.h"
#include "Dom/JsonObject.h"
#include "Provenance/Read/Json/GenericManifestJsonReaderC2PA.h"
#include "Provenance/Read/Json/UnrealManifestJsonReaderC2PA.h"
#include "Dom/JsonValue.h"
#include "LogProvenanceC2PA.h"
#include "Provenance/Store/ManifestStoreSourceC2PA.h"

namespace UE::ProvenanceC2PA::ReadManifestsDetail
{
/**
 * @return Whether Unreal produced the manifest, and so whether what it records follows conventions of ours.
 *
 * Decided by the claim generator, which every manifest names and which is the one thing a manifest is obliged to say
 * about what wrote it. Not by looking for a key of ours: a manifest of ours that happens to record nothing but a
 * conversion carries none, and is still ours.
 */
static bool IsUnrealGenerated(const TSharedPtr<FJsonObject>& InManifest)
{
	return InManifest
		&& WorkingStoreJsonUtils::FindClaimGeneratorInfo(*InManifest, Keys::Unreal::ClaimGeneratorName).IsValid();
}

/** @return Which of InLabels the store names as its current version, or INDEX_NONE. */
static int32 FindActiveManifestIndex(const FJsonObject& InStore, const TArray<FString>& InLabels)
{
	const FString ActiveLabel = WorkingStoreJsonUtils::FindActiveManifestLabel(InStore);
	if (ActiveLabel.IsEmpty())
	{
		return INDEX_NONE;
	}

	const int32 Index = ReadManifests::FindManifestIndex(InLabels, ActiveLabel);
	if (Index == INDEX_NONE)
	{
		// The store names a current version it does not itself hold, so it is malformed. Worth reporting: everything it
		// does hold is history with nothing to be history relative to.
		UE_LOGF(LogProvenanceC2PA, Warning, "This provenance names '%ls' as its current version, which it does not hold.", *ActiveLabel);
	}

	return Index;
}

/** @return For each action of InReader, the label of the manifest each ingredient carries, in GetIngredients order. */
static TArray<TArray<FString>> ReadIngredientManifestLabels(const FGenericManifestJsonReaderC2PA& InReader)
{
	const int32 NumActions = InReader.NumActions();

	TArray<TArray<FString>> PerAction;
	PerAction.Reserve(NumActions);
	for (int32 ActionIndex = 0; ActionIndex < NumActions; ++ActionIndex)
	{
		PerAction.Add(InReader.GetIngredientManifestLabels(ActionIndex));
	}

	return PerAction;
}

/** @return The claim thumbnail the manifest JSON names, or an empty reference if it names none. */
static FThumbnailRefC2PA ReadThumbnailRef(const FJsonObject& InManifest)
{
	FThumbnailRefC2PA Ref;

	const TSharedPtr<FJsonObject>* Thumbnail = nullptr;
	if (InManifest.TryGetObjectField(TEXT("thumbnail"), Thumbnail) && Thumbnail && *Thumbnail)
	{
		(*Thumbnail)->TryGetStringField(TEXT("format"), Ref.MimeType);
		(*Thumbnail)->TryGetStringField(TEXT("identifier"), Ref.Identifier);
	}

	return Ref;
}
}

namespace UE::ProvenanceC2PA::ReadManifests
{
FReadManifestsC2PA BuildManifests(TSharedPtr<FJsonObject> InStore, const FManifestStoreSourceC2PA& InSource)
{
	FReadManifestsC2PA Built;
	Built.Store = MoveTemp(InStore);
	if (!Built.Store)
	{
		return Built;
	}

	const TSharedRef<const FManifestStoreSourceC2PA> Source = MakeShared<FManifestStoreSourceC2PA>(InSource);

	const TArray<WorkingStoreJsonUtils::FStoreManifestC2PA> AllManifests = WorkingStoreJsonUtils::FindAllManifests(*Built.Store);
	Built.GenericReaders.Reserve(AllManifests.Num());
	Built.UnrealReaders.Reserve(AllManifests.Num());
	Built.Labels.Reserve(AllManifests.Num());
	Built.ParentLabels.Reserve(AllManifests.Num());
	Built.IngredientManifestLabels.Reserve(AllManifests.Num());
	Built.Sources.Reserve(AllManifests.Num());
	Built.ThumbnailRefs.Reserve(AllManifests.Num());
	for (const WorkingStoreJsonUtils::FStoreManifestC2PA& StoreManifest : AllManifests)
	{
		TUniquePtr<FGenericManifestJsonReaderC2PA> GenericReader = MakeUnique<FGenericManifestJsonReaderC2PA>(StoreManifest.Manifest);
		Built.IngredientManifestLabels.Add(ReadManifestsDetail::ReadIngredientManifestLabels(*GenericReader));
		Built.GenericReaders.Add(MoveTemp(GenericReader));

		// Decided once here rather than asked of every call, and decided by the claim generator: a manifest naming Unreal
		// as what produced it is the only one whose conventions the Unreal reader can rely on.
		Built.UnrealReaders.Add(ReadManifestsDetail::IsUnrealGenerated(StoreManifest.Manifest)
			? MakeUnique<FUnrealManifestJsonReaderC2PA>(StoreManifest.Manifest, InSource)
			: nullptr);

		Built.Labels.Add(StoreManifest.Label);
		Built.ParentLabels.Add(ReadManifests::FindParentManifestLabel(*StoreManifest.Manifest));
		Built.Sources.Add(Source);
		Built.ThumbnailRefs.Add(ReadManifestsDetail::ReadThumbnailRef(*StoreManifest.Manifest));
	}

	// After the labels, so that the indices they produce address the list that now exists.
	ResolveParentIndices(Built);

	Built.ActiveIndex = ReadManifestsDetail::FindActiveManifestIndex(*Built.Store, Built.Labels);
	return Built;
}

FString FindParentManifestLabel(const FJsonObject& InManifest)
{
	const TArray<TSharedPtr<FJsonValue>>* Ingredients = nullptr;
	if (!InManifest.TryGetArrayField(TEXT("ingredients"), Ingredients))
	{
		return FString();
	}

	for (const TSharedPtr<FJsonValue>& Ingredient : *Ingredients)
	{
		const TSharedPtr<FJsonObject>* IngredientObject = nullptr;
		FString Relationship;
		if (!Ingredient || !Ingredient->TryGetObject(IngredientObject)
			|| !(*IngredientObject)->TryGetStringField(TEXT("relationship"), Relationship)
			|| !Relationship.Equals(Keys::Standard::Ingredients::ParentRelationship, ESearchCase::CaseSensitive))
		{
			continue;
		}

		// Empty where the parent carried no manifest of its own, which is an ingredient we know of but no version we hold.
		FString ParentLabel;
		(*IngredientObject)->TryGetStringField(TEXT("active_manifest"), ParentLabel);
		return ParentLabel;
	}

	return FString();
}
}

#endif // WITH_C2PA

namespace UE::ProvenanceC2PA::ReadManifests
{
int32 FindManifestIndex(const TArray<FString>& InLabels, const FString& InLabel)
{
	if (InLabel.IsEmpty())
	{
		return INDEX_NONE;
	}

	return InLabels.IndexOfByPredicate([&InLabel](const FString& InCandidate)
	{
		return InCandidate.Equals(InLabel, ESearchCase::CaseSensitive);
	});
}

void AddUnstoredManifest(
	FReadManifestsC2PA& InOutManifests,
	TUniquePtr<AssetProvenance::IGenericManifestReader> InGenericReader,
	TUniquePtr<AssetProvenance::IUnrealManifestReader> InUnrealReader,
	FString InParentLabel,
	TArray<TArray<FString>> InIngredientManifestLabels
	)
{
	InOutManifests.GenericReaders.Add(MoveTemp(InGenericReader));
	InOutManifests.UnrealReaders.Add(MoveTemp(InUnrealReader));
	InOutManifests.Labels.Add(FString());
	InOutManifests.ParentIndices.Add(INDEX_NONE);
	InOutManifests.ParentLabels.Add(MoveTemp(InParentLabel));
	InOutManifests.IngredientManifestLabels.Add(MoveTemp(InIngredientManifestLabels));
	InOutManifests.Sources.Add(nullptr);
	InOutManifests.ThumbnailRefs.Add(FThumbnailRefC2PA());
}

void RemoveManifestAt(FReadManifestsC2PA& InOutManifests, int32 InIndex)
{
	if (!InOutManifests.Labels.IsValidIndex(InIndex))
	{
		return;
	}

	InOutManifests.GenericReaders.RemoveAt(InIndex);
	InOutManifests.UnrealReaders.RemoveAt(InIndex);
	InOutManifests.Labels.RemoveAt(InIndex);
	InOutManifests.ParentIndices.RemoveAt(InIndex);
	InOutManifests.ParentLabels.RemoveAt(InIndex);
	InOutManifests.IngredientManifestLabels.RemoveAt(InIndex);
	InOutManifests.Sources.RemoveAt(InIndex);
	InOutManifests.ThumbnailRefs.RemoveAt(InIndex);
	InOutManifests.ThumbnailCache.Reset();

	if (InOutManifests.ActiveIndex == InIndex)
	{
		InOutManifests.ActiveIndex = INDEX_NONE;
	}
	else if (InOutManifests.ActiveIndex > InIndex)
	{
		--InOutManifests.ActiveIndex;
	}
}

void AppendNewManifests(FReadManifestsC2PA& InOutTarget, FReadManifestsC2PA&& InOutSource)
{
	for (int32 Index = 0; Index < InOutSource.Labels.Num(); ++Index)
	{
		const FString& Label = InOutSource.Labels[Index];
		if (!Label.IsEmpty() && FindManifestIndex(InOutTarget.Labels, Label) != INDEX_NONE)
		{
			continue;
		}

		InOutTarget.GenericReaders.Add(MoveTemp(InOutSource.GenericReaders[Index]));
		InOutTarget.UnrealReaders.Add(MoveTemp(InOutSource.UnrealReaders[Index]));
		InOutTarget.Labels.Add(InOutSource.Labels[Index]);
		InOutTarget.ParentIndices.Add(INDEX_NONE);
		InOutTarget.ParentLabels.Add(MoveTemp(InOutSource.ParentLabels[Index]));
		InOutTarget.IngredientManifestLabels.Add(MoveTemp(InOutSource.IngredientManifestLabels[Index]));
		InOutTarget.Sources.Add(MoveTemp(InOutSource.Sources[Index]));
		InOutTarget.ThumbnailRefs.Add(MoveTemp(InOutSource.ThumbnailRefs[Index]));
	}

	// Before InOutSource is reset: the entries moved above read from these bytes.
	InOutTarget.OwnedBytes.Append(MoveTemp(InOutSource.OwnedBytes));
	InOutTarget.ThumbnailCache.Reset();

	InOutSource = FReadManifestsC2PA();
}

void ResolveParentIndices(FReadManifestsC2PA& InOutManifests)
{
	InOutManifests.ParentIndices.Reset(InOutManifests.ParentLabels.Num());
	for (const FString& ParentLabel : InOutManifests.ParentLabels)
	{
		InOutManifests.ParentIndices.Add(FindManifestIndex(InOutManifests.Labels, ParentLabel));
	}
}
}
