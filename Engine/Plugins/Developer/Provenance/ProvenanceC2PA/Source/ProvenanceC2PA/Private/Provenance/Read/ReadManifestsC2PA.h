// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Containers/Array.h"
#include "Containers/Map.h"
#include "Containers/UnrealString.h"
#include "Misc/Optional.h"
#include "Provenance/Data/Generic/ManifestThumbnail.h"
// Included rather than forward declared, because TUniquePtr needs the complete type to destroy one.
#include "Provenance/Interface/Read/IGenericManifestReader.h"
#include "Provenance/Interface/Read/IUnrealManifestReader.h"
#include "Provenance/Store/ManifestStoreSourceC2PA.h"
#include "Templates/SharedPointer.h"
#include "Templates/UniquePtr.h"

class FJsonObject;

namespace UE::ProvenanceC2PA
{
/** Where a manifest's claim thumbnail is, as its JSON names it. Both empty where it names none. */
struct FThumbnailRefC2PA
{
	/** What the image is encoded as, e.g. "image/jpeg". */
	FString MimeType;

	/** The URI the store resolves the image by. */
	FString Identifier;
};

/**
 * Everything a reader works out from a store, replaced whole whenever the store it describes is written again.
 *
 * Together rather than as separate fields because they only mean anything as a set: the readers, the labels addressing
 * them and the index of the active one are all in the same order, and a rebuild that updated some of them and not the
 * others would put them out of step.
 */
struct FReadManifestsC2PA
{
	/**
	 * Bytes Sources below read from that nothing else owns.
	 * Declared first so it is destroyed last: the readers and sources below refer to these bytes.
	 */
	TArray<TSharedRef<const TArray<uint8>>> OwnedBytes;

	/**
	 * The store the rest was built from, so that one written since is noticed rather than answered for.
	 *
	 * Compared by pointer, which is enough: the cache hands back the same object while the archive is unchanged and a
	 * fresh one once it is not. Null covers both "nothing read yet" and "nothing readable", and the rebuild is cheap
	 * enough that retrying the latter costs nothing beyond the cache's own decision not to re-read.
	 */
	TSharedPtr<FJsonObject> Store;

	/**
	 * One reader per manifest, owned here so that the pointers handed out stay valid for as long as the store does.
	 *
	 * Held as the interface rather than the JSON reader, because an asset's list mixes two kinds: every version behind it
	 * has been signed and is read out of a store, while the one still being recorded has no manifest to read and is
	 * answered from the history directly. Both answer the same questions, and nothing asking them cares which is which.
	 */
	TArray<TUniquePtr<AssetProvenance::IGenericManifestReader>> GenericReaders;

	/**
	 * The same manifests again for those Unreal wrote, in the same order, with a null wherever one was written elsewhere.
	 *
	 * Kept parallel rather than compacted so that one index addresses a manifest in both lists, and so that a null is the
	 * answer to "is this one ours" rather than something a caller has to work out.
	 */
	TArray<TUniquePtr<AssetProvenance::IUnrealManifestReader>> UnrealReaders;

	/**
	 * The label of each manifest, in the same order as the readers, and empty for one that has no label yet.
	 *
	 * A manifest gets its label when a claim is built for it, so the version still being recorded has none - which is also
	 * why the parent links below are worked out once rather than looked up by label on every question.
	 */
	TArray<FString> Labels;

	/**
	 * Which manifest each one continues, in the same order, and INDEX_NONE where it continues none this list holds.
	 *
	 * Resolved when the list is built rather than each time it is asked for. A signed manifest names its parent by label
	 * and one still being recorded cannot name anything, so working it out at the point where both are known is the only
	 * place a single answer covers both.
	 */
	TArray<int32> ParentIndices;

	/** The label of the manifest each one continues, in the same order, and empty where it continues none. ParentIndices is resolved from these. */
	TArray<FString> ParentLabels;

	/**
	 * For each manifest, for each of its actions, the label of the manifest each ingredient carries, in the order
	 * GetIngredients reports them. Empty where an ingredient carries none.
	 */
	TArray<TArray<TArray<FString>>> IngredientManifestLabels;

	/** Where each manifest's resources are read from, in the same order. Null for a manifest not held in a store. */
	TArray<TSharedPtr<const FManifestStoreSourceC2PA>> Sources;

	/** Each manifest's claim thumbnail, in the same order. */
	TArray<FThumbnailRefC2PA> ThumbnailRefs;

	/** Which of the readers is the version currently being described, or INDEX_NONE if there is none. */
	int32 ActiveIndex = INDEX_NONE;

	/** Thumbnails already read, by manifest index. An unset value is a read that failed. */
	mutable TMap<int32, TOptional<AssetProvenance::FManifestThumbnail>> ThumbnailCache;
};
}

namespace UE::ProvenanceC2PA::ReadManifests
{
/**
 * @return Where InLabel sits in InLabels, or INDEX_NONE if it names none of them or is empty.
 *
 * By predicate rather than by key, so the comparison can be case sensitive: labels compared with == would ignore case,
 * and could name the wrong version.
 */
int32 FindManifestIndex(const TArray<FString>& InLabels, const FString& InLabel);

/** Appends an entry with no store behind it, keeping every array of InOutManifests parallel. */
void AddUnstoredManifest(
	FReadManifestsC2PA& InOutManifests,
	TUniquePtr<AssetProvenance::IGenericManifestReader> InGenericReader,
	TUniquePtr<AssetProvenance::IUnrealManifestReader> InUnrealReader,
	FString InParentLabel,
	TArray<TArray<FString>> InIngredientManifestLabels
	);

/** Removes the entry at InIndex. ActiveIndex follows it, becoming INDEX_NONE if it was the one removed. Call ResolveParentIndices afterwards. */
void RemoveManifestAt(FReadManifestsC2PA& InOutManifests, int32 InIndex);

/**
 * Moves every entry of InOutSource whose label InOutTarget does not hold yet to the end of InOutTarget, together with the
 * bytes they read from. Leaves InOutSource empty. Call ResolveParentIndices on InOutTarget afterwards.
 */
void AppendNewManifests(FReadManifestsC2PA& InOutTarget, FReadManifestsC2PA&& InOutSource);

/** Recomputes ParentIndices from ParentLabels against Labels. */
void ResolveParentIndices(FReadManifestsC2PA& InOutManifests);
}

// Guarded, unlike the struct above: a build without the library holds no manifests to read, and every caller of these is
// guarded to match.
#if WITH_C2PA

namespace UE::ProvenanceC2PA::ReadManifests
{
/**
 * Builds a reader for every manifest InStore holds.
 *
 * @param InStore Read back from InSource, and held on to so that a store written since can be told apart from this one.
 * @param InSource Where InStore was read from, which the manifest readers need for the parts of a manifest that are not
 * in its JSON. Its bytes must outlive every reader this produces.
 */
FReadManifestsC2PA BuildManifests(TSharedPtr<FJsonObject> InStore, const FManifestStoreSourceC2PA& InSource);

/**
 * @return The label of the version InManifest continues, or empty if it continues none.
 *
 * Read off the one ingredient recorded as the manifest's parent, which names the version it came from. A manifest may
 * hold at most one of those, so the first is the answer.
 */
FString FindParentManifestLabel(const FJsonObject& InManifest);
}

#endif // WITH_C2PA
