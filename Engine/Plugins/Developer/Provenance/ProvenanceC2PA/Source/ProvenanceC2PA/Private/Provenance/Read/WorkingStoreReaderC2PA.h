// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Containers/Array.h"
#include "HAL/Platform.h"
#include "Misc/Attribute.h"
#include "Misc/Guid.h"
#include "Provenance/Read/ManifestStoreReaderC2PA.h"
#include "Provenance/Settings/EngineIdentitySettings.h"
#include "Provenance/Settings/ProvenanceThumbnailSettings.h"

// Declared outside the namespace because a USTRUCT cannot live in one.
struct FAssetDataC2PA;

class FJsonObject;

namespace UE::ProvenanceC2PA
{
class FSettingsSynchronizerC2PA;

/** One recorded ingredient's archive, as it was read. */
struct FParsedIngredientArchiveC2PA
{
	/** The FArchivedIngredient::ID it was read for. */
	FString Id;

	/** A copy of the archive's bytes, which the readers built over it read from. */
	TSharedRef<const TArray<uint8>> Bytes;

	/** The archive read as a store, or null if it could not be read. */
	TSharedPtr<FJsonObject> Store;
};

/**
 * Reads every version of an asset its provenance describes, the one being recorded among them.
 *
 * Two sources rather than one, because an asset's versions no longer live in a single place. Everything behind the
 * current version has been signed, and travels inside the archive naming the version this asset continues. The current
 * version has not been signed and has no manifest at all - it is the history, and is answered from that directly.
 *
 * That the active version is the one still being recorded rather than the one last signed is the difference from reading
 * a file. @see IProvenanceStandard::ReadEmbedded for what a file says about itself.
 */
class FWorkingStoreReaderC2PA : public FManifestStoreReaderC2PA
{
public:

	/**
	 * @param InAssetData The state of the asset being read. Must outlive this object.
	 * @param InSettingsSynchronizer Read once per rebuild of the readers, to open the archives. Must stay valid while this object is used.
	 * @param InEngineIdentitySettings How much the readers below may say about the builds the history recorded. Handed
	 * on rather than read here; only the version being recorded has anything left to decide. @see FHistoryUnrealReaderC2PA
	 * @param InThumbnailSettings Whether the version being recorded reports the thumbnail it holds.
	 */
	FWorkingStoreReaderC2PA(
		FAssetDataC2PA& InAssetData,
		const FSettingsSynchronizerC2PA& InSettingsSynchronizer,
		TAttribute<FEngineIdentitySettings> InEngineIdentitySettings,
		TAttribute<FProvenanceThumbnailSettings> InThumbnailSettings
		);

	//~ Begin IProvenanceReader Interface
	virtual bool IsEmptyWorkingManifest(int32 InIndex) const override;
	virtual TOptional<AssetProvenance::FManifestThumbnail> ReadManifestThumbnail(int32 InIndex) const override;
	//~ End IProvenanceReader Interface

protected:

	//~ Begin FManifestStoreReaderC2PA Interface
	virtual void RefreshManifests() const override;
	//~ End FManifestStoreReaderC2PA Interface

private:

	/** The asset being read. */
	FAssetDataC2PA& AssetData;

	/** Read once per rebuild of the readers, to open the archives. */
	const FSettingsSynchronizerC2PA& SettingsSynchronizer;

	/** Handed to each reader over the recorded version as it is built. */
	TAttribute<FEngineIdentitySettings> EngineIdentitySettings;

	/** Read whenever the thumbnail of the version being recorded is asked for. */
	TAttribute<FProvenanceThumbnailSettings> ThumbnailSettings;

	/**
	 * What the asset looked like when the readers were last built, so that a rebuild happens exactly when one is needed.
	 *
	 * The readers answering the recorded version hold the history by reference and so see most of it the moment it
	 * changes. What they do not see is the order the actions are presented in, the chain behind them, and the manifests
	 * the recorded ingredients carry, all of which are settled when the readers are built.
	 *
	 * Mutable along with the readers they guard, because a rebuild reports what the asset already says rather than
	 * changing it.
	 */
	mutable int32 ReadActionCount = INDEX_NONE;

	mutable int32 ReadIngredientCount = INDEX_NONE;

	mutable int32 ReadParentArchiveSize = INDEX_NONE;

	/** FManifestHistory::Version when the readers were last built. */
	mutable FGuid ReadHistoryVersion;

	/** The archives of the recorded ingredients as of the last build, reused by the next one where their bytes are unchanged. */
	mutable TArray<FParsedIngredientArchiveC2PA> ParsedIngredientArchives;
};
}
