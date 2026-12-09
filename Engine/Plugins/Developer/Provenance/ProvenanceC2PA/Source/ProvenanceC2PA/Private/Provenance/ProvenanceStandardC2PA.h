// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Provenance/Interface/IProvenanceStandard.h"

namespace UE::AssetProvenance { class IAssetProvenanceModule; }

namespace UE::ProvenanceC2PA
{
class FSettingsSynchronizerC2PA;

/** Entry point for the C2PA implementation of provenance; registered with IAssetProvenanceModule under the "C2PA" identifier. */
class FProvenanceStandardC2PA : public AssetProvenance::IProvenanceStandard
{
public:

	/**
	 * @param InSettingsSynchronizer The C2PA settings. Passed on to every provenance object this creates. Must outlive this object.
	 * @param InAssetProvenanceModule The provenance settings. Passed on the same way. Must outlive this object.
	 */
	FProvenanceStandardC2PA(
		const FSettingsSynchronizerC2PA& InSettingsSynchronizer, const AssetProvenance::IAssetProvenanceModule& InAssetProvenanceModule
		);

	//~ Begin IProvenanceStandard Interface
	virtual TUniquePtr<AssetProvenance::IDataProvenance> CreateNew(
		TFunctionRef<void(AssetProvenance::IActionMetaDataBuilder&)> InBuild,
		AssetProvenance::ECreationSourceType InSourceType) override;
	virtual TUniquePtr<AssetProvenance::IDataProvenance> CreateNewByAI(
		TFunctionRef<void(AssetProvenance::IActionBuilder&)> InBuild,
		TOptional<AssetProvenance::FAIUsageDisclosure> InDisclosure,
		TOptional<AssetProvenance::FPromptArgs> InPrompt) override;
	virtual TUniquePtr<AssetProvenance::IDataProvenance> StartLineage(IFileHandle& InContent, FStringView InFormat, const AssetProvenance::FImportOptions& InOptions) override;
	virtual TArray<AssetProvenance::FFileFormat> GetFormatsSupportedForReading() const override;
	virtual TUniquePtr<AssetProvenance::IContentFileProvenance> ReadEmbedded(IFileHandle& InContentFile, FStringView InFormat) override;
	virtual TUniquePtr<AssetProvenance::IDataProvenance> ImportEmbedded(IFileHandle& InContentFile, FStringView InFormat, const AssetProvenance::FImportOptions& InOptions) override;
	virtual TArray<AssetProvenance::FFileFormat> GetFormatsSupportedForEmbedding() const override;
	virtual AssetProvenance::FSidecarFileInfo GetSidecarInfo() const override;
	virtual TUniquePtr<AssetProvenance::IContentFileProvenance> ReadSidecar(IFileHandle& InContentFile, IFileHandle& InSidecarFile, FStringView InFormat) override;
	virtual TUniquePtr<AssetProvenance::IDataProvenance> ImportSidecar(IFileHandle& InContentFile, IFileHandle& InSidecarFile, FStringView InFormat, const AssetProvenance::FImportOptions& InOptions) override;
	virtual TUniquePtr<AssetProvenance::IDataProvenance> LoadProvenanceData(FArchive& InProvenanceArchive) override;
	//~ End IProvenanceStandard Interface

private:

	/** The C2PA settings, read once per operation. */
	const FSettingsSynchronizerC2PA& SettingsSynchronizer;

	/** Where the provenance settings are read from. */
	const AssetProvenance::IAssetProvenanceModule& AssetProvenanceModule;
};
}
