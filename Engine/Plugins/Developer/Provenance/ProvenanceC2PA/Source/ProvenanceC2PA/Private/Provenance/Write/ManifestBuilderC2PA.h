// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once


#include "Misc/Attribute.h"
#include "Provenance/Interface/Write/IManifestBuilder.h"
#include "Provenance/Settings/ProvenanceThumbnailSettings.h"
#include "Templates/SharedPointer.h"

#include <atomic>

// Declared outside the namespace because a USTRUCT cannot live in one.
struct FAssetDataC2PA;

namespace UE::ProvenanceC2PA
{
class FSettingsSynchronizerC2PA;

/**
 * Records what the user did into the asset's history, for a manifest to be built from later.
 *
 * Touches the C2PA library in exactly one place - capturing an ingredient, which has to read bytes while they still
 * exist. Everything else is data going into an array. Nothing is archived, nothing is restored, and so nothing needs the
 * healing that a store mutated in place demanded on every write.
 *
 * @see ManifestFromHistory, which is where all of this becomes a manifest.
 */
class FManifestBuilderC2PA : public AssetProvenance::IManifestBuilder
{
public:

	/**
	 * @param InAssetData The state of the asset being edited. Must outlive this object.
	 * @param InSettingsSynchronizer Read when an ingredient is captured. Must stay valid while this object is used.
	 * @param InThumbnailSettings Read on every SetThumbnail, so that turning thumbnails off takes effect straight away.
	 * @param InVersionFreshnessFlag The owning FUnrealDataProvenanceC2PA's own flag, invalidated here whenever an action, a thumbnail or the
	 * all-actions statement is recorded. A reference, so that the owner reallocating it is seen immediately.
	 * @param bInIsSigning The owning FUnrealDataProvenanceC2PA::bIsSigning. Must outlive this object.
	 */
	FManifestBuilderC2PA(
		FAssetDataC2PA& InAssetData,
		const FSettingsSynchronizerC2PA& InSettingsSynchronizer,
		TAttribute<FProvenanceThumbnailSettings> InThumbnailSettings,
		TSharedPtr<std::atomic<bool>>& InVersionFreshnessFlag,
		const std::atomic<bool>& bInIsSigning
		);

	//~ Begin IManifestBuilder Interface
	virtual bool AddPlacedAction(TFunctionRef<void(AssetProvenance::IActionBuilder&)> InBuild, AssetProvenance::EPlacedSourceType InSourceType) override;
	virtual bool AddEditByHuman(TFunctionRef<void(AssetProvenance::IActionMetaDataBuilder&)> InBuild, AssetProvenance::EHumanEditType InEditType) override;
	virtual bool AddEditByAI(TFunctionRef<void(AssetProvenance::IActionMetaDataBuilder&)> InBuild, AssetProvenance::EGenerativeEditType InEditType, TOptional<AssetProvenance::FAIUsageDisclosure> InDisclosure, TOptional<AssetProvenance::FPromptArgs> InPrompt) override;
	virtual bool AddConvertedAction(TFunctionRef<void(AssetProvenance::IActionMetaDataBuilder&)> InBuild) override;
	virtual bool AddTranscodedAction(TFunctionRef<void(AssetProvenance::IActionMetaDataBuilder&)> InBuild) override;
	virtual AssetProvenance::EUpdateAssetInfoResult UpdateUnrealAssetInfo(const AssetProvenance::FUnrealAssetInfo& InAssetInfo, AssetProvenance::EUpdateAssetInfoFlags InFlags) override;
	virtual bool SetThumbnail(FMemoryView InImage, FStringView InMimeType) override;
	virtual void SetAllActionsIncluded(AssetProvenance::EAllActionsIncluded InAllIncluded) override;
	//~ End IManifestBuilder Interface

private:

	/** The asset being edited. */
	FAssetDataC2PA& AssetData;

	/** Read when an ingredient is captured. */
	const FSettingsSynchronizerC2PA& SettingsSynchronizer;

	/** Whether a thumbnail may be recorded at all. */
	TAttribute<FProvenanceThumbnailSettings> ThumbnailSettings;

	/** @see the constructor parameter of the same name. */
	TSharedPtr<std::atomic<bool>>& VersionFreshnessFlag;

	/**
	 * The owning FUnrealDataProvenanceC2PA::bIsSigning. FScopedSigningC2PA sets it for the length of a signing call, which can run on a worker.
	 * Every edit checks it first, and ensures and does nothing while it is set, so the signed manifest does not change under the signer.
	 */
	const std::atomic<bool>& bIsSigning;
};
}
