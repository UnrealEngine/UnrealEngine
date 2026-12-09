// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Provenance/Data/AssetDataC2PA.h"
#include "Provenance/Interface/IDataProvenance.h"
#include "Provenance/Read/WorkingStoreReaderC2PA.h"
#include "Provenance/Write/ManifestBuilderC2PA.h"
#include "Templates/SharedPointer.h"
#include "Templates/UnrealTemplate.h"

#include <atomic>

namespace UE::AssetProvenance { class IAssetProvenanceModule; }

namespace UE::ProvenanceC2PA
{
class FSettingsSynchronizerC2PA;

/**
 * Interacts with the C2PA data of a single asset.
 *
 * Noncopyable because the views below hold references into this object's own members, which a copy would leave pointing at the original.
 */
class FUnrealDataProvenanceC2PA : public AssetProvenance::IDataProvenance, public FNoncopyable
{
public:

	/**
	 * @param InAssetData The state of the asset.
	 * @param InSettingsSynchronizer The C2PA settings. Each signing call reads them once. Must stay valid while this object is used.
	 * @param InAssetProvenanceModule The provenance settings. Each signing call reads them once. Must stay valid while this object is used.
	 */
	FUnrealDataProvenanceC2PA(
		FAssetDataC2PA InAssetData,
		const FSettingsSynchronizerC2PA& InSettingsSynchronizer,
		const AssetProvenance::IAssetProvenanceModule& InAssetProvenanceModule
		);

	virtual ~FUnrealDataProvenanceC2PA() override;

	//~ Begin IDataProvenance Interface
	virtual const AssetProvenance::IProvenanceReader& Read() const override;
	virtual AssetProvenance::IManifestBuilder& EditWorkingManifest() override;
	virtual void Save(FArchive& OutProvenanceArchive) override;
	virtual TValueOrError<TSharedRef<AssetProvenance::ICapturedIngredient>, AssetProvenance::FCaptureAsIngredientError> CaptureAsIngredient() override;
	virtual bool HasUnsignedChanges() const override;
	virtual bool HasSensitiveInfo() const override;
	virtual AssetProvenance::FSensitiveDataCollection CollectSensitiveInfo(AssetProvenance::ISensitiveDataCollector& InCollector, const AssetProvenance::ISensitivityAnalyzer* InAnalyzer) const override;
	virtual TValueOrError<AssetProvenance::FSignAndEmbedToResult, AssetProvenance::FSignAndEmbedError> SignAndEmbedTo(IFileHandle& InSourceFile, IFileHandle& InDestinationFile, FStringView InFormat, const AssetProvenance::FSensitiveDataPolicy& InSensitiveData, const AssetProvenance::FSignAndEmbedToOptions& InOptions) override;
	virtual TValueOrError<AssetProvenance::FSignToSidecarResult, AssetProvenance::FSignToSidecarError> SignToSidecar(IFileHandle& InContentFile, IFileHandle& OutSidecarFile, FStringView InFormat, const AssetProvenance::FSensitiveDataPolicy& InSensitiveData, const AssetProvenance::FSignToSidecarOptions& InOptions) override;
	virtual TValueOrError<AssetProvenance::FSignAndEmbedReport, AssetProvenance::FSignAndEmbedError> SignAndEmbedCustom(AssetProvenance::IProvenanceEmbedder& InEmbedder, const AssetProvenance::FSensitiveDataPolicy& InSensitiveData, const AssetProvenance::FSignAndEmbedCustomOptions& InOptions) override;
	//~ End IDataProvenance Interface

private:

	/** The state that is serialized into the asset. Everything below is a view onto it. */
	FAssetDataC2PA AssetData;

	/** The C2PA settings: the credentials to sign with, and how contexts are set up. Declared before the reader, which is handed it. */
	const FSettingsSynchronizerC2PA& SettingsSynchronizer;

	/** Publishes the provenance settings. Declared before the reader and the builder, which read them. */
	const AssetProvenance::IAssetProvenanceModule& AssetProvenanceModule;

	/**
	 * True while the current version is still current: captured ingredients and pending roll forwards taken from it are still valid.
	 * Null until a capture or a pending roll forward needs it. Flipped false and reset by every recorded change, every roll forward, and this
	 * object's destruction. A fresh one is allocated on the next need, so holders from before and after never share a flag.
	 */
	TSharedPtr<std::atomic<bool>> VersionFreshnessFlag;

	/**
	 * Copy of AssetData.ParentIngredientArchive that every FCapturedIngredientC2PA of the current version holds.
	 * Captures read it from any thread, so it never changes, and a roll forward replaces the archive by resetting this instead.
	 * Null until the first CaptureAsIngredient of a version. Reset by every roll forward, the only change to the archive on live data.
	 */
	TSharedPtr<const TArray<uint8>> CapturedParentArchive;

	/**
	 * True while a signing call runs. Edits, CaptureAsIngredient and other signing calls ensure that it is false.
	 * CaptureAsIngredient fails because a capture taken now would describe the version before the signature.
	 * Once the roll forward applies, that capture is already out of date.
	 */
	std::atomic<bool> bIsSigning = false;

	/** Reads every version of the asset, the work-in-progress manifest included. Also what ReadWorkingManifest goes through. */
	FWorkingStoreReaderC2PA ManifestReader;

	/** Appends the user's edits to the work-in-progress manifest. */
	FManifestBuilderC2PA UserActionBuilder;
};
}
