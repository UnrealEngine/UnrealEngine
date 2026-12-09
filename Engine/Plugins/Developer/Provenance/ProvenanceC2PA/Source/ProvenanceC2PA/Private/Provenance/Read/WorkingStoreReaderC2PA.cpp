// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Provenance/Read/WorkingStoreReaderC2PA.h"

#include "Dom/JsonObject.h"
#include "LogProvenanceC2PA.h"
#include "Provenance/Data/AssetDataC2PA.h"
#include "Provenance/Data/History/ArchivedIngredient.h"
#include "Provenance/Data/History/UnsignedChangesUtils.h"
#include "Provenance/Read/History/HistoryGenericReaderC2PA.h"
#include "Provenance/Read/History/HistoryUnrealReaderC2PA.h"
#include "Provenance/Settings/SettingsSynchronizerC2PA.h"
#include "Templates/UnrealTemplate.h"

#if WITH_C2PA
#include "C2pa/KeyConstantsC2PA.h"
#include "C2pa/Store/WorkingStoreJsonUtils.h"
#include "Dom/JsonValue.h"
#include "Provenance/Store/ManifestStoreSourceC2PA.h"
#include "Provenance/Store/WorkingStoreUtils.h"
#endif // WITH_C2PA

namespace UE::ProvenanceC2PA::WorkingStoreReaderDetail
{
#if WITH_C2PA
/** @return How an ingredient or parent archive held in InArchive is read. InArchive must outlive every reader built over it. */
static FManifestStoreSourceC2PA MakeArchiveSource(const TArray<uint8>& InArchive, const FSettingsSnapshotC2PA& InSettings)
{
	return FManifestStoreSourceC2PA{
		.Bytes = InArchive,
		.MediaType = Keys::Standard::ManifestStoreMimeType,
		// An archive is bound to an empty asset and signed with a generated self-signed certificate, so verifying it
		// would fail the read rather than tell anybody anything.
		.bVerify = false,
		.ContextSettings = InSettings.Context,
		.TrustSettings = InSettings.Trust };
}

/**
 * @return Everything an archive holds, its own placeholder claim included.
 *
 * An ingredient archive reads back as a store holding two things: the manifest of the version it describes, together
 * with everything behind that, and a placeholder claim of the archive's own. The placeholder is what the archive was
 * bound to when it was written - an empty asset, signed with a generated certificate - and it says nothing about
 * anything. It is the store's *active* manifest, which is why it cannot simply be reported alongside the rest.
 *
 * @param InArchive Must outlive every reader the result holds.
 * @param InSettings Opens the archive.
 */
static FReadManifestsC2PA ReadChain(const TArray<uint8>& InArchive, const FSettingsSnapshotC2PA& InSettings)
{
	if (InArchive.IsEmpty())
	{
		return FReadManifestsC2PA();
	}

	const FManifestStoreSourceC2PA Source = MakeArchiveSource(InArchive, InSettings);
	const TSharedPtr<FJsonObject> Store = WorkingStoreUtils::ReadStore(Source);
	if (!Store)
	{
		return FReadManifestsC2PA();
	}

	// Returned with the placeholder still in it. Dropping it is a separate step because what it says has to be read first.
	return ReadManifests::BuildManifests(Store, Source);
}

/** @return The archive's placeholder claim, or null if InChainWithPlaceholder holds none. */
static TSharedPtr<FJsonObject> FindPlaceholder(const FReadManifestsC2PA& InChainWithPlaceholder)
{
	if (!InChainWithPlaceholder.Labels.IsValidIndex(InChainWithPlaceholder.ActiveIndex) || !InChainWithPlaceholder.Store)
	{
		return nullptr;
	}

	const TSharedPtr<FJsonObject>* AllManifests = nullptr;
	const TSharedPtr<FJsonObject>* Placeholder = nullptr;
	if (!InChainWithPlaceholder.Store->TryGetObjectField(TEXT("manifests"), AllManifests)
		|| !(*AllManifests)->TryGetObjectField(InChainWithPlaceholder.Labels[InChainWithPlaceholder.ActiveIndex], Placeholder))
	{
		return nullptr;
	}

	return *Placeholder;
}

/**
 * @return The label of the version the recorded manifest continues, which the archive's own claim names as its parent.
 *
 * The placeholder is the only thing that says which of the manifests in the archive is the newest, so this has to run
 * while it is still there.
 */
static FString FindParentOfRecorded(const FReadManifestsC2PA& InChainWithPlaceholder)
{
	const TSharedPtr<FJsonObject> Placeholder = FindPlaceholder(InChainWithPlaceholder);
	return Placeholder ? ReadManifests::FindParentManifestLabel(*Placeholder) : FString();
}

/**
 * @return The label of the manifest the archived ingredient carries, or empty if it carries none.
 *
 * Read off the placeholder's ingredient, whatever its relationship. Has to run before the placeholder is dropped.
 */
static FString FindArchivedManifestLabel(const FReadManifestsC2PA& InChainWithPlaceholder)
{
	const TSharedPtr<FJsonObject> Placeholder = FindPlaceholder(InChainWithPlaceholder);
	const TArray<TSharedPtr<FJsonValue>>* Ingredients = nullptr;
	if (!Placeholder || !Placeholder->TryGetArrayField(TEXT("ingredients"), Ingredients))
	{
		return FString();
	}

	for (const TSharedPtr<FJsonValue>& Ingredient : *Ingredients)
	{
		const TSharedPtr<FJsonObject>* IngredientObject = nullptr;
		FString Label;
		if (Ingredient && Ingredient->TryGetObject(IngredientObject) && (*IngredientObject)->TryGetStringField(TEXT("active_manifest"), Label))
		{
			return Label;
		}
	}

	return FString();
}

/**
 * @return InIngredient's archive as read before, if InPrevious holds it with the same bytes, or else read now from a copy.
 *
 * Copied because the history's ingredients move whenever one is recorded, and the readers would be left pointing at nothing.
 */
static FParsedIngredientArchiveC2PA ParseIngredientArchive(
	const FArchivedIngredient& InIngredient, const TArray<FParsedIngredientArchiveC2PA>& InPrevious, const FSettingsSnapshotC2PA& InSettings
	)
{
	const FParsedIngredientArchiveC2PA* const Previous = InPrevious.FindByPredicate([&InIngredient](const FParsedIngredientArchiveC2PA& InCandidate)
	{
		return InCandidate.Id.Equals(InIngredient.ID, ESearchCase::CaseSensitive)
			&& InCandidate.Bytes->Num() == InIngredient.Archive.Num()
			&& FMemory::Memcmp(InCandidate.Bytes->GetData(), InIngredient.Archive.GetData(), InIngredient.Archive.Num()) == 0;
	});
	if (Previous)
	{
		return *Previous;
	}

	FParsedIngredientArchiveC2PA Parsed{ InIngredient.ID, MakeShared<TArray<uint8>>(InIngredient.Archive), nullptr };
	if (!Parsed.Bytes->IsEmpty())
	{
		Parsed.Store = WorkingStoreUtils::ReadStore(MakeArchiveSource(*Parsed.Bytes, InSettings));
	}

	return Parsed;
}

/**
 * @return The manifests InParsed holds, without its placeholder. The result keeps InParsed's bytes alive.
 * @param InSettings Opens the archive.
 * @param OutArchivedLabel The label of the manifest the archived ingredient carries, or empty if it carries none.
 */
static FReadManifestsC2PA ReadIngredientChain(
	const FParsedIngredientArchiveC2PA& InParsed, const FSettingsSnapshotC2PA& InSettings, FString& OutArchivedLabel
	)
{
	OutArchivedLabel.Reset();
	if (!InParsed.Store)
	{
		return FReadManifestsC2PA();
	}

	FReadManifestsC2PA Chain = ReadManifests::BuildManifests(InParsed.Store, MakeArchiveSource(*InParsed.Bytes, InSettings));
	Chain.OwnedBytes.Add(InParsed.Bytes);
	OutArchivedLabel = FindArchivedManifestLabel(Chain);
	ReadManifests::RemoveManifestAt(Chain, Chain.ActiveIndex);
	return Chain;
}
#endif // WITH_C2PA

/** @return The index of the ingredient in InIngredients whose ID is InId, compared case sensitively, or INDEX_NONE. */
static int32 FindArchivedIngredientIndex(const TArray<FArchivedIngredient>& InIngredients, const FString& InId)
{
	return InIngredients.IndexOfByPredicate([&InId](const FArchivedIngredient& InCandidate)
	{
		return InCandidate.ID.Equals(InId, ESearchCase::CaseSensitive);
	});
}

/**
 * @return For each action InReader presents, the label of the manifest each ingredient carries, in GetIngredients order.
 * @param InArchivedLabels The label each of InIngredients carries, in the same order.
 */
static TArray<TArray<FString>> MakeRecordedIngredientManifestLabels(
	const FHistoryGenericReaderC2PA& InReader,
	const TArray<FArchivedIngredient>& InIngredients,
	const TArray<FString>& InArchivedLabels,
	const FString& InParentLabel
	)
{
	const int32 NumActions = InReader.NumActions();

	TArray<TArray<FString>> PerAction;
	PerAction.Reserve(NumActions);
	for (int32 ActionIndex = 0; ActionIndex < NumActions; ++ActionIndex)
	{
		TArray<FString>& Labels = PerAction.AddDefaulted_GetRef();
		for (const FHistoryIngredientSlotC2PA& Slot : InReader.GetIngredientSlots(ActionIndex))
		{
			switch (Slot.Kind)
			{
			case EHistoryIngredientSlotKindC2PA::Parent:
				Labels.Add(InParentLabel);
				break;
			case EHistoryIngredientSlotKindC2PA::Archived:
			{
				const int32 IngredientIndex = FindArchivedIngredientIndex(InIngredients, Slot.Id);
				Labels.Add(InArchivedLabels.IsValidIndex(IngredientIndex) ? InArchivedLabels[IngredientIndex] : FString());
				break;
			}
			case EHistoryIngredientSlotKindC2PA::Prompt:
			default:
				Labels.Add(FString());
				break;
			}
		}
	}

	return PerAction;
}
}

namespace UE::ProvenanceC2PA
{
FWorkingStoreReaderC2PA::FWorkingStoreReaderC2PA(
	FAssetDataC2PA& InAssetData,
	const FSettingsSynchronizerC2PA& InSettingsSynchronizer,
	TAttribute<FEngineIdentitySettings> InEngineIdentitySettings,
	TAttribute<FProvenanceThumbnailSettings> InThumbnailSettings
	)
	: FManifestStoreReaderC2PA(FReadManifestsC2PA())
	, AssetData(InAssetData)
	, SettingsSynchronizer(InSettingsSynchronizer)
	, EngineIdentitySettings(MoveTemp(InEngineIdentitySettings))
	, ThumbnailSettings(MoveTemp(InThumbnailSettings))
{
}

bool FWorkingStoreReaderC2PA::IsEmptyWorkingManifest(int32 InIndex) const
{
	RefreshManifests();
	if (InIndex == INDEX_NONE || InIndex != Manifests.ActiveIndex || UnsignedChangesUtils::HasUnsignedChanges(AssetData.History))
	{
		return false;
	}

	// Otherwise an asset whose parent archive cannot be read would look like it has no provenance.
	const bool bHasUnreadableParent = !AssetData.ParentIngredientArchive.IsEmpty() && GetParentManifestIndex(InIndex) == INDEX_NONE;
	return !bHasUnreadableParent;
}

TOptional<AssetProvenance::FManifestThumbnail> FWorkingStoreReaderC2PA::ReadManifestThumbnail(int32 InIndex) const
{
	RefreshManifests();
	if (InIndex == INDEX_NONE || InIndex != Manifests.ActiveIndex)
	{
		return FManifestStoreReaderC2PA::ReadManifestThumbnail(InIndex);
	}

	// What signing builds the claim thumbnail from. @see ManifestFromHistory
	const FManifestMetaData& MetaData = AssetData.History.MetaData;
	if (MetaData.Thumbnail.IsEmpty() || !ThumbnailSettings.Get().bAllowThumbnails)
	{
		return {};
	}

	return AssetProvenance::FManifestThumbnail{ MetaData.Thumbnail, MetaData.ThumbnailMimeType };
}

void FWorkingStoreReaderC2PA::RefreshManifests() const
{
	const FManifestHistory& History = AssetData.History;
	const int32 ActionCount = History.Actions.Num();
	const int32 IngredientCount = History.Ingredients.Num();
	const int32 ParentArchiveSize = AssetData.ParentIngredientArchive.Num();
	if (ActionCount == ReadActionCount
		&& IngredientCount == ReadIngredientCount
		&& ParentArchiveSize == ReadParentArchiveSize
		&& History.Version == ReadHistoryVersion)
	{
		return;
	}

	ReadActionCount = ActionCount;
	ReadIngredientCount = IngredientCount;
	ReadParentArchiveSize = ParentArchiveSize;
	ReadHistoryVersion = History.Version;

	const bool bHasParent = !AssetData.ParentIngredientArchive.IsEmpty();

	// Parallel to History.Ingredients: the label of the manifest each one carries.
	TArray<FString> ArchivedLabels;
	ArchivedLabels.SetNum(IngredientCount);

#if WITH_C2PA
	// The order is load-bearing: the placeholder claim is the only thing that says which manifest in the archive is the
	// newest, so it is read before it is dropped.
	const FSettingsSnapshotC2PA Settings = SettingsSynchronizer.GetSnapshot();
	FReadManifestsC2PA Chain = WorkingStoreReaderDetail::ReadChain(AssetData.ParentIngredientArchive, Settings);
	const FString ParentLabel = WorkingStoreReaderDetail::FindParentOfRecorded(Chain);
	ReadManifests::RemoveManifestAt(Chain, Chain.ActiveIndex);

	TArray<FParsedIngredientArchiveC2PA> Parsed;
	Parsed.Reserve(IngredientCount);
	TArray<FReadManifestsC2PA> IngredientChains;
	IngredientChains.Reserve(IngredientCount);
	for (int32 IngredientIndex = 0; IngredientIndex < IngredientCount; ++IngredientIndex)
	{
		const FParsedIngredientArchiveC2PA& Archive = Parsed.Add_GetRef(
			WorkingStoreReaderDetail::ParseIngredientArchive(History.Ingredients[IngredientIndex], ParsedIngredientArchives, Settings));
		IngredientChains.Add(WorkingStoreReaderDetail::ReadIngredientChain(Archive, Settings, ArchivedLabels[IngredientIndex]));
	}

	// Only what the history still records, so an ingredient dropped by a signature is not kept alive.
	ParsedIngredientArchives = MoveTemp(Parsed);
#else
	FReadManifestsC2PA Chain;
	const FString ParentLabel;
	UE_LOGF(LogProvenanceC2PA, Verbose, "This build has no C2PA library, so the versions behind this one cannot be read.");
#endif

	// Replaced wholesale, which invalidates every pointer already handed out. That is the documented contract: keeping the
	// old readers alive as well would mean holding on to every version of the history the asset has ever had.
	FReadManifestsC2PA Built;

	// The version being recorded goes first, so it holds a stable index whatever the chain behind it turns out to be. It
	// is also the active one by definition - the whole difference between reading an asset and reading a file.
	TUniquePtr<FHistoryGenericReaderC2PA> RecordedReader = MakeUnique<FHistoryGenericReaderC2PA>(History, bHasParent);
	TArray<TArray<FString>> RecordedIngredientLabels = WorkingStoreReaderDetail::MakeRecordedIngredientManifestLabels(
		*RecordedReader, History.Ingredients, ArchivedLabels, ParentLabel
		);
	ReadManifests::AddUnstoredManifest(
		Built,
		MoveTemp(RecordedReader),
		MakeUnique<FHistoryUnrealReaderC2PA>(History, bHasParent, EngineIdentitySettings),
		ParentLabel,
		MoveTemp(RecordedIngredientLabels)
		);
	Built.ActiveIndex = 0;

	Built.Store = Chain.Store;
	ReadManifests::AppendNewManifests(Built, MoveTemp(Chain));

#if WITH_C2PA
	// After the chain, so a manifest reached both ways keeps the index the chain gives it.
	for (FReadManifestsC2PA& IngredientChain : IngredientChains)
	{
		ReadManifests::AppendNewManifests(Built, MoveTemp(IngredientChain));
	}
#endif

	// Against the finished list, so every link counts the version inserted in front like every other index does.
	ReadManifests::ResolveParentIndices(Built);

	Manifests = MoveTemp(Built);
}
}
